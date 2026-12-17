#include <cmath>

#include "piece_picker/piece_picker.hpp"

using namespace bt;

static const std::uint32_t BLOCK_SIZE = 16384;
enum { MISSING, REQUESTED, RECEIVED };

void piece_picker::peer_added(const bitfield&) {}
void piece_picker::peer_has_piece(std::uint32_t) {}
void piece_picker::peer_removed(const bitfield&) {}

piece_picker::piece_picker(const bt::metainfo& info) {
    piece_length_ = info.piece_length;
    total_length_ = info.total_length;
    count_ = static_cast<std::uint32_t>(info.piece_hashes.size());
    have_.assign(count_, false);
}

// Return size of a piece
uint32_t piece_picker::size_of_piece(uint32_t piece_idx) {
    if (piece_idx + 1 < count_) {
        return piece_length_;
    }

    return total_length_ - ((count_ - 1) * piece_length_);
}

// Check if peer has a piece I need
bool piece_picker::peer_has_needed_piece(const bt::bitfield& peers_pieces) {
    for (std::size_t i = 0; i < peers_pieces.size(); i++) {
        // Peer has piece I need
        if (peers_pieces[i] && !have_[i]) {
            return true;
        }
    }
    return false;
}

// Create block_request
bt::block_request piece_picker::form_block_request(uint32_t piece_idx,
                                                   uint32_t block_idx) {
    partial_pieces_[piece_idx].blocks[block_idx] = REQUESTED;
    uint32_t off = block_idx * BLOCK_SIZE;
    uint32_t len = std::min(BLOCK_SIZE, size_of_piece(piece_idx) - off);
    return bt::block_request{piece_idx, off, len};
}

// Pick next block to request
// SEQUENTIAL - DOES NOT USE RAREST FIRST
std::optional<bt::block_request> piece_picker::next_request(
    const bt::bitfield& peers_pieces) {
    // Check if piece already in progress
    for (auto& [piece_idx, partial] : partial_pieces_) {
        if (peers_pieces[piece_idx]) {
            for (std::size_t block_idx = 0; block_idx < partial.blocks.size();
                 block_idx++) {
                if (partial.blocks[block_idx] == MISSING) {
                    return form_block_request(piece_idx, block_idx);
                }
            }
        }
    }

    // No pieces in progress. Choose next piece
    // NOT RAREST FIRST - PICKS LOWEST PIECE PEER HAS THAT WE DONT
    for (std::size_t i = 0; i < peers_pieces.size(); i++) {
        // Peer has piece, i dont have piece, and its not already in progress
        if (peers_pieces[i] && !have_[i] && !partial_pieces_.contains(i)) {
            partial piece;
            piece.data.assign(size_of_piece(i), std::byte{0});
            piece.blocks.assign(
                (size_of_piece(i) + BLOCK_SIZE - 1) / BLOCK_SIZE, MISSING);
            partial_pieces_[i] = piece;
            return form_block_request(i, 0);
        }
    }

    return std::nullopt;
}

bool piece_picker::piece_exists(std::uint32_t piece_index) {
    if (!partial_pieces_.contains(piece_index)) {
        return false;
    }
    return true;
}

// Changes block state back to MISSING
void piece_picker::request_cancelled(bt::block_request block) {
    if (!piece_exists(block.piece_index)) {
        return;
    }
    partial& piece = partial_pieces_[block.piece_index];

    uint32_t block_idx = block.offset / BLOCK_SIZE;
    if (piece.blocks[block_idx] == REQUESTED) {
        piece.blocks[block_idx] = MISSING;
    }
}

// Stores a block. Returns true when it completed its piece.
bool piece_picker::block_received(bt::block_request block,
                                  std::span<const std::byte> data) {
    if (!piece_exists(block.piece_index)) {
        return false;
    }
    partial& piece = partial_pieces_[block.piece_index];

    uint32_t block_idx = block.offset / BLOCK_SIZE;
    std::copy(data.begin(), data.end(), piece.data.begin() + block.offset);
    piece.blocks[block_idx] = RECEIVED;
    piece.num_received++;
    return piece.num_received == piece.blocks.size();
}

// Return bytes of piece if its complete
std::vector<std::byte> piece_picker::take_piece(std::uint32_t piece_index) {
    if (!piece_exists(piece_index)) {
        return {};
    }
    partial& piece = partial_pieces_[piece_index];
    if (piece.num_received != piece.blocks.size()) {
        return {};
    }

    return piece.data;
}

//
void piece_picker::piece_verified(std::uint32_t piece_index) {
    have_[piece_index] = true;
    pieces_done_++;
    partial_pieces_.erase(piece_index);
}

// bad hash: download again
void piece_picker::piece_failed(std::uint32_t piece_index) {
    if (!piece_exists(piece_index)) {
        return;
    }
    partial& piece = partial_pieces_[piece_index];
    piece.data.assign(size_of_piece(piece_index), std::byte{0});
    piece.blocks.assign(
        (size_of_piece(piece_index) + BLOCK_SIZE - 1) / BLOCK_SIZE, MISSING);
    piece.num_received = 0;
}

const bt::bitfield& piece_picker::have() const { return have_; }
std::uint32_t piece_picker::pieces_done() const { return pieces_done_; }
std::uint32_t piece_picker::piece_count() const { return count_; }
bool piece_picker::complete() const { return pieces_done_ == count_; }
