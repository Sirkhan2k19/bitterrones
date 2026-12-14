// The peer wire protocol and the choking algorithm.

// Owner: Fernando
// Used by: Siraj (session)
#pragma once
#include <bitset>
#include <vector>
#include "runtime/event_loop.hpp"
#include "runtime/io.hpp"
#include "runtime/log.hpp"
#include "common/types.hpp"
#include "net/socket.hpp"
#include "runtime/task.hpp"
#include <chrono>

struct msg
{
    unsigned int len;
    unsigned char id;
    void *payload;
};
struct hanshake
{
    unsigned char pstrlen;
    char pstr[19];
    unsigned int res;
    char info_hash[20];
    char peer_id[20];
};
struct bitFied
{
    unsigned char b0 : 1;
    unsigned char b1 : 1;
    unsigned char b2 : 1;
    unsigned char b3 : 1;
    unsigned char b4 : 1;
    unsigned char b5 : 1;
    unsigned char b6 : 1;
    unsigned char b7 : 1;
};

class peer
{
public:
    char peer_id[20];
    bool am_choking;
    bool am_interested;
    bool peer_choking;
    bool peer_interested;
    net::client::socket socket;
    net::client::endpoint address;
    std::vector<bool> bF;
    int uploadrate;
    // Timestamp fot last time unchoked
    std::chrono::system_clock::time_point last_unchoked;
    peer(const char *id, net::client::socket socket,
         net::client::endpoint address);
    void sendChoke();
    void sendUnChocke();
    void sendInterested();
    void sendNotInterested();
    void sendHave(unsigned int pIndex);
    void sendBitField();
    void sendKeepAlive();
};

namespace bt {

// A decoded peer wire message. Only the fields for its type are set.
// same as previous msgType, I just added keepalive and unknown 
enum class message_type {
    keep_alive,
    choke,
    unchoke,
    interested,
    not_interested,
    have,
    bitfield,
    request,
    piece,
    cancel,
    unknown
};

struct peer_message {
    message_type type = message_type::keep_alive;
    block_request block;  // have (piece_index only), request, piece, cancel
    bitfield pieces;      // bitfield
    std::vector<std::byte> data;  // piece
};

// Sends our handshake and reads theirs on a connected socket.
// Throws if theirs is malformed or has a different info hash. Returns their id.
rt::task<peer_id> exchange_handshake(const net::client::socket& s,
                                     sha1_hash info_hash, peer_id my_id,
                                     std::chrono::milliseconds timeout);

// Reads one message. Trims a bitfield to piece_count entries.
// Throws rt::timeout_error if nothing arrives for idle_timeout.
rt::task<peer_message> read_message(const net::client::socket& s,
                                    std::uint32_t piece_count,
                                    std::chrono::milliseconds idle_timeout);

// Encodes and sends one message.
rt::task<> send_message(const net::client::socket& s, peer_message message);

// What the choking algorithm sees about one peer. The byte counts cover the
// time since the previous call (about 10 s).
struct choke_candidate {
    int id = 0;
    bool interested = false;            // they want pieces from us
    bool unchoked = false;              // we currently let them download
    std::uint64_t downloaded_from = 0;  // bytes they sent us
    std::uint64_t uploaded_to = 0;      // bytes we sent them
};

// The choking algorithm. Returns the ids of the peers to unchoke.
// session.cpp has a simple placeholder version; replace it with yours.
std::vector<int> choose_unchoked_peers(const std::vector<choke_candidate>& peers,
                                       bool seeding);

}  // namespace bt
