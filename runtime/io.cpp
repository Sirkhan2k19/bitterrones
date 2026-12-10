// Socket operations for coroutines, built on net/socket.hpp and the event loop.

#include "runtime/io.hpp"

#include <string>
#include <system_error>
#include <utility>

namespace rt {

// After this many bytes moved without suspending, let other coroutines run
// for one round, so one fast peer can't starve the rest.
static const std::size_t YIELD_AFTER_BYTES = 64 * 1024;
static thread_local std::size_t bytes_since_suspend = 0;

static clock::time_point deadline_after(std::chrono::milliseconds timeout) {
    if (timeout <= no_timeout) {
        return no_deadline;
    }
    return clock::now() + timeout;
}

static bool should_yield(std::size_t bytes_moved) {
    bytes_since_suspend += bytes_moved;
    if (bytes_since_suspend < YIELD_AFTER_BYTES) {
        return false;
    }
    bytes_since_suspend = 0;
    return true;
}

// A sleep whose deadline has already passed: the coroutine waits one round.
static wait_operation yield_now() {
    return current_loop().sleep_until(clock::now());
}

static bool peer_went_away(const std::error_code& ec) {
    return ec == std::errc::broken_pipe || ec == std::errc::connection_reset;
}

task<net::client::socket> connect(net::client::endpoint peer, std::chrono::milliseconds timeout) {
    std::error_code ec;
    net::client::socket s = net::client::make_tcp_socket(peer.family(), ec);
    if (ec) {
        throw std::system_error(ec, "socket");
    }

    std::string where = "connect to " + peer.to_string();
    net::client::connect_status status = net::client::start_connect(s, peer, ec);
    if (status == net::client::connect_status::failed) {
        throw std::system_error(ec, where);
    }

    if (status == net::client::connect_status::in_progress) {
        bytes_since_suspend = 0;
        bool ready = co_await current_loop().wait_writable(s.native(), deadline_after(timeout));
        if (!ready) {
            throw timeout_error(where + " timed out");
        }
        ec = net::client::finish_connect(s);
        if (ec) {
            throw std::system_error(ec, where);
        }
    }

    // Send small messages (request, have) at once instead of batching them.
    ec = net::client::set_nodelay(s, true);
    if (ec) {
        throw std::system_error(ec, "set TCP_NODELAY");
    }
    co_return std::move(s);
}

task<std::size_t> read_some(const net::client::socket& s, std::span<std::byte> buffer,
                            std::chrono::milliseconds timeout) {
    clock::time_point deadline = deadline_after(timeout);

    while (true) {
        net::client::io_result r = net::client::try_recv(s, buffer);

        if (r.status == net::client::io_status::ok) {
            if (should_yield(r.n)) {
                co_await yield_now();
            }
            co_return r.n;
        }
        if (r.status == net::client::io_status::closed) {
            co_return 0;
        }
        if (r.status == net::client::io_status::error) {
            if (peer_went_away(r.ec)) {
                co_return 0;
            }
            throw std::system_error(r.ec, "read");
        }

        // Nothing to read yet.
        bytes_since_suspend = 0;
        bool ready = co_await current_loop().wait_readable(s.native(), deadline);
        if (!ready) {
            throw timeout_error("read timed out");
        }
    }
}

task<> read_exact(const net::client::socket& s, std::span<std::byte> buffer,
                  std::chrono::milliseconds timeout) {
    std::size_t done = 0;
    while (done < buffer.size()) {
        // Each read_some starts its own timeout, which makes it an idle timeout.
        std::size_t n = co_await read_some(s, buffer.subspan(done), timeout);
        if (n == 0) {
            throw connection_closed("connection closed during read");
        }
        done += n;
    }
}

task<> write_all(const net::client::socket& s, std::span<const std::byte> data,
                 std::chrono::milliseconds timeout) {
    clock::time_point deadline = deadline_after(timeout);
    std::size_t done = 0;

    while (done < data.size()) {
        net::client::io_result r = net::client::try_send(s, data.subspan(done));

        if (r.status == net::client::io_status::ok) {
            done += r.n;
            deadline = deadline_after(timeout);  // progress restarts the idle timer
            if (should_yield(r.n)) {
                co_await yield_now();
            }
            continue;
        }
        if (r.status == net::client::io_status::error) {
            if (peer_went_away(r.ec)) {
                throw connection_closed("connection closed during write");
            }
            throw std::system_error(r.ec, "write");
        }

        // The send buffer is full.
        bytes_since_suspend = 0;
        bool ready = co_await current_loop().wait_writable(s.native(), deadline);
        if (!ready) {
            throw timeout_error("write timed out");
        }
    }
}

task<incoming_connection> accept(const net::client::socket& listener) {
    while (true) {
        net::client::accept_result r = net::client::try_accept(listener);

        if (r.status == net::client::io_status::ok) {
            std::error_code ec = net::client::set_nodelay(r.conn, true);
            if (ec) {
                throw std::system_error(ec, "set TCP_NODELAY");
            }
            incoming_connection result;
            result.conn = std::move(r.conn);
            result.peer = r.peer;
            co_return std::move(result);
        }
        if (r.status == net::client::io_status::error) {
            throw std::system_error(r.ec, "accept");
        }

        bytes_since_suspend = 0;
        co_await current_loop().wait_readable(listener.native());
    }
}

wait_operation sleep_for(std::chrono::milliseconds duration) {
    return current_loop().sleep_until(clock::now() + duration);
}

} // namespace rt
