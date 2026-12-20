#include "net/udp_socket.hpp"

#include <cerrno>

#include <fcntl.h>
#include <sys/socket.h>

namespace net {

static std::error_code error_from_errno() {
    return std::error_code(errno, std::system_category());
}

static io_result failed_result(int error_number) {
    io_result result;
    if (error_number == EAGAIN || error_number == EWOULDBLOCK) {
        result.status = io_status::would_block;
    } else {
        result.status = io_status::error;
        result.ec = std::error_code(error_number, std::system_category());
    }
    return result;
}

udp_socket udp_socket::open(int family, std::error_code& ec) {
    int fd = ::socket(family, SOCK_DGRAM, 0);
    if (fd < 0) {
        ec = error_from_errno();
        return udp_socket();
    }

    // Wrap the fd right away so it is closed if configuration fails.
    udp_socket s;
    s.sock_ = socket(fd);

    int flags = fcntl(fd, F_GETFL);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0 ||
        fcntl(fd, F_SETFD, FD_CLOEXEC) < 0) {
        ec = error_from_errno();
        return udp_socket();
    }

    ec.clear();
    return s;
}

io_result udp_socket::try_send_to(std::span<const std::byte> data, const endpoint& to) const {
    while (true) {
        ssize_t sent = ::sendto(native(), data.data(), data.size(), 0, to.data(), to.size());
        if (sent >= 0) {
            io_result result;
            result.n = static_cast<std::size_t>(sent);
            return result;
        }
        if (errno != EINTR) {
            return failed_result(errno);
        }
    }
}

io_result udp_socket::try_recv_from(std::span<std::byte> buffer, endpoint& from) const {
    while (true) {
        sockaddr_storage address{};
        socklen_t length = sizeof(address);
        ssize_t received = ::recvfrom(native(), buffer.data(), buffer.size(), 0,
                                      reinterpret_cast<sockaddr*>(&address), &length);
        if (received >= 0) {
            from = endpoint(reinterpret_cast<const sockaddr*>(&address), length);
            io_result result;
            result.n = static_cast<std::size_t>(received);
            return result;
        }
        if (errno != EINTR) {
            return failed_result(errno);
        }
    }
}

} // namespace net
