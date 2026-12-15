#include "bt/metainfo.hpp"

#include <cstring>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

#include "bt/bencode_util.hpp"
#include "bt/sha1.hpp"

namespace bt {

namespace {

// Refuse to load anything bigger than this as a .torrent file. 
constexpr std::uintmax_t kMaxTorrentFileSize = 64u * 1024 * 1024;

void check_path_component(std::string_view part, std::string_view what) {
    if (part.empty()) {
        throw ParseError(std::string(what) + " is empty");
    }
    if (part == "." || part == "..") {
        throw ParseError(std::string(what) + " must not be '.' or '..'");
    }
    if (part.find_first_of(std::string_view("/\\\0", 3)) != std::string_view::npos) {
        throw ParseError(std::string(what) + " must not contain '/', '\\' or a zero byte");
    }
}

// Reads one file entry of a multi-file torrent
FileEntry parse_file_entry(const bencode::bview& value, std::int64_t offset) {
    const auto entry = as_dict(value, "files entry");

    FileEntry file;
    file.offset = offset;
    file.length = require_int(entry, "length");
    if (file.length < 0) {
        throw ParseError("file 'length' must not be negative");
    }
    for (const bencode::bview part_value : require_list(entry, "path")) {
        const std::string_view part = as_string(part_value, "path element");
        check_path_component(part, "path element");
        file.path.emplace_back(part);                       //buffer copy
    }
    if (file.path.empty()) {
        throw ParseError("file 'path' is empty");
    }
    return file;
}


metainfo parse_owned(std::string bytes) {
    //Decode. Rejects malformed or non-canonical bencode.
    const DecodedDoc doc(std::move(bytes));
    const auto root = as_dict(doc.root(), "metainfo");

    metainfo meta;

    //Top level: the tracker URL and the info dictionary. Other keys are ignored.
    meta.announce_url = std::string(require_string(root, "announce"));
    if (meta.announce_url.empty()) {
        throw ParseError("'announce' is empty");
    }
    const bencode::bview info_value = require_value(root, "info");
    const auto info = as_dict(info_value, "info");

    //info_hash: SHA-1 of the info dictionary exactly as it appears in the file.
    meta.info_hash = sha1(doc.raw(info_value));

    //Fields every torrent has.
    meta.name = std::string(require_string(info, "name"));
    check_path_component(meta.name, "'name'");

    meta.piece_length = require_int(info, "piece length");
    if (meta.piece_length <= 0) {
        throw ParseError("'piece length' must be greater than 0");
    }

    const std::string_view pieces = require_string(info, "pieces");
    if (pieces.empty() || pieces.size() % kHashSize != 0) {
        throw ParseError("'pieces' length must be a non-zero multiple of 20 (got " + std::to_string(pieces.size()) + ")");
    }
    meta.piece_hashes.resize(pieces.size() / kHashSize);
    for (std::size_t i = 0; i < meta.piece_hashes.size(); ++i) {
        std::memcpy(meta.piece_hashes[i].data(), pieces.data() + i * kHashSize, kHashSize);
    }

    //Single-file ("length") or multi-file ("files"): exactly one of them.
    const bool has_length = info.contains("length");
    const bool has_files = info.contains("files");
    if (has_length == has_files) {
        throw ParseError("'info' must have exactly one of 'length' or 'files'");
    }

    if (has_length) {
        meta.single_file = true;
        const std::int64_t length = require_int(info, "length");
        if (length < 0) {
            throw ParseError("'length' must not be negative");
        }
        meta.files.push_back(FileEntry{{meta.name}, length, 0});
        meta.total_length = length;
    } else {
        meta.single_file = false;
        std::int64_t offset = 0;                            // files are joined in order
        for (const bencode::bview entry : require_list(info, "files")) {
            FileEntry file = parse_file_entry(entry, offset);
            if (file.length > std::numeric_limits<std::int64_t>::max() - offset) {
                throw ParseError("total length of 'files' is too large");
            }
            offset += file.length;
            meta.files.push_back(std::move(file));
        }
        if (meta.files.empty()) {
            throw ParseError("'files' is empty");
        }
        meta.total_length = offset;
    }

    //The number of hashes must match the data:
    const std::int64_t expected =
        meta.total_length == 0 ? 0 : (meta.total_length - 1) / meta.piece_length + 1;
    if (static_cast<std::int64_t>(meta.num_pieces()) != expected) {
        throw ParseError("'pieces' has " + std::to_string(meta.num_pieces()) + " hashes but " + std::to_string(meta.total_length) + " bytes in pieces of " + std::to_string(meta.piece_length) + " need " + std::to_string(expected));
    }

    return meta;
}

}

// Public API

std::int64_t metainfo::piece_size(std::size_t index) const {
    if (index >= num_pieces()) {
        throw std::out_of_range("metainfo::piece_size: piece index out of range");
    }
    if (index + 1 < num_pieces()) {
        return piece_length;                                
    }
    return total_length - piece_length * static_cast<std::int64_t>(num_pieces() - 1);
}

metainfo parse_torrent_bytes(std::string_view raw) {
    return parse_owned(std::string(raw));
}

metainfo parse_torrent_file(const std::filesystem::path& path) {
    std::error_code ec;
    const std::uintmax_t size = std::filesystem::file_size(path, ec);
    if (ec) {
        throw Error(path.string() + ": cannot read file (" + ec.message() + ")");
    }
    if (size > kMaxTorrentFileSize) {
        throw Error(path.string() + ": too large to be a .torrent file");
    }

    std::ifstream file(path, std::ios::binary);             
    std::string bytes(static_cast<std::size_t>(size), '\0');
    if (!file || !file.read(bytes.data(), static_cast<std::streamsize>(bytes.size()))) {
        throw Error(path.string() + ": cannot read file");
    }

    try {
        return parse_owned(std::move(bytes));
    } catch (const ParseError& e) {
        throw ParseError(path.string() + ": " + e.what());  
    }
}

} 
