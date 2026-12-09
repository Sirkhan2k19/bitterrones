// Event loop

// main():
//     rt::event_loop loop;
//     loop.spawn(my_session.run());
//     loop.run();   // returns when stop() is called or nothing is left to do
#pragma once

#include <chrono>
#include <coroutine>
#include <functional>
#include <memory>

#include "runtime/task.hpp"

namespace rt {

using clock = std::chrono::steady_clock;

class event_loop {
public:
    event_loop();
    ~event_loop();

    event_loop(const event_loop&) = delete;
    event_loop& operator=(const event_loop&) = delete;

    // Starts a task running "in the background" and returns right away.
    void spawn(task<> t);

    // Runs coroutines until stop() is called or there is no work left.
    void run();

    // Makes run() return. Safe to call from any thread.
    void stop();

    // Runs `fn` on the loop thread as soon as possible.
    void post(std::function<void()> fn);

    // Resume `h` when `fd` can be read without blocking.
    void resume_when_readable(int fd, std::coroutine_handle<> h);

    // Resume `h` when `fd` can be written without blocking.
    void resume_when_writable(int fd, std::coroutine_handle<> h);

    // Resume `h` at (or soon after) `when`.
    void resume_at(clock::time_point when, std::coroutine_handle<> h);

private:
    // kqueue (macOS) / epoll (Linux) details live in the .cpp file.
    struct impl;
    std::unique_ptr<impl> impl_;
};

// The loop currently running on this thread.
event_loop& current_loop();

// start a task without waiting for it, e.g. one task per peer connection.
void spawn(task<> t);

} // namespace rt
