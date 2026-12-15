// Small types shared by every part of the client.

// Owner: Siraj
// Used by: Jerome, Fernando, Cole, Siraj
#pragma once

#include <array>
#include <cstdint>
#include <vector>
#include <stdexcept>
#include <string>
#include <cstddef>
namespace bt {

using sha1_hash = std::array<unsigned char, 20>;
using peer_id = std::array<unsigned char, 20>;
using bitfield = std::vector<bool>;  // one entry per piece, true = has it

// One block of a piece.
struct block_request {
    unsigned int piece_index = 0;
    unsigned int offset = 0;
    unsigned int length = 0;
};

// Added by Jerome
// One peer from a tracker response.
struct PeerInfo {
    std::string ip;           // IP address or DNS name, as text
    std::uint16_t port = 0;
    std::string peer_id;      // 20 bytes in the dictionary format; empty in the compact format

    bool operator==(const PeerInfo&) const = default;
};

// Base class for every error this module throws.
class Error : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Malformed bencode, an invalid .torrent file, or an invalid tracker response.
class ParseError : public Error {
public:
    using Error::Error;
};

// The HTTP request failed, or the tracker answered with a "failure reason".
class TrackerError : public Error {
public:
    using Error::Error;
};
}  // namespace bt
