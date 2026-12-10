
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
// maybr make this a class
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
std::vector<bool> myBitField;

peer::peer(char *id, net::client::socket socket,
           net::client::endpoint address)
{
    strcpy(peer_id, id);
    this->address = address;
    this->socket = socket;
    am_choking = true;
    am_interested = false;
    peer_choking = true;
    peer_interested = false;
}
void peer::sendHave(unsigned int pIndex)
{
    msg have;
    have.len = 5;
    have.id = 4;
    have.payload = &pIndex;
    // sendMsg(sd, &have);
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
void peer::sendIntrested()
{
    am_interested = true;
    int len;
    msg intrested;
    intrested.len = htonl(1);
    intrested.id = 2;
    // sendMsg(sd, &intrested);
}
void peer::sendNotIntrested()
{
    am_interested = false;

    int len;
    msg notIntrested;
    notIntrested.len = htonl(1);
    notIntrested.id = 3;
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
void peer::sendBitField()
{
    msg have;
    have.len = htonl(5);
    have.id = 4;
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
    bitFied pBF[bF.size() / 8];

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

void readIncomingMsd(peer *p)
{
    msg m;
    // recv first 5 bytes
    // recv();
    switch (m.id)
    {
    case choke:
        p->peer_choking = true;
        break;
    case unchoke:
        p->peer_choking = false;
        break;
    case interested:
        p->peer_interested = true;
        if (!p->am_choking)
        {
            downloaderToChoke(p);
        }
        chokeAlgo();

        break;
    case notiInterested:
        p->peer_interested = false;
        chokeAlgo();
        break;
    case have:
        uint32_t index;
        // RECV INDEX
        p->bF[index] = true;
        break;
    case bitfield:
        int k = 20;
        bitFied *pBF = (bitFied *)malloc(k);
        // recv payload
        int byte;
        for (int i = 0; i < myBitField.size(); i++)
        {
            int bit = i % 8;
            if (bit == 0)
            {
                p->bF.push_back(pBF[byte].b0);
            }
            else if (bit == 1)
            {
                p->bF.push_back(pBF[byte].b1);
            }
            else if (bit == 2)
            {
                p->bF.push_back(pBF[byte].b2);
            }
            else if (bit == 3)
            {
                p->bF.push_back(pBF[byte].b3);
            }
            else if (bit == 4)
            {
                p->bF.push_back(pBF[byte].b4);
            }
            else if (bit == 5)
            {
                p->bF.push_back(pBF[byte].b5);
            }
            else if (bit == 6)
            {
                p->bF.push_back(pBF[byte].b6);
            }
            else if (bit == 7)
            {
                p->bF.push_back(pBF[byte].b7);
                byte++;
            }
        }
        free((void *)pBF);
        break;
    case request:
        //

        break;
    case piece:
        // send over to piplinig
        break;
    case cancel:
        //
        break;
    }
}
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
    if (downloader[worseDownloader]->uploadrate > p->uploadrate || p == optClient)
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