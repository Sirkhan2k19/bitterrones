// Everything between a TorrentMeta and a list of peers.
// make_peer_id, percent_encode, build_announce_url   (what we send)
// parse_announce_response                            (what we get back)
// announce = build URL -> http_get (libcurl) -> parse

#include "bt/tracker.hpp"

#include <random>
#include <stdexcept>
#include <string>

#include "bt/bencode_util.hpp"
#include "bt/http_client.hpp"

namespace bt {

namespace {

// Peer id prefix in "-XXnnnn-" style: '-', a 2-letter client code, a 4-digit version, '-'.
constexpr std::string_view kPeerIdPrefix = "-ZZ0001-";

std::string_view event_name(announce_event event) {
    switch (event) {
    case announce_event::started:   return "started";
    case announce_event::completed: return "completed";
    case announce_event::stopped:   return "stopped";
    case announce_event::none:      break;
    }
    return {};
}

bool starts_with_ignoring_case(std::string_view text, std::string_view prefix) {
    if (text.size() < prefix.size()) {
        return false;
    }
    for (std::size_t i = 0; i < prefix.size(); ++i) {
        const char c = text[i];
        const char lower = (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
        if (lower != prefix[i]) {
            return false;
        }
    }
    return true;
}

std::string_view as_chars(const sha1_hash& bytes) {
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

// One peer in the compact format.
PeerInfo compact_peer(std::string_view six) {
    auto byte = [&](std::size_t i) { return static_cast<unsigned>(static_cast<unsigned char>(six[i])); };
    PeerInfo peer;
    peer.ip = std::to_string(byte(0)) + '.' + std::to_string(byte(1)) + '.' + std::to_string(byte(2)) + '.' + std::to_string(byte(3));
    peer.port = static_cast<std::uint16_t>(byte(4) << 8 | byte(5));  
    return peer;
}

// One peer in the dictionary format.
PeerInfo dictionary_peer(const bencode::bview& value) {
    const auto entry = as_dict(value, "peers entry");
    PeerInfo peer;
    peer.ip = std::string(require_string(entry, "ip"));
    if (peer.ip.empty()) {
        throw ParseError("peer 'ip' is empty");
    }
    const std::int64_t port = require_int(entry, "port");
    if (port < 1 || port > 65535) {
        throw ParseError("peer 'port' must be between 1 and 65535 (got " + std::to_string(port) + ")");
    }
    peer.port = static_cast<std::uint16_t>(port);
    if (entry.contains("peer id")) {    
        peer.peer_id = std::string(require_string(entry, "peer id"));
        if (peer.peer_id.size() != kHashSize) {
            throw ParseError("peer 'peer id' must be 20 bytes");
        }
    }
    return peer;
}

}

// What we send
peer_id make_peer_id() {
    static constexpr std::string_view kChars =
        "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
    std::random_device seed;                                   // OS randomness, used once as a seed
    std::mt19937 generator(seed());
    std::uniform_int_distribution<std::size_t> pick(0, kChars.size() - 1);

    peer_id id{};
    for (std::size_t i = 0; i < id.size(); ++i) {
        id[i] = static_cast<std::uint8_t>(i < kPeerIdPrefix.size() ? kPeerIdPrefix[i] : kChars[pick(generator)]);
    }
    return id;
}

std::string percent_encode(std::string_view bytes) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(bytes.size() * 3);
    for (const char c : bytes) {
        const auto b = static_cast<unsigned char>(c);          
        const bool unreserved = (b >= 'A' && b <= 'Z') || (b >= 'a' && b <= 'z') || (b >= '0' && b <= '9') || b == '-' || b == '.' || b == '_' || b == '~';
        if (unreserved) {
            out.push_back(static_cast<char>(b));
        } else {
            out.push_back('%');
            out.push_back(kHex[b >> 4]);
            out.push_back(kHex[b & 0x0F]);
        }
    }
    return out;
}

std::string build_announce_url(const announce_request& request) {
    const std::string& base = request.announce_url;
    if (!starts_with_ignoring_case(base, "http://") && !starts_with_ignoring_case(base, "https://")) {
        throw TrackerError("only http:// and https:// trackers are supported, not '" + base + "'");
    }
    if (request.uploaded < 0 || request.downloaded < 0 || request.left < 0) {
        throw std::invalid_argument("build_announce_url: uploaded, downloaded and left must not be negative");
    }

   
    std::string url = base;
    url += (base.find('?') == std::string::npos) ? '?' : '&';
    url += "info_hash=" + percent_encode(as_chars(request.info_hash));
    url += "&peer_id=" + percent_encode(as_chars(request.my_id));
    url += "&port=" + std::to_string(request.port);
    url += "&uploaded=" + std::to_string(request.uploaded);
    url += "&downloaded=" + std::to_string(request.downloaded);
    url += "&left=" + std::to_string(request.left);
    url += request.compact ? "&compact=1" : "&compact=0";
    if (request.event != announce_event::none) {
        url += "&event=";
        url += event_name(request.event);
    }
    if (!request.ip.empty()) {
        url += "&ip=" + percent_encode(request.ip);
    }
    return url;
}

// What we get back 
announce_response parse_announce_response(std::string_view body) {
    const DecodedDoc doc{std::string(body)};
    const auto root = as_dict(doc.root(), "tracker response");

    // A failed request: 
    if (root.contains("failure reason")) {
        throw TrackerError("tracker refused the request: " + std::string(require_string(root, "failure reason")));
    }

    announce_response response;
    response.interval = require_int(root, "interval");
    if (response.interval <= 0) {
        throw ParseError("'interval' must be greater than 0");
    }

    // "peers" comes in one of two formats.
    const bencode::bview peers = require_value(root, "peers");
    if (bencode::holds_string(peers)) {
        const std::string_view compact = bencode::get_string(peers);
        if (compact.size() % 6 != 0) {
            throw ParseError("compact 'peers' length must be a multiple of 6 (got " + std::to_string(compact.size()) + ")");
        }
        for (std::size_t i = 0; i < compact.size(); i += 6) {
            PeerInfo peer = compact_peer(compact.substr(i, 6));
            if (peer.port != 0) {                          
                response.peers.push_back(std::move(peer));
            }
        }
    } else if (bencode::holds_list(peers)) {
        for (const bencode::bview entry : bencode::get_list(peers)) {
            response.peers.push_back(dictionary_peer(entry));
        }
    } else {
        throw ParseError("'peers' must be a string (compact) or a list (dictionaries)");
    }
    return response;
}

// The whole round trip
announce_response announce(const announce_request& request) {
    const std::string url = build_announce_url(request);   
    const std::string body = http_get(url);                
    return parse_announce_response(body);                  
}

}
