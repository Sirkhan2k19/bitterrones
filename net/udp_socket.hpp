// A non-blocking UDP socket, used for UDP tracker announces (BEP 15).
//
// Like socket.hpp, nothing here throws: failures come back as an io_result.
#pragma once

#include <cstddef>
#include <span>
#include <system_error>

#include "net/socket.hpp"

namespace net {

// udp_socket: owns one UDP descriptor and closes it when destroyed.
// It can be moved but not copied.
class udp_socket {
public:
    udp_socket() noexcept = default;

    // Opens an unbound UDP socket for AF_INET or AF_INET6. The system picks
    // the local port when the first datagram is sent.
    static udp_socket open(int family, std::error_code& ec);

    int native() const noexcept { return sock_.native(); }
    bool valid() const noexcept { return sock_.valid(); }

    // Sends one datagram to `to`. would_block means the send buffer is full.
    io_result try_send_to(std::span<const std::byte> data, const endpoint& to) const;

    // Receives one datagram and records who sent it. A datagram larger than
    // the buffer is cut off at buffer.size().
    io_result try_recv_from(std::span<std::byte> buffer, endpoint& from) const;

private:
    socket sock_;
};

} // namespace net
