// The bt program: downloads one torrent, then seeds it if -s was given.

#include <csignal>
#include <cstdio>
#include <exception>
#include <iostream>
#include <memory>
#include <string>

#include "cli/cli.hpp"
#include "net/socket.hpp"
#include "runtime/event_loop.hpp"
#include "runtime/io.hpp"
#include "session/session.hpp"
#include "torrent/metainfo.hpp"

using namespace std::chrono_literals;

// The running session, so the Ctrl-C handler can stop it.
static bt::session* running_session = nullptr;

static void on_ctrl_c(int)
{
    // session::stop() only sets a flag, so it is safe to call here.
    if (running_session != nullptr) {
        running_session->stop();
    }
}

// Formats a rate such as 1536.0 as "1.5 KB/s".
static std::string format_rate(double bytes_per_second)
{
    const char* units[] = {"B/s", "KB/s", "MB/s", "GB/s"};
    int unit = 0;
    while (bytes_per_second >= 1024 && unit < 3) {
        bytes_per_second /= 1024;
        unit++;
    }
    char text[32];
    std::snprintf(text, sizeof(text), "%.1f %s", bytes_per_second, units[unit]);
    return text;
}

static void print_download_line(const bt::session_stats& stats)
{
    const int BAR_WIDTH = 30;
    double fraction = 0;
    if (stats.pieces_total > 0) {
        fraction = static_cast<double>(stats.pieces_done) / stats.pieces_total;
    }
    int filled = static_cast<int>(fraction * BAR_WIDTH);

    std::string bar(filled, '#');
    bar += std::string(BAR_WIDTH - filled, ' ');

    // \r goes back to the start of the line and \033[K clears it, so each
    // update replaces the previous one.
    std::printf("\r\033[K[%s] %5.1f%%  %u/%u pieces  down %s  %d peers",
                bar.c_str(), fraction * 100, stats.pieces_done, stats.pieces_total,
                format_rate(stats.download_rate).c_str(), stats.connected_peers);
    std::fflush(stdout);
}

static void print_seeding_line(const bt::session_stats& stats)
{
    std::printf("\r\033[KSeeding  up %s  %d peers  %lu bytes uploaded",
                format_rate(stats.upload_rate).c_str(), stats.connected_peers,
                stats.bytes_uploaded);
    std::fflush(stdout);
}

// Prints progress once a second. Without -s, stops the session once the
// download is complete; with -s, keeps seeding until Ctrl-C.
static rt::task<> show_progress(bt::session& session, bool keep_seeding)
{
    bool announced_seeding = false;
    while (true) {
        co_await rt::sleep_for(1s);
        bt::session_stats stats = session.stats();

        if (!stats.complete) {
            print_download_line(stats);
            continue;
        }

        if (!keep_seeding) {
            print_download_line(stats);
            std::printf("\nDownload complete.\n");
            session.stop();
            co_return;
        }

        if (!announced_seeding) {
            print_download_line(stats);
            std::printf("\nDownload complete. Seeding until Ctrl-C.\n");
            announced_seeding = true;
        }
        print_seeding_line(stats);
    }
}

int main(int argc, char* argv[])
{
    ParseResult parsed_args;
    try {
        parsed_args = parse_args(argc, argv);
    } catch (const std::exception&) {
        // std::stoi throws when -p or -m is not a number.
        std::cerr << "Error: -p and -m need a number\n";
        return 1;
    }

    if (parsed_args.help_flag) {
        return 0;
    }
    if (!parsed_args.err.empty()) {
        std::cerr << parsed_args.err;
        return 1;
    }
    const Config& cfg = parsed_args.cfg;
    if (cfg.torrent_path.empty()) {
        // parse_args printed the usage for an unknown option.
        return 1;
    }

    bt::metainfo info;
    try {
        info = bt::parse_torrent_file(cfg.torrent_path);
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << "\n";
        return 1;
    }

    bt::session_options options;
    options.download_dir = cfg.output_dir.string();
    options.listen_port = cfg.port;
    options.max_peers = cfg.max_peers;

    net::ignore_sigpipe();

    // The session must be created before the loop, so the loop (and the
    // tasks it still holds) is destroyed first. Creating it opens the
    // output files, which can fail.
    std::unique_ptr<bt::session> session;
    try {
        session = std::make_unique<bt::session>(info, options);
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << "\n";
        return 1;
    }
    rt::event_loop loop;

    running_session = session.get();
    std::signal(SIGINT, on_ctrl_c);
    std::signal(SIGTERM, on_ctrl_c);

    loop.spawn(session->run());
    loop.spawn(show_progress(*session, cfg.seed));
    loop.run();

    running_session = nullptr;
    std::printf("\n");

    // The loop also ends early if no tracker could be reached or no port was free.
    if (!session->stats().complete) {
        std::cerr << "Stopped before the download finished.\n";
        return 1;
    }
    return 0;
}
