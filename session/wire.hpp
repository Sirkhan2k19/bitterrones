#pragma once
#include <bitset>
#include <vector>
#include "runtime/event_loop.hpp"
#include "runtime/io.hpp"
#include "runtime/log.hpp"
#include "session/needs.hpp"
struct msg
{
    uint32_t len;
    uint8_t id;
    void *payload;
};
struct hanshake
{
    uint8_t pstrlen;
    char pstr[19];
    uint32_t res;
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
enum msgType
{
    choke,
    unchoke,
    interested,
    notiInterested,
    have,
    bitfield,
    request,
    piece,
    cancel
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
    // need to add timeStamp for last time unchoked
    peer(char *id, net::client::socket socket,
         net::client::endpoint address);
    void sendChoke();
    void sendUnChocke();
    void sendIntrested();
    void sendNotIntrested();
    void sendHave(unsigned int pIndex);
    void sendBitField();
    void sendKeepAlive();
    void sendBitField();
};
void readIncomingMsd(peer *p);