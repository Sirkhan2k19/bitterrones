// Running slow, blocking work (disk writes, SHA-1) off the event loop.
//
// Owner: Person A (Siraj).
// Used by: Person D (Cole, disk I/O and piece verification).
//
// Anything that blocks (file I/O, hashing a whole piece) would freeze every
// connection if it ran on the event loop thread. run_in_background() runs it
// on a worker thread instead, and the coroutine continues on the loop thread
// once it is done:
//
//     bool ok = false;
//     co_await rt::run_in_background([&] {
//         ok = (sha1_of(piece_data) == expected_hash);
//     });
//     // back on the loop thread here; `ok` is set
//
// Capturing local variables by reference ([&]) is safe here because the
// coroutine waits for the work to finish before those variables go away.
#pragma once

#include <functional>

#include "runtime/task.hpp"

namespace rt {

// Runs `work` on a worker thread and waits for it to finish. If `work`
// throws, the exception is rethrown from the co_await.
//
// `work` must not touch anything the event loop thread is using at the same
// time (connections, the piece picker...). Give it its own data.
task<> run_in_background(std::function<void()> work);

} // namespace rt
