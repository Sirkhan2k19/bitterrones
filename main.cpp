#include "cli.hpp"
#include <iostream>

int main(int argc, char* argv[]) {
    ParseResult parsed_args = parse_args(argc, argv);

    if (parsed_args.help_flag) {
        return 0;
    }

    if (!parsed_args.err.empty()) {
        std::cerr << parsed_args.err;
        return 1;
    }

    const Config& cfg = parsed_args.cfg;

}