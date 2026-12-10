// Event loop
//
// One round of run():
//   1. run functions handed over by post()
//   2. resume coroutines that are ready
//   3. collect spawned tasks that have finished (log their errors)
//   4. sleep in poll() until a socket is ready, a deadline passes, or
//      post()/stop() writes to the wake-up pipe

#include "runtime/event_loop.hpp"

#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

#include <atomic>
#include <cassert>
#include <cerrno>
#include <climits>
#include <deque>
#include <exception>
#include <mutex>
#include <system_error>
#include <vector>

#include "runtime/log.hpp"

namespace rt {

// The loop running on this thread, or nullptr. Set and cleared by run().
static thread_local event_loop* current = nullptr;

struct event_loop::impl {
    // Spawned tasks. The loop owns them until they finish.
    std::vector<task<>> tasks;

    // Coroutines to resume in the next round.
    std::deque<std::coroutine_handle<>> ready;

    // Coroutines suspended in wait_readable / wait_writable / sleep_until.
    // Each pointer is the awaiter inside that coroutine's frame.
    std::vector<wait_operation*> waiters;

    // Functions from post(). Other threads add to this, so it has a mutex.
    std::mutex posted_mutex;
    std::vector<std::function<void()>> posted;

    // Set by stop(), possibly from another thread.
    std::atomic<bool> stop_requested{false};

    // Self-pipe: poll() always watches wake_read, so writing one byte to
    // wake_write makes it return. Used by post() and stop().
    int wake_read = -1;
    int wake_write = -1;
};

static void set_non_blocking(int fd) {
    int flags = fcntl(fd, F_GETFL);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0 ||
        fcntl(fd, F_SETFD, FD_CLOEXEC) < 0) {
        throw std::system_error(errno, std::system_category(), "event_loop: fcntl");
    }
}


// wait_operation
wait_operation::wait_operation(event_loop& loop, kind k, int fd, clock::time_point deadline)
    : loop_(loop), kind_(k), fd_(fd), deadline_(deadline) {}

void wait_operation::await_suspend(std::coroutine_handle<> h) {
    handle_ = h;
    loop_.add_waiter(this);
}

// Creating and destroying the loop
event_loop::event_loop() : impl_(std::make_unique<impl>()) {
    int fds[2];
    if (pipe(fds) < 0) {
        throw std::system_error(errno, std::system_category(), "event_loop: pipe");
    }
    impl_->wake_read = fds[0];
    impl_->wake_write = fds[1];
    set_non_blocking(impl_->wake_read);
    set_non_blocking(impl_->wake_write);
}

event_loop::~event_loop() {
    // Forget suspended coroutines without resuming them, then destroy every
    // task the loop still owns. Destroying a task also destroys the tasks it
    // is awaiting, so destructors of their local variables run (sockets
    // close, buffers are freed).
    impl_->waiters.clear();
    impl_->ready.clear();
    impl_->tasks.clear();

    close(impl_->wake_read);
    close(impl_->wake_write);
}

// Public functions
void event_loop::spawn(task<> t) {
    assert(t.valid() && "spawn() needs a task");
    // Tasks are lazy: resuming the handle for the first time starts the body.
    impl_->ready.push_back(t.handle());
    impl_->tasks.push_back(std::move(t));
}

void event_loop::run() {
    assert(current == nullptr && "an event loop is already running on this thread");
    current = this;

    while (true) {
        run_posted_functions();
        resume_ready_coroutines();
        collect_finished_tasks();

        if (impl_->stop_requested) {
            break;
        }
        if (impl_->tasks.empty()) {
            break;  // nothing left to do
        }
        wait_for_events();
    }

    impl_->stop_requested = false;  // so run() can be called again
    current = nullptr;
}

void event_loop::stop() {
    impl_->stop_requested = true;
    wake_up();
}

void event_loop::post(std::function<void()> fn) {
    {
        std::lock_guard<std::mutex> lock(impl_->posted_mutex);
        impl_->posted.push_back(std::move(fn));
    }
    wake_up();
}

wait_operation event_loop::wait_readable(int fd, clock::time_point deadline) {
    return wait_operation(*this, wait_operation::kind::read, fd, deadline);
}

wait_operation event_loop::wait_writable(int fd, clock::time_point deadline) {
    return wait_operation(*this, wait_operation::kind::write, fd, deadline);
}

wait_operation event_loop::sleep_until(clock::time_point when) {
    return wait_operation(*this, wait_operation::kind::sleep, -1, when);
}

// ===========================================================================
// The steps of one round
// ===========================================================================

void event_loop::add_waiter(wait_operation* w) {
    if (w->kind_ != wait_operation::kind::sleep) {
        for (wait_operation* other : impl_->waiters) {
            bool same_fd_same_direction = other->fd_ == w->fd_ && other->kind_ == w->kind_;
            assert(!same_fd_same_direction &&
                   "only one coroutine may wait to read (or to write) a socket at a time");
            (void)same_fd_same_direction;  // unused when asserts are off
        }
    }
    impl_->waiters.push_back(w);
}

void event_loop::run_posted_functions() {
    // Take the whole list while holding the lock, then run the functions
    // without it, so they can call post() themselves.
    std::vector<std::function<void()>> to_run;
    {
        std::lock_guard<std::mutex> lock(impl_->posted_mutex);
        to_run.swap(impl_->posted);
    }

    for (std::function<void()>& fn : to_run) {
        try {
            fn();
        } catch (const std::exception& e) {
            log(level::error, "posted function threw: {}", e.what());
        } catch (...) {
            log(level::error, "posted function threw an unknown exception");
        }
    }
}

void event_loop::resume_ready_coroutines() {
    // Only resume what is ready right now. Coroutines that become ready
    // while these run wait for the next round, so sockets and timers keep
    // being checked even when there is always work to do.
    std::deque<std::coroutine_handle<>> batch;
    batch.swap(impl_->ready);

    for (std::coroutine_handle<> h : batch) {
        // Never throws: an exception inside a task is stored in the task.
        h.resume();
    }
}

void event_loop::collect_finished_tasks() {
    std::vector<task<>> still_running;

    for (task<>& t : impl_->tasks) {
        if (!t.done()) {
            still_running.push_back(std::move(t));
            continue;
        }
        // Rethrows the exception the task ended with, if any.
        try {
            t.handle().promise().take_result();
        } catch (const std::exception& e) {
            log(level::error, "spawned task failed: {}", e.what());
        } catch (...) {
            log(level::error, "spawned task failed with an unknown exception");
        }
        // `t` is not kept, so its frame is destroyed with the old list.
    }

    impl_->tasks.swap(still_running);
}

void event_loop::wait_for_events() {
    std::vector<wait_operation*>& waiters = impl_->waiters;

    // 1. Build the list for poll(): the wake-up pipe first, then one entry
    //    per waiter, so fds[i + 1] belongs to waiters[i]. Sleeps get fd -1,
    //    which poll() skips.
    std::vector<pollfd> fds;
    fds.push_back(pollfd{impl_->wake_read, POLLIN, 0});
    for (wait_operation* w : waiters) {
        pollfd entry{w->fd_, 0, 0};
        if (w->kind_ == wait_operation::kind::read) {
            entry.events = POLLIN;
        } else if (w->kind_ == wait_operation::kind::write) {
            entry.events = POLLOUT;
        }
        fds.push_back(entry);
    }

    // 2. Sleep until a socket is ready, a deadline passes, or we are woken.
    int result = poll(fds.data(), fds.size(), poll_timeout_ms());
    if (result < 0) {
        if (errno == EINTR) {
            return;  // interrupted by a signal: just go round again
        }
        throw std::system_error(errno, std::system_category(), "event_loop: poll");
    }

    // 3. The wake-up pipe only exists to end poll(); posted functions run
    //    at the start of the next round.
    if (fds[0].revents != 0) {
        drain_wake_pipe();
    }

    // 4. Resume waiters whose socket is ready or whose deadline passed.
    clock::time_point now = clock::now();
    std::vector<wait_operation*> still_waiting;

    for (std::size_t i = 0; i < waiters.size(); i++) {
        wait_operation* w = waiters[i];
        if (fds[i + 1].revents != 0) {
            w->became_ready_ = true;
            impl_->ready.push_back(w->handle_);
        } else if (w->deadline_ <= now) {
            w->became_ready_ = false;
            impl_->ready.push_back(w->handle_);
        } else {
            still_waiting.push_back(w);
        }
    }

    waiters.swap(still_waiting);
}

// How long poll() may sleep: 0 if there is already work, -1 (forever) if
// nothing has a deadline, otherwise until the earliest deadline.
int event_loop::poll_timeout_ms() const {
    if (!impl_->ready.empty()) {
        return 0;
    }

    clock::time_point earliest = no_deadline;
    for (wait_operation* w : impl_->waiters) {
        if (w->deadline_ < earliest) {
            earliest = w->deadline_;
        }
    }
    if (earliest == no_deadline) {
        return -1;
    }

    clock::time_point now = clock::now();
    if (earliest <= now) {
        return 0;
    }

    // Round up, so we never wake a moment too early and spin.
    long long ms = std::chrono::ceil<std::chrono::milliseconds>(earliest - now).count();
    if (ms > INT_MAX) {
        return INT_MAX;
    }
    return static_cast<int>(ms);
}

void event_loop::wake_up() {
    // If the pipe is full a wake-up is already pending, so a failed write
    // is fine to ignore.
    char byte = 1;
    ssize_t ignored = write(impl_->wake_write, &byte, 1);
    (void)ignored;
}

void event_loop::drain_wake_pipe() {
    char buffer[64];
    while (read(impl_->wake_read, buffer, sizeof(buffer)) > 0) {
        // keep reading until the pipe is empty
    }
}

// Free functions
event_loop& current_loop() {
    assert(current != nullptr && "no event loop is running on this thread");
    return *current;
}

void spawn(task<> t) {
    current_loop().spawn(std::move(t));
}

} // namespace rt
