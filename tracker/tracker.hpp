// Talking to the tracker.

// Owner: Jerome
// Used by: Siraj (session)
#pragma once

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

#include "common/types.hpp"
#include "net/socket.hpp"
#include "runtime/task.hpp"

namespace bt {

enum class announce_event { none, started, completed, stopped };

struct announce_request {
    sha1_hash info_hash{};
    peer_id my_id{};
    std::uint16_t port = 0;
    std::uint64_t uploaded = 0;
    std::uint64_t downloaded = 0;
    std::uint64_t left = 0;
    announce_event event = announce_event::none;
};

struct announce_response {
    std::chrono::seconds interval{1800};
    std::vector<net::client::endpoint> peers;
};

// Sends one HTTP announce to url and returns the tracker's reply.
// Throws on any failure (network error, "failure reason", bad reply).
rt::task<announce_response> announce(std::string url, announce_request request);

}  // namespace bt
