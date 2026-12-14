// The decoded .torrent file.

// Owner: Jerome
// Used by: Siraj (session), Cole (piece picker, storage, CLI)
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "common/types.hpp"

namespace bt {

struct metainfo {
    std::string announce_url;
    std::vector<std::string> backup_trackers;  // from announce-list, may be empty
    sha1_hash info_hash{};
    std::uint32_t piece_length = 0;
    std::uint64_t total_length = 0;
    std::vector<sha1_hash> piece_hashes;

    // Added by Cole, needed for reading and writing in storage.cpp.
    // A single-file torrent has one entry.
    struct FileEntry {
        std::filesystem::path path;
        int64_t length = 0;  // file size in bytes
    };
    std::vector<FileEntry> files;
};

}  // namespace bt
