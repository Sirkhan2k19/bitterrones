// Event loop

// main():
//     rt::event_loop loop;
//     loop.spawn(my_session.run());
//     loop.run();   // returns when stop() is called or nothing is left to do

// Everything runs on one thread. Only post() and stop() may be called from
// other threads.
#pragma once

#include <chrono>
#include <coroutine>
#include <functional>
#include <memory>

#include "runtime/task.hpp"

namespace rt {

using clock = std::chrono::steady_clock;

// A deadline meaning "wait as long as it takes".
const clock::time_point no_deadline = clock::time_point::max();

class event_loop;

// What event_loop::wait_readable(), wait_writable() and sleep_until() return.
// co_await it to suspend the coroutine:
//     bool ready = co_await loop.wait_readable(fd, deadline);
// true means the socket is ready; false means the deadline passed first.
// For sleep_until() the result is always false and can be ignored.
class wait_operation {
public:
    bool await_ready() const noexcept { return false; }
    void await_suspend(std::coroutine_handle<> h);
    bool await_resume() const noexcept { return became_ready_; }

private:
    friend class event_loop;

    enum class kind { read, write, sleep };

    wait_operation(event_loop& loop, kind k, int fd, clock::time_point deadline);

    event_loop& loop_;
    kind kind_;
    int fd_;  // -1 for sleep
    clock::time_point deadline_;
    std::coroutine_handle<> handle_;  // the suspended coroutine
    bool became_ready_ = false;
};

class event_loop {
public:
    event_loop();
    ~event_loop();

    event_loop(const event_loop&) = delete;
    event_loop& operator=(const event_loop&) = delete;

    // Starts a task running "in the background" and returns right away.
    // The loop owns the task. If it throws, the error is logged and the
    // loop keeps going.
    void spawn(task<> t);

    // Runs coroutines until stop() is called or no spawned task is left.
    void run();

    // Makes run() return. Safe to call from any thread.
    void stop();

    // Runs `fn` on the loop thread as soon as possible. Safe to call from
    // any thread.
    void post(std::function<void()> fn);

    // ---- Low level: used by runtime/io.cpp. Other modules should not
    // ---- need these.

    // Waits until `fd` can be read without blocking, or until `deadline`.
    // Only one coroutine may wait to read a given fd at a time.
    wait_operation wait_readable(int fd, clock::time_point deadline = no_deadline);

    // Waits until `fd` can be written without blocking, or until `deadline`.
    // Only one coroutine may wait to write a given fd at a time.
    wait_operation wait_writable(int fd, clock::time_point deadline = no_deadline);

    // Waits until `when`.
    wait_operation sleep_until(clock::time_point when);

private:
    friend class wait_operation;

    // Called from wait_operation::await_suspend().
    void add_waiter(wait_operation* w);

    // The steps of one round of run().
    void run_posted_functions();
    void resume_ready_coroutines();
    void collect_finished_tasks();
    void wait_for_events();

    int poll_timeout_ms() const;
    void wake_up();
    void drain_wake_pipe();

    // The loop's data (lists, mutex, pipe) lives in the .cpp file.
    struct impl;
    std::unique_ptr<impl> impl_;
};

// The loop currently running on this thread. Only valid inside a coroutine
// started by that loop.
event_loop& current_loop();

// Start a task without waiting for it, e.g. one task per peer connection.
// Same as current_loop().spawn(t).
void spawn(task<> t);

} // namespace rt
