// A thin wrapper around the POSIX socket API (Linux and macOS).
//
// All sockets are non-blocking. Nothing here throws: failures come back as a
// std::error_code or as an io_status value.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <system_error>
#include <vector>

#include <sys/socket.h>

namespace net {
namespace client {

// ---------------------------------------------------------------------------
// socket: owns one file descriptor and closes it when destroyed.
// It can be moved but not copied, so exactly one object owns each fd.
// ---------------------------------------------------------------------------
class socket {
public:
    socket() noexcept = default;
    explicit socket(int fd) noexcept : fd_(fd) {}
    ~socket();

    socket(const socket&) = delete;
    socket& operator=(const socket&) = delete;
    socket(socket&& other) noexcept;
    socket& operator=(socket&& other) noexcept;

    int native() const noexcept { return fd_; }
    bool valid() const noexcept { return fd_ >= 0; }
    void close() noexcept;
    int release() noexcept;  // stop owning the fd and return it

private:
    int fd_ = -1;
};

// ---------------------------------------------------------------------------
// endpoint: an IPv4 or IPv6 address plus a port.
// ---------------------------------------------------------------------------
class endpoint {
public:
    endpoint() = default;
    endpoint(const sockaddr* address, socklen_t length);

    // Builds an endpoint from the 6-byte peer format trackers use.
    static endpoint from_compact_ipv4(std::span<const std::byte, 6> bytes);

    const sockaddr* data() const noexcept;
    socklen_t size() const noexcept { return len_; }
    int family() const noexcept;
    std::uint16_t port() const noexcept;
    std::span<const std::byte> address_bytes() const noexcept;
    std::string to_string() const;

    friend bool operator==(const endpoint& a, const endpoint& b) noexcept;

private:
    sockaddr_storage storage_{};
    socklen_t len_ = 0;
};

// Hash function so endpoint can be a key in unordered_map / unordered_set.
struct endpoint_hash {
    std::size_t operator()(const endpoint& e) const noexcept;
};

std::vector<endpoint> resolve(const std::string& host, std::uint16_t port, std::error_code& ec);

// ---------------------------------------------------------------------------
// Results of non-blocking operations
// ---------------------------------------------------------------------------
enum class io_status {
    ok,           // n bytes were transferred
    would_block,  // nothing to do right now; try again later
    closed,       // the peer closed the connection
    error         // see ec
};

struct io_result {
    io_status status = io_status::ok;
    std::size_t n = 0;
    std::error_code ec;
};

// ---------------------------------------------------------------------------
// Connecting
// ---------------------------------------------------------------------------
socket make_tcp_socket(int family, std::error_code& ec);

enum class connect_status { connected, in_progress, failed };

connect_status start_connect(const socket& s, const endpoint& to, std::error_code& ec);
std::error_code finish_connect(const socket& s);

// ---------------------------------------------------------------------------
// Listening and accepting
// ---------------------------------------------------------------------------
socket listen_tcp(const endpoint& bind_to, int backlog, std::error_code& ec);

struct accept_result {
    io_status status = io_status::ok;
    socket conn;
    endpoint peer;
    std::error_code ec;
};

accept_result try_accept(const socket& listener);

// ---------------------------------------------------------------------------
// Sending and receiving
// ---------------------------------------------------------------------------
io_result try_recv(const socket& sock, std::span<std::byte> buffer);
io_result try_send(const socket& sock, std::span<const std::byte> buffer);

// ---------------------------------------------------------------------------
// Extras
// ---------------------------------------------------------------------------
std::error_code set_nodelay(const socket& s, bool on);
void ignore_sigpipe();
endpoint local_endpoint(const socket& s, std::error_code& ec);

} // namespace client
} // namespace net
