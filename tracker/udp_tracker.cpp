#include "tracker/udp_tracker.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <random>
#include <vector>

#include <sys/socket.h>

#include "common/types.hpp"
#include "net/udp_socket.hpp"
#include "runtime/event_loop.hpp"
#include "runtime/io.hpp"

namespace bt {

static const std::uint64_t PROTOCOL_ID = 0x41727101980;
static const std::uint32_t ACTION_CONNECT = 0;
static const std::uint32_t ACTION_ANNOUNCE = 1;
static const std::uint32_t ACTION_ERROR = 3;

// How long to wait for an answer before sending again. BEP 15 suggests
// 15 * 2^n seconds; shorter waits keep startup quick.
static const std::chrono::seconds WAITS[] = {std::chrono::seconds(5), std::chrono::seconds(10),
                                             std::chrono::seconds(15)};

// Numbers on the wire are big-endian.
static void put_u16(std::vector<std::byte>& out, std::uint16_t value) {
    out.push_back(std::byte(value >> 8));
    out.push_back(std::byte(value));
}

static void put_u32(std::vector<std::byte>& out, std::uint32_t value) {
    for (int shift = 24; shift >= 0; shift -= 8) {
        out.push_back(std::byte(value >> shift));
    }
}

static void put_u64(std::vector<std::byte>& out, std::uint64_t value) {
    for (int shift = 56; shift >= 0; shift -= 8) {
        out.push_back(std::byte(value >> shift));
    }
}

static std::uint32_t get_u32(const std::vector<std::byte>& in, std::size_t at) {
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < 4; i++) {
        value = (value << 8) | std::to_integer<std::uint32_t>(in[at + i]);
    }
    return value;
}

static std::uint64_t get_u64(const std::vector<std::byte>& in, std::size_t at) {
    return (std::uint64_t(get_u32(in, at)) << 32) | get_u32(in, at + 4);
}

static std::uint32_t random_u32() {
    static std::mt19937 random(std::random_device{}());
    return random();
}

static std::uint32_t event_code(announce_event event) {
    switch (event) {
        case announce_event::none:      return 0;
        case announce_event::completed: return 1;
        case announce_event::started:   return 2;
        case announce_event::stopped:   return 3;
    }
    return 0;
}

bool is_udp_url(const std::string& url) {
    if (url.size() < 6) {
        return false;
    }
    std::string scheme = url.substr(0, 6);
    std::transform(scheme.begin(), scheme.end(), scheme.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return scheme == "udp://";
}

// Splits udp://host:port/anything into host and port; the path is ignored.
static void parse_udp_url(const std::string& url, std::string& host, unsigned short& port) {
    std::string rest = url.substr(6);
    std::size_t slash = rest.find('/');
    if (slash != std::string::npos) {
        rest = rest.substr(0, slash);
    }

    std::size_t colon = rest.rfind(':');
    if (colon == std::string::npos || colon == 0 || colon + 1 == rest.size()) {
        throw TrackerError("UDP tracker URL needs a host and a port: " + url);
    }
    host = rest.substr(0, colon);
    if (host.size() >= 2 && host.front() == '[' && host.back() == ']') {
        host = host.substr(1, host.size() - 2);  // [IPv6 address]
    }

    unsigned long value = 0;
    for (char c : rest.substr(colon + 1)) {
        if (c < '0' || c > '9') {
            throw TrackerError("bad port in UDP tracker URL: " + url);
        }
        value = value * 10 + static_cast<unsigned long>(c - '0');
        if (value > 65535) {
            throw TrackerError("bad port in UDP tracker URL: " + url);
        }
    }
    if (value == 0) {
        throw TrackerError("bad port in UDP tracker URL: " + url);
    }
    port = static_cast<unsigned short>(value);
}

// Sends `request` and waits for the matching reply: from the tracker, with
// the expected action and transaction id, and at least `min_size` bytes.
// Anything else is ignored. Sends again after each wait.
static rt::task<std::vector<std::byte>> exchange(const net::udp_socket& s,
                                                 const net::endpoint& tracker,
                                                 const std::vector<std::byte>& request,
                                                 std::uint32_t action,
                                                 std::uint32_t transaction_id,
                                                 std::size_t min_size) {
    for (std::chrono::seconds wait : WAITS) {
        co_await rt::send_to(s, request, tracker);
        rt::clock::time_point deadline = rt::clock::now() + wait;

        while (rt::clock::now() < deadline) {
            std::vector<std::byte> reply(64 * 1024);
            net::endpoint from;
            auto time_left = std::chrono::duration_cast<std::chrono::milliseconds>(
                deadline - rt::clock::now());
            if (time_left.count() <= 0) {
                break;
            }

            std::size_t size = 0;
            bool timed_out = false;
            try {
                size = co_await rt::recv_from(s, reply, from, time_left);
            } catch (const rt::timeout_error&) {
                timed_out = true;
            }
            if (timed_out) {
                break;
            }

            reply.resize(size);
            if (!(from == tracker) || size < 8 || get_u32(reply, 4) != transaction_id) {
                continue;
            }
            if (get_u32(reply, 0) == ACTION_ERROR) {
                std::string message(reinterpret_cast<const char*>(reply.data()) + 8, size - 8);
                throw TrackerError("tracker refused the request: " + message);
            }
            if (get_u32(reply, 0) == action && size >= min_size) {
                co_return reply;
            }
        }
    }
    throw TrackerError("UDP tracker did not answer");
}

rt::task<announce_response2> udp_announce(announce_request request) {
    std::string host;
    unsigned short port = 0;
    parse_udp_url(request.announce_url, host, port);

    // Only IPv4: over IPv6, BEP 15 replies use a different peer format.
    std::error_code ec;
    std::vector<net::endpoint> found = net::resolve(host, port, ec);
    net::endpoint tracker;
    bool have_address = false;
    for (const net::endpoint& address : found) {
        if (address.family() == AF_INET) {
            tracker = address;
            have_address = true;
            break;
        }
    }
    if (ec || !have_address) {
        throw TrackerError("could not find an IPv4 address for UDP tracker " + host);
    }

    net::udp_socket s = net::udp_socket::open(AF_INET, ec);
    if (ec) {
        throw TrackerError("could not open a UDP socket: " + ec.message());
    }

    // Connect: get a connection id (valid about a minute, so get a new one each time).
    std::uint32_t transaction_id = random_u32();
    std::vector<std::byte> connect_request;
    put_u64(connect_request, PROTOCOL_ID);
    put_u32(connect_request, ACTION_CONNECT);
    put_u32(connect_request, transaction_id);
    std::vector<std::byte> connect_reply =
        co_await exchange(s, tracker, connect_request, ACTION_CONNECT, transaction_id, 16);
    std::uint64_t connection_id = get_u64(connect_reply, 8);

    // Announce: 98 bytes.
    transaction_id = random_u32();
    std::vector<std::byte> announce;
    put_u64(announce, connection_id);
    put_u32(announce, ACTION_ANNOUNCE);
    put_u32(announce, transaction_id);
    for (auto b : request.info_hash) {
        announce.push_back(std::byte(b));
    }
    for (auto b : request.my_id) {
        announce.push_back(std::byte(b));
    }
    put_u64(announce, request.downloaded);
    put_u64(announce, request.left);
    put_u64(announce, request.uploaded);
    put_u32(announce, event_code(request.event));
    put_u32(announce, 0);             // IP address: 0 means "the one this came from"
    put_u32(announce, random_u32());  // key
    put_u32(announce, 0xFFFFFFFF);    // number of peers wanted: -1, the tracker's default
    put_u16(announce, request.port);

    std::vector<std::byte> reply =
        co_await exchange(s, tracker, announce, ACTION_ANNOUNCE, transaction_id, 20);

    // Reply: action, transaction id, interval, leechers, seeders, then 6 bytes per peer.
    announce_response2 response;
    response.interval2 = get_u32(reply, 8);
    if (response.interval2 <= 0) {
        response.interval2 = 1800;
    }
    for (std::size_t i = 20; i + 6 <= reply.size(); i += 6) {
        PeerInfo peer;
        peer.ip = std::to_string(std::to_integer<int>(reply[i])) + "." +
                  std::to_string(std::to_integer<int>(reply[i + 1])) + "." +
                  std::to_string(std::to_integer<int>(reply[i + 2])) + "." +
                  std::to_string(std::to_integer<int>(reply[i + 3]));
        peer.port = static_cast<std::uint16_t>((std::to_integer<int>(reply[i + 4]) << 8) |
                                               std::to_integer<int>(reply[i + 5]));
        if (peer.port != 0) {
            response.peers2.push_back(peer);
        }
    }
    co_return response;
}

} // namespace bt
