// Small types shared by every part of the client.

// Owner: Siraj
// Used by: Jerome, Fernando, Cole, Siraj
#pragma once

#include <array>
#include <cstdint>
#include <vector>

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

}  // namespace bt
