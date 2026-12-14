// One torrent: downloads it, then keeps seeding until stop().

// Owner: Siraj
// Used by: Cole

// Example main():
//
//     bt::metainfo info = bt::load_torrent_file(argv[1]);   // Jerome
//     bt::session_options options;
//     options.download_dir = ".";
//
//     bt::session s(info, options);   // create before the loop
//     rt::event_loop loop;
//     loop.spawn(s.run());
//     loop.spawn(print_progress_every_second(s));   // CLI task, reads s.stats()
//     loop.run();   // returns after stop(), e.g. from a Ctrl-C handler
#pragma once

#include <chrono>
#include <cstdint>
#include <memory>
#include <string>

#include "runtime/task.hpp"

namespace bt {

struct metainfo;  // Jerome, see torrent/metainfo.hpp

struct session_options {
    std::string download_dir = ".";
    unsigned short listen_port = 6881;  // if busy, the next ports up to 6889 are tried
    int max_peers = 30;                // incoming and outgoing together
    int pipeline_depth = 5;            // block requests in flight per peer
    std::chrono::milliseconds connect_timeout{10000};  // connect + handshake
    std::chrono::milliseconds idle_timeout{120000};    // drop a peer silent this long
};

// A snapshot of progress for the CLI.
struct session_stats {
    unsigned int pieces_done = 0;
    unsigned int pieces_total = 0;
    unsigned long bytes_downloaded = 0;
    unsigned long bytes_uploaded = 0;
    double download_rate = 0;  // bytes per second, over the last second
    double upload_rate = 0;
    int connected_peers = 0;
    bool complete = false;
};

class session {
public:
    session(const metainfo& info, session_options options);
    ~session();

    session(const session&) = delete;
    session& operator=(const session&) = delete;

    // Downloads, then seeds. Ends the event loop when stop() is called, or
    // if no tracker can be reached or no listening port is free.
    rt::task<> run();

    // Safe to call from a signal handler: only sets a flag.
    void stop();

    session_stats stats() const;

private:
    struct impl;
    std::unique_ptr<impl> impl_;
};

} // namespace bt
