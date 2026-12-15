// The decoded .torrent file.

// Owner: Jerome
// Used by: Siraj (session), Cole (piece picker, storage, CLI)
#pragma once
// parsed contents of a .torrent (metainfo) file.
//
// Keys read :
//   announce_url                         tracker URL
//   name                                 file name (single-file) or folder name (multi-file)
//   length                               bytes per piece
//   pieces                               20-byte SHA-1 per piece
//   length                               single-file: file size
//   files[].length, .path                multi-file: each file's size and path inside the folder

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "common/types.hpp"

namespace bt {

struct metainfo {
    std::string announce_url;
    std::string name;                        // suggested file or folder name
    std::vector<std::string> backup_trackers;  // from announce-list, may be empty
    sha1_hash info_hash{};
    std::uint32_t piece_length = 0;
    std::uint64_t total_length = 0;
    std::vector<sha1_hash> piece_hashes;  // "pieces" split into 20-byte hashes
    // Size in bytes of piece 'index'. Every piece is piece_length except possibly the last.
    // Throws std::out_of_range if index >= num_pieces().
    std::int64_t piece_size(std::size_t index) const;
    std::size_t num_pieces() const noexcept { return piece_hashes.size(); }
    bool single_file = true;                 // true when info has "length", false when it has "files"
     
    std::vector<FileEntry> files;
};
// Added by Cole, needed for reading and writing in storage.cpp.
    // A single-file torrent has one entry.
    // Added an offset for more files joined together (Jerome)
struct FileEntry {
    std::vector<std::string> path;   // "path" list; for a single-file torrent: { name }
    std::int64_t length = 0;         // "length/file size" in bytes
    std::int64_t offset = 0;         // where this file starts when all files are joined in order
};



// Reads and parses a .torrent file.
metainfo parse_torrent_file(const std::filesystem::path& path);

// Parses the raw bytes of a .torrent file.
metainfo parse_torrent_bytes(std::string_view raw);

}

