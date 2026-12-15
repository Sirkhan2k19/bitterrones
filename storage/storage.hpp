// Verifies pieces and reads/writes them on disk.

// Owner: Cole
// Used by: Siraj (session)
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "common/types.hpp"
#include "runtime/task.hpp"
#include "torrent/metainfo.hpp"

namespace bt {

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
