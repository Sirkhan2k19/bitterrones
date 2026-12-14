// Small types shared by every part of the client.

// Owner: Siraj
// Used by: Jerome, Fernando, Cole, Siraj
#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace bt {

using sha1_hash = std::array<std::uint8_t, 20>;
using peer_id = std::array<std::uint8_t, 20>;
using bitfield = std::vector<bool>;  // one entry per piece, true = has it

// One block of a piece.
struct block_request {
    std::uint32_t piece_index = 0;
    std::uint32_t offset = 0;
    std::uint32_t length = 0;
};

}  // namespace bt
