
#include <string.h>
#include <iostream>
#include <vector>
#include <arpa/inet.h>
#include <bitset>
#include <iostream>
#include <random>
#include <span>
#include "wire.hpp"
#include "runtime/event_loop.hpp"
#include "runtime/io.hpp"
#include "runtime/log.hpp"

#define MAX_MSG_LEN 16384

using namespace std::chrono_literals;
std::vector<bool> myBitField;

peer::peer(const char *id, net::client::socket socket,
           net::client::endpoint address)
    : socket(std::move(socket)), address(address)
{
    // A peer id is 20 raw bytes with no terminating zero.
    memcpy(peer_id, id, 20);
    am_choking = true;
    am_interested = false;
    peer_choking = true;
    peer_interested = false;
}
void peer::sendChoke()
{
    am_choking = true;
    int len;
    msg choke;
    choke.len = htonl(1);
    choke.id = 0;

    // co_await write_all(buffer);
}
void peer::sendUnChocke()
{
    am_choking = false;
    int len;
    msg unchoke;
    unchoke.len = htonl(1);
    unchoke.id = 1;
    // sendMsg(sd, &unchoke);
}
void peer::sendInterested()
{
    am_interested = true;
    int len;
    msg interested;
    interested.len = htonl(1);
    interested.id = 2;
    // sendMsg(sd, &intrested);
}
void peer::sendNotInterested()
{
    am_interested = false;

    int len;
    msg notInterested;
    notInterested.len = htonl(1);
    notInterested.id = 3;
    // sendMsg(sd, &notIntrested);
}
void peer::sendHave(unsigned int pIndex)
{
    msg have;
    have.len = htonl(5);
    have.id = 4;
    have.payload = &pIndex;
    // sendMsg(sd, &have);
}
void peer::sendKeepAlive()
{
    msg have;
    have.len = 0;
    // send
}
void peer::sendBitField()
{
    msg have;
    have.len = bF.size() / 8 + 4;
    std::vector<bitFied> pBF((bF.size() + 7) / 8);

    int byte = 0;
    for (int i = 0; i < bF.size(); i++)
    {
        int bit = i % 8;
        if (bit == 0)
        {
            pBF[byte].b0 = myBitField[i];
        }
        else if (bit == 1)
        {
            pBF[byte].b1 = myBitField[i];
        }
        else if (bit == 2)
        {
            pBF[byte].b2 = myBitField[i];
        }
        else if (bit == 3)
        {
            pBF[byte].b3 = myBitField[i];
        }
        else if (bit == 4)
        {
            pBF[byte].b4 = myBitField[i];
        }
        else if (bit == 5)
        {
            pBF[byte].b5 = myBitField[i];
        }
        else if (bit == 6)
        {
            pBF[byte].b6 = myBitField[i];
        }
        else if (bit == 7)
        {
            pBF[byte].b7 = myBitField[i];
            byte++;
        }
    }
    // have.payload = (void *)pBF;

    // send
}
namespace bt {

// Reads a 4-byte big-endian number starting at bytes[at].
static std::uint32_t read_u32(std::span<const std::byte> bytes, std::size_t at)
{
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < 4; i++) {
        value = (value << 8) | static_cast<std::uint8_t>(bytes[at + i]);
    }
    return value;
}

// Turns a message body (id byte plus payload) into a peer_message.
// Throws if the payload has the wrong size for its type.
peer_message decode_message(std::span<const std::byte> body, unsigned int piece_count)
{
    peer_message m;
    unsigned int id = static_cast<unsigned char>(body[0]);
    std::span<const std::byte> payload = body.subspan(1);

    switch (id) {
    case 0:
    case 1:
    case 2:
    case 3:
        if (payload.size() != 0) {
            throw std::runtime_error("choke/unchoke/interested message has a payload");
        }
        if (id == 0) m.type = message_type::choke;
        if (id == 1) m.type = message_type::unchoke;
        if (id == 2) m.type = message_type::interested;
        if (id == 3) m.type = message_type::not_interested;
        break;

    case 4:
        if (payload.size() != 4) {
            throw std::runtime_error("have message has the wrong length");
        }
        m.type = message_type::have;
        m.block.piece_index = read_u32(payload, 0);
        break;

    case 5: {
        std::size_t needed_bytes = (piece_count + 7) / 8;
        if (payload.size() != needed_bytes) {
            throw std::runtime_error("bitfield has the wrong length");
        }
        m.type = message_type::bitfield;
        m.pieces.resize(piece_count);
        // Piece 0 is the highest bit of the first byte.
        for (std::uint32_t i = 0; i < piece_count; i++) {
            std::uint8_t byte = static_cast<std::uint8_t>(payload[i / 8]);
            int shift = 7 - static_cast<int>(i % 8);
            m.pieces[i] = ((byte >> shift) & 1) == 1;
        }
        break;
    }

    case 6:
    case 8:
        if (payload.size() != 12) {
            throw std::runtime_error("request/cancel message has the wrong length");
        }
        m.type = (id == 6) ? message_type::request : message_type::cancel;
        m.block.piece_index = read_u32(payload, 0);
        m.block.offset = read_u32(payload, 4);
        m.block.length = read_u32(payload, 8);
        break;

    case 7:
        if (payload.size() < 8) {
            throw std::runtime_error("piece message is too short");
        }
        m.type = message_type::piece;
        m.block.piece_index = read_u32(payload, 0);
        m.block.offset = read_u32(payload, 4);
        m.data.assign(payload.begin() + 8, payload.end());
        m.block.length = static_cast<std::uint32_t>(m.data.size());
        break;

    default:
        // Extensions we don't support, such as port (9). Already read, so just skip it.
        m.type = message_type::unknown;
        break;
    }
    return m;
}

rt::task<peer_message> read_message(const net::client::socket& s,
                                    std::uint32_t piece_count,
                                    std::chrono::milliseconds idle_timeout)
{
    std::vector<std::byte> length_bytes(4);
    co_await rt::read_exact(s, length_bytes, idle_timeout);
    std::uint32_t length = read_u32(length_bytes, 0);

    if (length == 0) {
        peer_message keep_alive;
        keep_alive.type = message_type::keep_alive;
        co_return keep_alive;
    }

    // The largest legal messages are a bitfield and a piece with a 128 KiB block.
    std::uint32_t largest_bitfield = 1 + (piece_count + 7) / 8;
    std::uint32_t largest_piece = 1 + 8 + 128 * 1024;
    std::uint32_t limit = largest_piece;
    if (largest_bitfield > limit) {
        limit = largest_bitfield;
    }
    if (length > limit) {
        throw std::runtime_error("peer sent a message that is too long");
    }

    std::vector<std::byte> body(length);
    co_await rt::read_exact(s, body, idle_timeout);
    co_return decode_message(body, piece_count);
}

}  // namespace bt


// will be sorted
std::vector<peer> pl;
peer *downloader[4];
peer *optClient;

int downloaderToChoke(peer *p)
{

    // have to test this more

    // error checking
    int worseDownloader = (downloader[0] != optClient) ? 0 : 1;
    for (int i = 1; i < 4; i++)
    {
        if (!downloader[i]->peer_interested)
        {
            downloader[i] = p;

            // do i need to this
            downloader[i]->sendChoke();
            return 1;
        }
        else if (downloader[worseDownloader]->uploadrate > downloader[i]->uploadrate && downloader[i] != optClient)
        {
            worseDownloader = i;
        }
    }
    if (downloader[worseDownloader]->uploadrate < p->uploadrate || p == optClient)
    {
        downloader[worseDownloader]->sendChoke();
        downloader[worseDownloader] = p;
        return 1;
    }
    return 0;
}
void chokeAlgo()
{
    for (int i = 0; i < 4; i++)
    {
        if (pl[i].am_choking)
        {
            pl[i].sendUnChocke();
            if (pl[i].peer_interested)
            {
                downloaderToChoke(&pl[i]);
            }
        }
    }
}
bool genrator(peer *p)
{
    if (p == optClient)
    {
        return false;
    }
    if (!p->am_choking)
    {
        return false;
    }
    for (int i = 0; i < 4; i++)
    {
        if (p == downloader[i])
        {
            return false;
        }
    }
    std::default_random_engine generator;
    double probablitty = (p->uploadrate == 0) ? 0.75 : 0.25;
    std::bernoulli_distribution distribution(probablitty);
    return distribution(generator);
}
// this runs every 10 seconds
void selectOptClient()
{
    bool changed = true;
    while (changed)
    {
        for (int i = 0; i < pl.size(); i++)
        {
            if (genrator(&pl[i]))
            {
                optClient = &pl[i];
                changed = false;
                break;
            }
        }
    }
}
// this runs every 30 seconds
void optmsticChock()
{
    for (int i = 0; i < 3; i++)
    {
        if (pl[i].am_choking)
        {
            pl[i].sendUnChocke();
            if (pl[i].peer_interested)
            {
                downloaderToChoke(&pl[i]);
            }
        }
    }

    // optClient = l;
    if (optClient->am_choking)
    {
        optClient->sendUnChocke();
        if (optClient->peer_interested)
        {
            downloaderToChoke(optClient);
        }
    }
}

void recvHandshake(char infoHash[20])
{
    hanshake rec;
    if (rec.pstrlen != 19)
    {
        // close();
    }
    if (strcasecmp(rec.pstr, "BitTorrent protocol") != 0)
    {
        // close(sd);
    }
    if (strcasecmp(infoHash, rec.info_hash) != 0)
    {
        // close(sd);
    }
    // add it to peer list

    // int sd;
    // peer p(rec.peer_id, sd);
    // send
    // pl.push_back(p);
}