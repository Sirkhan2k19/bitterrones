// tracker_announce: parses a .torrent file and announces it to its HTTP tracker.
// Usage: tracker_announce <file.torrent> [port] [--keep]
// Sends event=started and prints the interval and peers. Then sends event=stopped, unless
// --keep is given (use --keep to stay in the swarm so a second run on another port sees you).

#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>

#include "torrent/metainfo.hpp"
#include "torrent/sha1.hpp"
#include "tracker/tracker.hpp"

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
        const bt::metainfo meta = bt::parse_torrent_file(argv[1]);

        bt::announce_request request;
        request.announce_url = meta.announce_url;
        request.info_hash = meta.info_hash;
        request.my_id = bt::make_peer_id2();
        request.port = static_cast<std::uint16_t>(port);
        request.left = meta.total_length;              // nothing downloaded yet
        request.event = bt::announce_event::started;

        std::cout << "torrent:    " << meta.name << '\n'
                  << "info hash:  " << bt::to_hex(meta.info_hash) << '\n'
                  << "peer id:    " << std::string(request.my_id.begin(), request.my_id.end()) << '\n'
                  << "GET         " << bt::build_announce_url(request) << "\n\n";

        const bt::announce_response2 response = bt::announce2(request);
        std::cout << "interval:   " << response.interval2 << " s\n"
                  << "peers:      " << response.peers2.size() << '\n';
        for (const auto& peer : response.peers2) {
            std::cout << "  " << peer.ip << ':' << peer.port << '\n';
        }

        if (!keep) {
            request.event = bt::announce_event::stopped;
            bt::announce2(request);
            std::cout << "\nsent event=stopped\n";
        }
    } catch (const bt::Error& e) {
        std::cerr << "error: " << e.what() << '\n';
        return 1;
    }
    return 0;
}
