#pragma once
#include <filesystem>
#include <string>

struct Config {
    std::filesystem::path torrent_path;
    std::filesystem::path output_dir = ".";
    uint16_t port = 6881;
    int max_peers = 30;
    bool seed = false;
    bool endgame = false;
};

struct ParseResult {
    Config cfg;
    std::string err;
    bool help_flag = false;
};

const std::string USAGE_STRING = "Usage: ./bt <file.torrent> [options]\n ";
const std::string HELP_STRING =
    "Required:\n"
    "  <file.torrent>:  Path to file\n"
    "Options:\n"
    "  -o:    Output Directory (default current directory)\n"
    "  -p:    Listening Port, 1-65535 (default 6881)\n"
    "  -m:    Max Peer Connections (default 30)\n"
    "  -s:    Seeding (default false)\n"
    "  -e:    Enable Endgame mode\n"
    "  -h:    Show help message\n";

void print_usage();
void print_help();
ParseResult parse_args(int argc, char* argv[]);