// inspect_torrent: prints what bt::parse_torrent_file reads from a .torrent file.
// Usage: inspect_torrent <file.torrent> [more.torrent ...]

#include <cstdint>
#include <iostream>
#include <string>

#include "torrent/metainfo.hpp"
#include "torrent/sha1.hpp"

namespace {

std::string join_path(const bt::FileEntry& file) {
    std::string out;
    for (const auto& part : file.path) {
        if (!out.empty()) {
            out += '/';
        }
        out += part;
    }
    return out;
}

void print(const bt::metainfo& meta) {
    std::cout << "name:          " << meta.name << '\n'
              << "announce:      " << meta.announce_url << '\n'
              << "info hash:     " << bt::to_hex(meta.info_hash) << '\n'
              << "mode:          " << (meta.single_file ? "single file" : "multi-file") << '\n'
              << "total size:    " << meta.total_length << " bytes\n"
              << "piece length:  " << meta.piece_length << " bytes\n"
              << "pieces:        " << meta.num_pieces()
              << " (last piece " << meta.piece_size(meta.num_pieces() - 1) << " bytes)\n"
              << "files:         " << meta.files.size() << '\n';
    for (std::size_t i = 0; i < meta.files.size(); ++i) {
        const auto& file = meta.files[i];
        std::cout << "  [" << i << "] " << (meta.single_file ? "" : meta.name + "/") << join_path(file) << "  " << file.length << " bytes, offset " << file.offset << '\n';
    }
}

}

int main(int argc, char* argv[]) {
    if (argc < 2) {
        std::cerr << "usage: " << argv[0] << " <file.torrent> [more.torrent ...]\n";
        return 1;
    }
    int status = 0;
    for (int i = 1; i < argc; ++i) {
        if (i > 1) {
            std::cout << '\n';
        }
        try {
            print(bt::parse_torrent_file(argv[i]));
        } catch (const bt::Error& e) {
            std::cerr << "error: " << e.what() << '\n';
            status = 1;
        }
    }
    return status;
}
