// Talking to the tracker.
// HTTP tracker announce.
// Owner: Jerome
// Used by: Siraj (session)
#pragma once

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>
#include <string_view>
#include "common/types.hpp"
#include "net/socket.hpp"
#include "runtime/task.hpp"

namespace bt {

// Value of the "event" key. 'none' means a regular announce, sent without the key.    
enum class announce_event { none, started, completed, stopped };

struct announce_request {
    std::string announce_url;            // metainfo::announce
    sha1_hash info_hash{};
    peer_id my_id{};
    std::uint16_t port = 0;
    std::uint64_t uploaded = 0;
    std::uint64_t downloaded = 0;
    std::uint64_t left = 0;
    announce_event event = announce_event::none;
    bool compact = true;                 // sends compact=1 (compact=0 when false)
    std::string ip;                      // "ip" key; left out of the URL when empty
};

struct announce_response {
    std::chrono::seconds interval{1800}; 
    std::vector<net::endpoint> peers;
};
struct announce_response2 {
    std::int64_t interval2 = 0;          // seconds to wait between regular announces   
    std::vector<PeerInfo> peers2;         // from either the dictionary list or the compact string
};

// What we send
// A new random peer id: Make one per download.
peer_id make_peer_id2();

// Escapes raw bytes for a URL query.
std::string percent_encode(std::string_view bytes);

// The full announce URL: announce_url followed by the encoded query parameters.
std::string build_announce_url(const announce_request& request);

// What we get back
// Decodes a tracker response body. Accepts compact and dictionary peer lists.
announce_response2 parse_announce_response(std::string_view body);
// Sends one HTTP announce to url and returns the tracker's reply.
// Throws on any failure (network error, "failure reason", bad reply).
rt::task<announce_response> announce(std::string url, announce_request request);
announce_response2 announce2(const announce_request& request);

}  // namespace bt
