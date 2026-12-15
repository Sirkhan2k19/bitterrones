// Picks blocks to request and collects them into pieces.

// Owner: Cole
// Used by: Siraj (session)
#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <vector>

#include "common/types.hpp"
#include "torrent/metainfo.hpp"

namespace bt {

class piece_picker {
   public:
    piece_picker(const bt::metainfo& info);
    bool peer_has_needed_piece(const bt::bitfield& peers_pieces);
    std::optional<bt::block_request> next_request(
        const bt::bitfield& peers_pieces);
    void request_cancelled(bt::block_request block);
    bool block_received(bt::block_request block,
                        std::span<const std::byte> data);
    std::vector<std::byte> take_piece(std::uint32_t piece_index);
    void piece_verified(std::uint32_t piece_index);
    void piece_failed(std::uint32_t piece_index);
    const bt::bitfield& have() const;
    std::uint32_t pieces_done() const;
    std::uint32_t piece_count() const;
    bool complete() const;

    // Note: These functions do not do anything
    // as i did not implement rarest-first.
    // Piece_picker picks pieces from lowest
    // index to highest index sequentially instead.
    // I left these here just so session compiles
    // What peers have, for rarest-first.
    void peer_added(const bitfield& pieces);
    void peer_has_piece(std::uint32_t piece_index);
    void peer_removed(const bitfield& pieces);

   private:
    uint32_t piece_length_ = 0;
    uint64_t total_length_ = 0;
    uint32_t count_ = 0;
    bt::bitfield have_;
    uint32_t pieces_done_ = 0;

    struct partial {
        std::vector<std::byte> data;
        // per block: 0 missing, 1 requested, 2 received
        std::vector<std::uint8_t> blocks;
        std::uint32_t num_received = 0;
    };
    std::map<std::uint32_t, partial> partial_pieces_;

    uint32_t size_of_piece(uint32_t piece_idx);
    bt::block_request form_block_request(uint32_t piece_idx,
                                         uint32_t block_idx);
    bool piece_exists(std::uint32_t piece_index);
};

}  // namespace bt
