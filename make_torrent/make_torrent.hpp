#pragma once
// Creating a .torrent file: the bencoding side of the metainfo format
// It writes exactly the keys, for a single file:
#include <filesystem>
#include <string>

namespace bt {

// Default piece size: 256 KiB.
inline constexpr std::int64_t kDefaultPieceLength = 256 * 1024;

// Reads `file` piece by piece, hashes each piece with SHA-1, and returns the bencoded .torrent.
std::string make_torrent(const std::filesystem::path& file, const std::string& announce_url, std::int64_t piece_length = kDefaultPieceLength);

}  
