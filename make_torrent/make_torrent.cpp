#include "make_torrent/make_torrent.hpp"

#include <fstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

#include <bencode/bencode.hpp>

#include "bencoding/bencode_util.hpp"
#include "torrent/sha1.hpp"
#include "common/types.hpp"

namespace bt {

std::string make_torrent(const std::filesystem::path& file, const std::string& announce_url, std::int64_t piece_length) {
    if (announce_url.empty()) {
        throw std::invalid_argument("make_torrent: the announce URL is empty");
    }
    if (piece_length <= 0) {
        throw std::invalid_argument("make_torrent: piece_length must be greater than 0");
    }

    std::error_code ec;
    const std::uintmax_t size = std::filesystem::file_size(file, ec);
    if (ec) {
        throw Error(file.string() + ": cannot read file (" + ec.message() + ")");
    }
    if (size == 0) {
        throw Error(file.string() + ": the file is empty, so it has no pieces");
    }

    // Read the file one piece at a time and append each piece's 20-byte SHA-1 to "pieces".
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        throw Error(file.string() + ": cannot open file");
    }
    std::string pieces;
    std::string buffer(static_cast<std::size_t>(piece_length), '\0');
    std::uintmax_t total = 0;
    while (in.read(buffer.data(), static_cast<std::streamsize>(buffer.size())) || in.gcount() > 0) {
        const auto count = static_cast<std::size_t>(in.gcount());
        const sha1_hash digest = sha1(std::string_view(buffer.data(), count));
        pieces.append(reinterpret_cast<const char*>(digest.data()), digest.size());
        total += count;
    }
    if (total != size) {
        throw Error(file.string() + ": the file changed while it was being read");
    }

    //Build the metainfo dictionary with the keys, then bencode it.
    bencode::bvalue info(bencode::btype::dict, {
        {"length", static_cast<std::int64_t>(size)},
        {"name", file.filename().string()},
        {"piece length", piece_length},
        {"pieces", std::move(pieces)},
    });
    const bencode::bvalue metainfo(bencode::btype::dict, {
        {"announce", announce_url},
        {"info", std::move(info)},
    });
    return encode(metainfo);
}

} 