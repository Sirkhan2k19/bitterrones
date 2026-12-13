#include "cli/cli.hpp";

#include <getopt.h>

#include <iostream>

void print_usage() { std::cout << USAGE_STRING; }

void print_help() {
    print_usage();
    std::cout << HELP_STRING;
}

ParseResult parse_args(int argc, char* argv[]) {
    ParseResult res;
    int opt;

    static const option long_opts[] = {
        {"output", required_argument, nullptr, 'o'},
        {"port", required_argument, nullptr, 'p'},
        {"max-peers", required_argument, nullptr, 'm'},
        {"seed", no_argument, nullptr, 's'},
        {"endgame", no_argument, nullptr, 'e'},
        {"help", no_argument, nullptr, 'h'},
        {nullptr, 0, nullptr, 0}};

    while ((opt = getopt_long(argc, argv, "o:p:m:seh", long_opts, nullptr)) !=
           -1) {
        switch (opt) {
            case 'o':
                res.cfg.output_dir = optarg;
                break;
            case 'p': {
                int port = std::stoi(optarg);
                if (port < 1 || port > 65535) {
                    res.err = "Error: Invalid port number\n";
                    return res;
                }
                res.cfg.port = port;
                break;
            }
            case 'm': {
                int mp = std::stoi(optarg);
                if (mp <= 0) {
                    res.err = "Error: Max peers must be positive\n";
                    return res;
                }
                res.cfg.max_peers = mp;
                break;
            }
            case 's':
                res.cfg.seed = true;
                break;
            case 'e':
                res.cfg.endgame = true;
                break;
            case 'h':
                print_help();
                res.help_flag = true;
                return res;
            default:
                print_usage();
                return res;
        }
    }

    if (optind >= argc) {
        res.err = "Error: missing <file.torrent>\n";
        print_usage();
        return res;
    }

    res.cfg.torrent_path = argv[optind];

    return res;
}