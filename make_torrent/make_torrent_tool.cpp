// make_torrent: creates a .torrent file for one file (bencoding the metainfo).
// Usage: make_torrent <file> <announce-url> <output.torrent> [piece-length-in-bytes]
// Example: make_torrent hello.txt http://127.0.0.1:8000/announce hello.torrent

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

#include "make_torrent/make_torrent.hpp"
#include "torrent/metainfo.hpp"
#include "torrent/sha1.hpp"

int main(int argc, char* argv[]) {
    if (argc < 4) {
        std::cerr << "usage: " << argv[0] << " <file> <announce-url> <output.torrent> [piece-length]\n";
        return 1;
    }
    const std::int64_t piece_length = argc > 4 ? std::strtoll(argv[4], nullptr, 10) : bt::kDefaultPieceLength;

    try {
        const std::string bytes = bt::make_torrent(argv[1], argv[2], piece_length);

        std::ofstream out(argv[3], std::ios::binary);
        if (!out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()))) {
            std::cerr << "error: cannot write " << argv[3] << '\n';
            return 1;
        }

        
        const bt::metainfo meta = bt::parse_torrent_bytes(bytes);
        std::cout << "wrote:        " << argv[3] << " (" << bytes.size() << " bytes)\n"
                  << "name:         " << meta.name << '\n'
                  << "announce:     " << meta.announce_url << '\n'
                  << "size:         " << meta.total_length << " bytes in " << meta.num_pieces()
                  << " piece(s) of " << meta.piece_length << '\n'
                  << "info hash:    " << bt::to_hex(meta.info_hash) << '\n';
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << '\n';
        return 1;
    }
    return 0;
}
