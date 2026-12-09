// A thin wrapper around the POSIX socket API.
//
// Every socket created here is non-blocking. Functions never throw: failures
// are reported through a std::error_code or an io_status value instead.

#include "net/socket.hpp"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <signal.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>

#if !defined(__linux__) && !defined(__APPLE__)
#error "The socket code supports Linux and macOS only"
#endif

namespace net {
namespace client {

// Error helpers

// Turns the current value of errno into an error_code.
static std::error_code error_from_errno() {
    return std::error_code(errno, std::system_category());
}

// getaddrinfo() reports failures with its own codes (EAI_*), not errno
// values, so it needs its own error category to produce readable messages.
class getaddrinfo_error_category : public std::error_category {
public:
    const char* name() const noexcept override {
        return "getaddrinfo";
    }

    std::string message(int code) const override {
        return gai_strerror(code);
    }
};

static std::error_code error_from_getaddrinfo(int code) {
    static getaddrinfo_error_category category;
    return std::error_code(code, category);
}

// "Would block" means: nothing to do right now, try again later.
// (On macOS EAGAIN and EWOULDBLOCK are the same number.)
static bool is_would_block(int error_number) {
    return error_number == EAGAIN || error_number == EWOULDBLOCK;
}

// io_result helpers

static io_result make_ok_result(std::size_t bytes) {
    io_result result;
    result.status = io_status::ok;
    result.n = bytes;
    return result;
}

static io_result make_closed_result() {
    io_result result;
    result.status = io_status::closed;
    return result;
}

static io_result make_failed_result(int error_number) {
    io_result result;
    if (is_would_block(error_number)) {
        result.status = io_status::would_block;
    } else {
        result.status = io_status::error;
        result.ec = std::error_code(error_number, std::system_category());
    }
    return result;
}

// Descriptor setup

// Puts a freshly created descriptor into the mode the rest of this code
// expects:
//   - non-blocking, so reads and writes return immediately;
//   - close-on-exec, so child processes do not inherit it;
//   - (macOS only) no SIGPIPE when writing to a closed connection.
//     Linux gets the same effect from the MSG_NOSIGNAL flag on send().
static std::error_code configure_new_fd(int fd) {
    int flags = fcntl(fd, F_GETFL);
    if (flags < 0) {
        return error_from_errno();
    }
    if (fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        return error_from_errno();
    }
    if (fcntl(fd, F_SETFD, FD_CLOEXEC) < 0) {
        return error_from_errno();
    }

#ifdef __APPLE__
    int one = 1;
    if (setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one)) < 0) {
        return error_from_errno();
    }
#endif

    return std::error_code();
}

#ifdef __linux__
static const int SEND_FLAGS = MSG_NOSIGNAL;
#else
static const int SEND_FLAGS = 0;
#endif

// socket

socket::~socket() {
    close();
}

// Moving takes the descriptor and leaves the other socket empty, so only
// one object ever closes it.
socket::socket(socket&& other) noexcept {
    fd_ = other.fd_;
    other.fd_ = -1;
}

socket& socket::operator=(socket&& other) noexcept {
    if (this != &other) {
        close();
        fd_ = other.fd_;
        other.fd_ = -1;
    }
    return *this;
}

void socket::close() noexcept {
    if (fd_ < 0) {
        return;
    }
    // Do not retry close() on EINTR: on Linux the descriptor is already
    // gone, and a retry could close one that another thread just opened.
    ::close(fd_);
    fd_ = -1;
}

// Gives up ownership: the caller becomes responsible for closing the fd.
int socket::release() noexcept {
    int fd = fd_;
    fd_ = -1;
    return fd;
}

// endpoint: an IPv4 or IPv6 address plus a port

// The address is stored in a generic sockaddr_storage. These two helpers
// view it as the IPv4 or IPv6 struct; only call them after checking family().
static const sockaddr_in* as_ipv4(const sockaddr_storage& storage) {
    return reinterpret_cast<const sockaddr_in*>(&storage);
}

static const sockaddr_in6* as_ipv6(const sockaddr_storage& storage) {
    return reinterpret_cast<const sockaddr_in6*>(&storage);
}

endpoint::endpoint(const sockaddr* address, socklen_t length) {
    if (length > sizeof(storage_)) {
        length = sizeof(storage_);
    }
    std::memcpy(&storage_, address, length);
    len_ = length;
}

// BitTorrent trackers send peers as 6 bytes: a 4-byte IPv4 address followed
// by a 2-byte port, both in network byte order. sockaddr_in also stores them
// in network byte order, so the bytes are copied as they are.
endpoint endpoint::from_compact_ipv4(std::span<const std::byte, 6> bytes) {
    sockaddr_in address;
    std::memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
#ifdef __APPLE__
    address.sin_len = sizeof(address);
#endif
    std::memcpy(&address.sin_addr, bytes.data(), 4);
    std::memcpy(&address.sin_port, bytes.data() + 4, 2);

    return endpoint(reinterpret_cast<const sockaddr*>(&address), sizeof(address));
}

const sockaddr* endpoint::data() const noexcept {
    return reinterpret_cast<const sockaddr*>(&storage_);
}

int endpoint::family() const noexcept {
    if (len_ == 0) {
        return AF_UNSPEC;
    }
    return storage_.ss_family;
}

std::uint16_t endpoint::port() const noexcept {
    if (family() == AF_INET) {
        return ntohs(as_ipv4(storage_)->sin_port);
    }
    if (family() == AF_INET6) {
        return ntohs(as_ipv6(storage_)->sin6_port);
    }
    return 0;
}

// The raw address bytes: 4 for IPv4, 16 for IPv6, none otherwise.
std::span<const std::byte> endpoint::address_bytes() const noexcept {
    const void* address = nullptr;
    std::size_t size = 0;

    if (family() == AF_INET) {
        address = &as_ipv4(storage_)->sin_addr;
        size = sizeof(in_addr);
    } else if (family() == AF_INET6) {
        address = &as_ipv6(storage_)->sin6_addr;
        size = sizeof(in6_addr);
    }

    return std::span<const std::byte>(static_cast<const std::byte*>(address), size);
}

// Formats as "1.2.3.4:6881" or "[::1]:6881".
std::string endpoint::to_string() const {
    char text[INET6_ADDRSTRLEN] = {};
    std::string port_text = std::to_string(port());

    if (family() == AF_INET) {
        if (inet_ntop(AF_INET, &as_ipv4(storage_)->sin_addr, text, sizeof(text)) == nullptr) {
            return "<invalid>";
        }
        return std::string(text) + ":" + port_text;
    }

    if (family() == AF_INET6) {
        if (inet_ntop(AF_INET6, &as_ipv6(storage_)->sin6_addr, text, sizeof(text)) == nullptr) {
            return "<invalid>";
        }
        return "[" + std::string(text) + "]:" + port_text;
    }

    return "<unspecified>";
}

// Two endpoints are equal when family, port and address all match.
// (Comparing the whole sockaddr would also compare padding and other
// fields we do not care about.)
bool operator==(const endpoint& a, const endpoint& b) noexcept {
    if (a.family() != b.family()) {
        return false;
    }
    if (a.port() != b.port()) {
        return false;
    }

    std::span<const std::byte> a_bytes = a.address_bytes();
    std::span<const std::byte> b_bytes = b.address_bytes();
    if (a_bytes.size() != b_bytes.size()) {
        return false;
    }
    return std::memcmp(a_bytes.data(), b_bytes.data(), a_bytes.size()) == 0;
}

// Lets endpoint be used as a key in std::unordered_map / unordered_set.
// Equal endpoints always produce the same text, so hashing the text is
// consistent with operator==.
std::size_t endpoint_hash::operator()(const endpoint& e) const noexcept {
    return std::hash<std::string>()(e.to_string());
}

// Name resolution

// Looks up a host name (or numeric address) and returns every distinct
// address it maps to, IPv4 and IPv6.
std::vector<endpoint> resolve(const std::string& host, std::uint16_t port,
                              std::error_code& ec) {
    addrinfo hints;
    std::memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;      // both IPv4 and IPv6
    hints.ai_socktype = SOCK_STREAM;  // TCP

    std::string port_text = std::to_string(port);
    addrinfo* list = nullptr;
    int rc = getaddrinfo(host.c_str(), port_text.c_str(), &hints, &list);
    if (rc != 0) {
        if (rc == EAI_SYSTEM) {
            ec = error_from_errno();
        } else {
            ec = error_from_getaddrinfo(rc);
        }
        return std::vector<endpoint>();
    }

    std::vector<endpoint> results;
    for (addrinfo* entry = list; entry != nullptr; entry = entry->ai_next) {
        if (entry->ai_addr == nullptr) {
            continue;
        }
        endpoint candidate(entry->ai_addr, entry->ai_addrlen);

        // getaddrinfo can return the same address more than once.
        bool already_seen = false;
        for (const endpoint& existing : results) {
            if (existing == candidate) {
                already_seen = true;
                break;
            }
        }
        if (!already_seen) {
            results.push_back(candidate);
        }
    }
    freeaddrinfo(list);

    ec.clear();
    return results;
}

// Creating and connecting a socket

socket make_tcp_socket(int family, std::error_code& ec) {
    int fd = ::socket(family, SOCK_STREAM, 0);
    if (fd < 0) {
        ec = error_from_errno();
        return socket();
    }

    // Wrap the fd right away so it is closed if configuration fails.
    socket s(fd);
    ec = configure_new_fd(fd);
    if (ec) {
        return socket();
    }
    return s;
}

// Starts a non-blocking connect. Usually returns in_progress: wait until the
// socket is writable, then call finish_connect() to learn the outcome.
connect_status start_connect(const socket& s, const endpoint& to, std::error_code& ec) {
    if (connect(s.native(), to.data(), to.size()) == 0) {
        ec.clear();
        return connect_status::connected;
    }

    int error_number = errno;
    // EINTR does not cancel the connect: it carries on in the background,
    // just like EINPROGRESS.
    if (error_number == EINPROGRESS || error_number == EINTR) {
        ec.clear();
        return connect_status::in_progress;
    }

    ec = std::error_code(error_number, std::system_category());
    return connect_status::failed;
}

// Call once the socket is writable. Returns an empty error_code on success.
std::error_code finish_connect(const socket& s) {
    int connect_error = 0;
    socklen_t length = sizeof(connect_error);
    if (getsockopt(s.native(), SOL_SOCKET, SO_ERROR, &connect_error, &length) < 0) {
        return error_from_errno();
    }
    if (connect_error != 0) {
        return std::error_code(connect_error, std::system_category());
    }
    return std::error_code();
}

// Listening and Accepting

socket listen_tcp(const endpoint& bind_to, int backlog, std::error_code& ec) {
    socket s = make_tcp_socket(bind_to.family(), ec);
    if (ec) {
        return socket();
    }

    // Allow restarting the program right away on the same port.
    int one = 1;
    if (setsockopt(s.native(), SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one)) < 0) {
        ec = error_from_errno();
        return socket();
    }
    if (bind(s.native(), bind_to.data(), bind_to.size()) < 0) {
        ec = error_from_errno();
        return socket();
    }
    if (listen(s.native(), backlog) < 0) {
        ec = error_from_errno();
        return socket();
    }

    ec.clear();
    return s;
}

accept_result try_accept(const socket& listener) {
    accept_result result;

    sockaddr_storage peer_address;
    socklen_t peer_length = sizeof(peer_address);
    sockaddr* peer = reinterpret_cast<sockaddr*>(&peer_address);

    int fd = accept(listener.native(), peer, &peer_length);
    if (fd < 0) {
        int error_number = errno;
        // ECONNABORTED: the client gave up before we accepted it.
        // EINTR: interrupted by a signal.
        // Either way there is simply nothing to accept right now.
        if (is_would_block(error_number) || error_number == ECONNABORTED ||
            error_number == EINTR) {
            result.status = io_status::would_block;
        } else {
            result.status = io_status::error;
            result.ec = std::error_code(error_number, std::system_category());
        }
        return result;
    }

    result.conn = socket(fd);
    std::error_code ec = configure_new_fd(fd);
    if (ec) {
        result.conn.close();
        result.status = io_status::error;
        result.ec = ec;
        return result;
    }

    result.peer = endpoint(peer, peer_length);
    result.status = io_status::ok;
    return result;
}

// Sending and Receiving 

io_result try_recv(const socket& sock, std::span<std::byte> buffer) {
    if (buffer.empty()) {
        return make_ok_result(0);
    }

    while (true) {
        ssize_t received = recv(sock.native(), buffer.data(), buffer.size(), 0);
        if (received > 0) {
            return make_ok_result(static_cast<std::size_t>(received));
        }
        if (received == 0) {
            return make_closed_result();  // the peer closed the connection
        }
        if (errno != EINTR) {
            return make_failed_result(errno);
        }
        // Interrupted by a signal before any data arrived: try again.
    }
}

io_result try_send(const socket& sock, std::span<const std::byte> buffer) {
    if (buffer.empty()) {
        return make_ok_result(0);
    }

    while (true) {
        ssize_t sent = send(sock.native(), buffer.data(), buffer.size(), SEND_FLAGS);
        if (sent >= 0) {
            return make_ok_result(static_cast<std::size_t>(sent));
        }
        if (errno != EINTR) {
            return make_failed_result(errno);
        }
        // Interrupted by a signal before any data was sent: try again.
    }
}

// Extras

// Disables Nagle's algorithm so small messages are sent immediately.
std::error_code set_nodelay(const socket& s, bool on) {
    int value = on ? 1 : 0;
    if (setsockopt(s.native(), IPPROTO_TCP, TCP_NODELAY, &value, sizeof(value)) < 0) {
        return error_from_errno();
    }
    return std::error_code();
}

// Writing to a closed connection raises SIGPIPE, which kills the process by
// default. Ignoring it makes send() return an EPIPE error instead.
void ignore_sigpipe() {
    signal(SIGPIPE, SIG_IGN);
}

// The local address a socket is bound to. Useful after binding to port 0
// to find out which port the OS picked.
endpoint local_endpoint(const socket& s, std::error_code& ec) {
    sockaddr_storage address;
    socklen_t length = sizeof(address);
    if (getsockname(s.native(), reinterpret_cast<sockaddr*>(&address), &length) < 0) {
        ec = error_from_errno();
        return endpoint();
    }
    ec.clear();
    return endpoint(reinterpret_cast<const sockaddr*>(&address), length);
}

} // namespace client
} // namespace net
