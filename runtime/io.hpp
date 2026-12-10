// Waiting on the network and on timers, from inside a coroutine.

// Owner: Siraj
// Used by: Jerome, tracker HTTP requests
//          Fernando, peer connections and timeouts
//          Cole, download loop

// Call every function here with co_await:
//     net::client::socket s = co_await rt::connect(peer, std::chrono::seconds(5));
//     co_await rt::write_all(s, request_bytes);
//     co_await rt::read_exact(s, header);

// Errors are reported by throwing:
//   - std::system_error      the OS reported an error (e.g. connection refused)
//   - rt::timeout_error      the timeout passed before the operation finished
//   - rt::connection_closed  the peer closed or reset the connection during
//                            read_exact() or write_all()

// Timeouts measure idle time: the timer restarts whenever bytes move, so a
// slow but steady peer is never cut off.

// The socket and buffer are borrowed, not copied: they must stay alive until
// the co_await finishes. Writing co_await on the same line as the call (as
// above) always satisfies this.
#pragma once

#include <chrono>
#include <cstddef>
#include <span>
#include <stdexcept>

#include "net/socket.hpp"
#include "runtime/event_loop.hpp"
#include "runtime/task.hpp"

namespace rt {

class timeout_error : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class connection_closed : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Pass as the timeout to wait as long as it takes.
const std::chrono::milliseconds no_timeout(0);

// Opens a TCP connection to `peer`, with TCP_NODELAY on.
task<net::client::socket> connect(net::client::endpoint peer,
                                  std::chrono::milliseconds timeout = no_timeout);

// Waits until at least one byte arrives, reads what is available (up to
// buffer.size()) and returns how many bytes were read.
// Returns 0 if the peer closed or reset the connection.
task<std::size_t> read_some(const net::client::socket& s, std::span<std::byte> buffer,
                            std::chrono::milliseconds timeout = no_timeout);

// Reads exactly buffer.size() bytes. Throws connection_closed if the peer
// closes the connection first.
task<> read_exact(const net::client::socket& s, std::span<std::byte> buffer,
                  std::chrono::milliseconds timeout = no_timeout);

// Sends every byte in `data`. Throws connection_closed if the peer has
// closed or reset the connection.
task<> write_all(const net::client::socket& s, std::span<const std::byte> data,
                 std::chrono::milliseconds timeout = no_timeout);

// A connection accepted by accept().
struct incoming_connection {
    net::client::socket conn;
    net::client::endpoint peer;
};

// Waits for the next incoming connection on a socket from
// net::client::listen_tcp(). Only needed for seeding.
task<incoming_connection> accept(const net::client::socket& listener);

// Pauses this coroutine (not the whole program) for `duration`.
wait_operation sleep_for(std::chrono::milliseconds duration);

} // namespace rt
