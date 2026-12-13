// What the session needs from Jerome, Fernando and Cole.
// Search for your name to find your part. When your real header exists,
// replace your part with an #include of it, keeping these names (or tell
// Siraj what changed so session.cpp can be updated).
#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "net/socket.hpp"
#include "runtime/task.hpp"

namespace bt {

// Shared by Jerome, Fernando and Cole.
using sha1_hash = std::array<std::uint8_t, 20>;
using peer_id = std::array<std::uint8_t, 20>;
using bitfield = std::vector<bool>;  // one entry per piece, true = has it

// Shared by Fernando and Cole: one block of a piece.
struct block_request {
    std::uint32_t piece_index = 0;
    std::uint32_t offset = 0;
    std::uint32_t length = 0;
};

// Jerome: the decoded .torrent file. These are the fields the session uses;
// add whatever else you and Cole need (e.g. the file list).
struct metainfo {
    std::string announce_url;
    std::vector<std::string>
        backup_trackers;  // from announce-list, may be empty
    sha1_hash info_hash{};
    std::uint32_t piece_length = 0;
    std::uint64_t total_length = 0;
    std::vector<sha1_hash> piece_hashes;

    // Added by Cole
    // Needed for reading and writing in storage.cpp
    struct FileEntry {
        // Path to file
        std::filesystem::path path;
        // File size in bytes
        int64_t length = 0;
    };
    // List of files to read/write
    std::vector<FileEntry> files;
};

// Jerome: tracker announce.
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

// Jerome: send one HTTP announce to `url` and return the tracker's reply.
// Throw on any failure (network error, "failure reason", bad reply).
rt::task<announce_response> announce(std::string url, announce_request request);

// Placeholder, Jerome can replace with his SHA-1 hash function
sha1_hash sha1_of(std::vector<std::byte> data);

// Fernando: a decoded peer wire message. Only the fields for its type are set.
enum class message_type {
    keep_alive,
    choke,
    unchoke,
    interested,
    not_interested,
    have,
    bitfield,
    request,
    piece,
    cancel,
    unknown
};

struct peer_message {
    message_type type = message_type::keep_alive;
    block_request block;  // have (piece_index only), request, piece, cancel
    bitfield pieces;      // bitfield
    std::vector<std::byte> data;  // piece
};

// Fernando: send our handshake and read theirs on a connected socket.
// Throw if theirs is malformed or has a different info hash. Returns their id.
rt::task<peer_id> exchange_handshake(const net::client::socket& s,
                                     sha1_hash info_hash, peer_id my_id,
                                     std::chrono::milliseconds timeout);

// Fernando: read one message. Trim a bitfield to piece_count entries.
// Throw rt::timeout_error if nothing arrives for idle_timeout.
rt::task<peer_message> read_message(const net::client::socket& s,
                                    std::uint32_t piece_count,
                                    std::chrono::milliseconds idle_timeout);

// Fernando: encode and send one message.
rt::task<> send_message(const net::client::socket& s, peer_message message);

// Fernando: what the choking algorithm sees about one peer. The byte counts
// cover the time since the previous call (about 10 s).
struct choke_candidate {
    int id = 0;
    bool interested = false;            // they want pieces from us
    bool unchoked = false;              // we currently let them download
    std::uint64_t downloaded_from = 0;  // bytes they sent us
    std::uint64_t uploaded_to = 0;      // bytes we sent them
};

// Fernando: the choking algorithm. Returns the ids of the peers to unchoke.
// session.cpp has a simple placeholder version; replace it with yours.
std::vector<int> choose_unchoked_peers(
    const std::vector<choke_candidate>& peers, bool seeding);

// Cole: picks blocks to request and collects them into pieces.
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

// Cole: verifies pieces and reads/writes them on disk.
class storage {
   public:
    storage(const metainfo& info, std::string download_dir);
    ~storage();
    bool write(int64_t off, const uint8_t* data, size_t len);
    bool read(int64_t off, uint8_t* out, size_t len);

    // Check the SHA-1; if it matches, write the piece and return true.
    rt::task<bool> verify_and_write(std::uint32_t piece_index,
                                    std::vector<std::byte> data);

    // Read one block of a piece we have, to upload it.
    rt::task<std::vector<std::byte>> read_block(block_request block);

   private:
    struct file {
        int fd;
        int64_t start;
        int64_t len;
    };
    std::vector<file> files_;
    std::uint32_t piece_length_ = 0;
    std::vector<sha1_hash> piece_hashes_;
};

}  // namespace bt
