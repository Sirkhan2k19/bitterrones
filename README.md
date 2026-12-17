# bittorrent

## How to Use

* After bulding with Cmake and running the Makefile you should see the bt excutable.
Usage
```
./bt <file.torrent> [options]
```
- Options:
  - -o:    Output Directory (default current directory)
  - -p:    Listening Port, 1-65535 (default 6881)
  - -m:    Max Peer Connections (default 30)
  - -s:    Seeding (default false)
  - -e:    Enable Endgame mode
  - -h:    Show help message
