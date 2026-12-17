# bittorrent

## Building

### Requirements

- CMake 3.25 or newer
- A C++20 compiler: GCC 12 or newer (Apple clang cannot build the bencode library's encoder)
- OpenSSL and libcurl development files
- Internet access the first time you configure: CMake downloads the bencode library
  and the libraries it needs (fmt, gsl-lite, expected-lite)

On Debian or Ubuntu (including the class Docker container; drop `sudo` if you are root):

```
sudo apt-get update
sudo apt-get install -y build-essential cmake libssl-dev libcurl4-openssl-dev ca-certificates
```

On macOS with Homebrew:

```
brew install cmake gcc openssl@3
```

### Linux

From the repository root:

```
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

The client is `build/bt`. Leave out `-DCMAKE_BUILD_TYPE=Release` for a Debug build,
which runs with AddressSanitizer and UBSan: slower, but it catches memory bugs.

### macOS

Use Homebrew's GCC (check the version with `ls /opt/homebrew/bin/g++-*`) and point CMake at
Homebrew's OpenSSL. GCC on Apple Silicon has no sanitizers, so build in Release mode:

```
cmake -S . -B build-gcc -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=g++-16 \
      -DOPENSSL_ROOT_DIR=$(brew --prefix openssl@3)
cmake --build build-gcc -j
```

The client is `build-gcc/bt`.

### What gets built

| Program | Purpose |
|---|---|
| `bt` | The BitTorrent client |
| `inspect_torrent` | Prints a .torrent file's name, tracker, piece size and files |
| `tracker_announce` | Sends one announce and prints the peers the tracker returns |
| `make_torrent` | Creates a .torrent file: `make_torrent <file> <announce-url> <output.torrent>` |
| `step3_event_loop`, `step4_io` | Runtime tests; run them with `ctest --test-dir build --output-on-failure` |

After a rebuild, only `cmake --build <folder> -j` is needed. If a configure fails, delete the
build folder before trying again.

## How to Use

Usage
```
./build/bt <file.torrent> [options]
```
- Options:
  - -o:    Output Directory (default current directory)
  - -p:    Listening Port, 1-65535 (default 6881)
  - -m:    Max Peer Connections (default 30)
  - -s:    Seeding (default false)
  - -e:    Enable Endgame mode (not implemented)
  - -h:    Show help message
