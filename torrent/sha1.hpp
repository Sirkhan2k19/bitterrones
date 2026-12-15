// SHA-1, for the info hash and for checking pieces.

// Owner: Jerome
// Used by: Cole (storage)
// BitTorrent uses SHA-1 in two places:
//   - info_hash:  sha1(doc.raw(info)), the exact bencoded bytes of the "info" dictionary.
//                 Sent percent-encoded to the tracker and raw in the peer handshake.
//   - pieces:     the "pieces" string is a list of 20-byte SHA-1 hashes, one per piece.
//                 verify_piece() checks downloaded data against them.
#pragma once

#include <cstddef>
#include <vector>
#include <string>
#include <string_view>
#include "common/types.hpp"

namespace bt {

sha1_hash sha1_of(std::vector<std::byte> data);
struct metainfo;

// SHA-1 of a block of raw bytes (binary-safe: zero bytes and bytes above 127 are fine).
sha1_hash sha1(std::string_view bytes);

// 40 lowercase hex characters, for logs and tests only.
std::string to_hex(const sha1_hash& digest);

// True if 'data' is exactly piece_size(index) bytes and hashes to piece_hashes[index].
// Returns false for a bad index, a wrong size or a wrong hash,
bool verify_piece(const metainfo& meta, std::size_t index, std::string_view data);

}  // namespace bt
