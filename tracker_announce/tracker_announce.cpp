// tracker_announce: parses a .torrent file and announces it to its HTTP tracker.
// Usage: tracker_announce <file.torrent> [port] [--keep]
// Sends event=started and prints the interval and peers. Then sends event=stopped, unless
// --keep is given (use --keep to stay in the swarm so a second run on another port sees you).

#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>

#include "bt/metainfo.hpp"
#include "bt/sha1.hpp"
#include "bt/tracker.hpp"

int main(int argc, char* argv[]) {
    if (argc < 2) {
        std::cerr << "usage: " << argv[0] << " <file.torrent> [port] [--keep]\n";
        return 1;
    }
    bool keep = false;
    unsigned long port = 6881;
    for (int i = 2; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--keep") {
            keep = true;
        } else {
            port = std::strtoul(argv[i], nullptr, 10);
        }
    }
    if (port == 0 || port > 65535) {
        std::cerr << "error: port must be between 1 and 65535\n";
        return 1;
    }

    try {
        const bt::TorrentMeta meta = bt::parse_torrent_file(argv[1]);

        bt::AnnounceRequest request;
        request.announce_url = meta.announce;
        request.info_hash = meta.info_hash;
        request.peer_id = bt::make_peer_id();
        request.port = static_cast<std::uint16_t>(port);
        request.left = meta.total_length;              // nothing downloaded yet
        request.event = bt::AnnounceEvent::started;

        std::cout << "torrent:    " << meta.name << '\n'
                  << "info hash:  " << bt::to_hex(meta.info_hash) << '\n'
                  << "peer id:    " << std::string(request.peer_id.begin(), request.peer_id.end()) << '\n'
                  << "GET         " << bt::build_announce_url(request) << "\n\n";

        const bt::AnnounceResponse response = bt::announce(request);
        std::cout << "interval:   " << response.interval << " s\n"
                  << "peers:      " << response.peers.size() << '\n';
        for (const auto& peer : response.peers) {
            std::cout << "  " << peer.ip << ':' << peer.port << '\n';
        }

        if (!keep) {
            request.event = bt::AnnounceEvent::stopped;
            bt::announce(request);
            std::cout << "\nsent event=stopped\n";
        }
    } catch (const bt::Error& e) {
        std::cerr << "error: " << e.what() << '\n';
        return 1;
    }
    return 0;
}
