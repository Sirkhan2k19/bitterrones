#include <fcntl.h>
#include <unistd.h>

#include <cstdint>
#include <filesystem>
#include <string_view>
#include <vector>

#include "storage/storage.hpp"
#include "torrent/sha1.hpp"

using namespace bt;

// Opens/creates all torrent files for use
storage::storage(const metainfo& info, std::string download_dir) {
    piece_length_ = info.piece_length;
    piece_hashes_ = info.piece_hashes;

    std::filesystem::path dir = download_dir;
    uint64_t pos = 0;

    for (auto& f : info.files) {
        std::filesystem::path full_path = dir;
        if (!info.single_file) {
            full_path /= info.name;            // multi-file torrents: everything goes in a folder named after the torrent
        }
        for (const std::string& part : f.path) {
            full_path /= part;                 // add each folder and file name in turn
        }
        std::filesystem::create_directories(full_path.parent_path());

        int fd = ::open(full_path.c_str(), O_RDWR | O_CREAT, 0644);
        if (fd < 0) {
            throw std::runtime_error("Could not open: " + full_path.string());
        }

        if (ftruncate(fd, f.length) != 0) {
            throw std::runtime_error("ftrucate failed");
        }

        file new_file;
        new_file.fd = fd;
        new_file.len = f.length;
        new_file.start = pos;
        files_.push_back(new_file);
        pos += f.length;
    }
}

storage::~storage() {
    for (auto& f : files_) {
        ::close(f.fd);
    }
}

// Writes len number of bytes to off
bool storage::write(int64_t off, const uint8_t* data, size_t len) {
    for (auto& f : files_) {
        if (len == 0) {
            break;
        }

        int64_t end = f.start + f.len;
        if (off >= end) {
            continue;
        }

        size_t n = std::min<int64_t>(len, end - off);
        if (pwrite(f.fd, data, n, off - f.start) != (ssize_t)n) {
            return false;
        }
        off += n;
        data += n;
        len -= n;
    }
    return len == 0;
}

// Reads len number of bytes from off
bool storage::read(int64_t off, uint8_t* out, size_t len) {
    for (auto& f : files_) {
        if (len == 0) {
            break;
        }

        int64_t end = f.start + f.len;
        if (off >= end) {
            continue;
        }

        size_t n = std::min<int64_t>(len, end - off);
        if (pread(f.fd, out, n, off - f.start) != (ssize_t)n) {
            return false;
        }
        off += n;
        out += n;
        len -= n;
    }
    return len == 0;
}

// Check the SHA-1; if it matches, write the piece and return true.
rt::task<bool> storage::verify_and_write(std::uint32_t piece_index,
                                         std::vector<std::byte> data) {
    std::string_view as_text(reinterpret_cast<const char*>(data.data()), data.size());
    if (sha1(as_text) != piece_hashes_[piece_index]) {
        co_return false;
    }

    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(data.data());
    if (!write(int64_t(piece_length_) * piece_index, bytes, data.size())) {
        co_return false;
    }

    co_return true;
}

// Read one block of a piece we have, to upload it.
rt::task<std::vector<std::byte>> storage::read_block(block_request block) {
    std::vector<std::byte> out(block.length);
    int64_t off = int64_t(block.piece_index) * piece_length_ + block.offset;

    uint8_t* bytes = reinterpret_cast<uint8_t*>(out.data());
    if (!read(off, bytes, out.size())) {
        throw std::runtime_error("Could not read block");
    }

    co_return out;
}