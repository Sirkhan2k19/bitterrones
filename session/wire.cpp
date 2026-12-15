
#include <string.h>
#include <iostream>
#include <vector>
#include <arpa/inet.h>
#include <bitset>
#include <iostream>
#include <random>
#include <span>
#include <algorithm>

#include "wire.hpp"
#include "runtime/event_loop.hpp"
#include "runtime/io.hpp"
#include "runtime/log.hpp"


using namespace std::chrono_literals;

namespace bt
{

    // Reads a 4-byte big-endian number starting at bytes[at].
    static std::uint32_t read_u32(std::span<const std::byte> bytes, std::size_t at)
    {
        std::uint32_t value = 0;
        for (std::size_t i = 0; i < 4; i++)
        {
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

        switch (id)
        {
        case 0:
        case 1:
        case 2:
        case 3:
            if (payload.size() != 0)
            {
                throw std::runtime_error("choke/unchoke/interested message has a payload");
            }
            if (id == 0)
                m.type = message_type::choke;
            if (id == 1)
                m.type = message_type::unchoke;
            if (id == 2)
                m.type = message_type::interested;
            if (id == 3)
                m.type = message_type::not_interested;
            break;

        case 4:
            if (payload.size() != 4)
            {
                throw std::runtime_error("have message has the wrong length");
            }
            m.type = message_type::have;
            m.block.piece_index = read_u32(payload, 0);
            break;

        case 5:
        {
            std::size_t needed_bytes = (piece_count + 7) / 8;
            if (payload.size() != needed_bytes)
            {
                throw std::runtime_error("bitfield has the wrong length");
            }
            m.type = message_type::bitfield;
            m.pieces.resize(piece_count);
            // Piece 0 is the highest bit of the first byte.
            for (std::uint32_t i = 0; i < piece_count; i++)
            {
                std::uint8_t byte = static_cast<std::uint8_t>(payload[i / 8]);
                int shift = 7 - static_cast<int>(i % 8);
                m.pieces[i] = ((byte >> shift) & 1) == 1;
            }
            break;
        }

        case 6:
        case 8:
            if (payload.size() != 12)
            {
                throw std::runtime_error("request/cancel message has the wrong length");
            }
            m.type = (id == 6) ? message_type::request : message_type::cancel;
            m.block.piece_index = read_u32(payload, 0);
            m.block.offset = read_u32(payload, 4);
            m.block.length = read_u32(payload, 8);
            break;

        case 7:
            if (payload.size() < 8)
            {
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

    rt::task<peer_message> read_message(const net::socket &s,
                                        std::uint32_t piece_count,
                                        std::chrono::milliseconds idle_timeout)
    {
        std::vector<std::byte> length_bytes(4);
        co_await rt::read_exact(s, length_bytes, idle_timeout);
        std::uint32_t length = read_u32(length_bytes, 0);

        if (length == 0)
        {
            peer_message keep_alive;
            keep_alive.type = message_type::keep_alive;
            co_return keep_alive;
        }

        // The largest legal messages are a bitfield and a piece with a 128 KiB block.
        std::uint32_t largest_bitfield = 1 + (piece_count + 7) / 8;
        std::uint32_t largest_piece = 1 + 8 + 128 * 1024;
        std::uint32_t limit = largest_piece;
        if (largest_bitfield > limit)
        {
            limit = largest_bitfield;
        }
        if (length > limit)
        {
            throw std::runtime_error("peer sent a message that is too long");
        }

        std::vector<std::byte> body(length);
        co_await rt::read_exact(s, body, idle_timeout);
        co_return decode_message(body, piece_count);
    }
    rt::task<> send_message(const net::socket &s, peer_message message)
    {
        std::span<const std::byte> sendBuff;
        header m;
        switch (message.type)
        {
        case message_type::choke:
            m.len = htonl(1);
            m.id = 0;
            sendBuff = std::span{(std::byte *)&m, 5};
            co_await rt::write_all(s, sendBuff);
            break;
        case message_type::unchoke:
            m.len = htonl(1);
            m.id = 1;
            sendBuff = std::span{(std::byte *)&m, 5};
            co_await rt::write_all(s, sendBuff);
            break;
        case message_type::interested:
            m.len = htonl(1);
            m.id = 2;
            sendBuff = std::span{(std::byte *)&m, 5};
            co_await rt::write_all(s, sendBuff);
            break;

        case message_type::not_interested:
            m.len = htonl(1);
            m.id = 3;
            sendBuff = std::span{(std::byte *)&m, 5};
            co_await rt::write_all(s, sendBuff);
            break;

        case message_type::have:
        {
            m.len = htonl(5);
            m.id = 4;
            sendBuff = std::span{(std::byte *)&m, 5};
            int index = htonl(message.block.piece_index);
            co_await rt::write_all(s, sendBuff);
            sendBuff = std::span{(std::byte *)&index, 4};

            co_await rt::write_all(s, sendBuff);

            break;
        }

        case message_type::bitfield:
        {
            std::size_t size = (message.pieces.size() + 7) / 8;

            std::vector<std::byte> bits(size, std::byte{0});
            
            for (std::size_t i = 0; i < message.pieces.size(); i++) {
                if (message.pieces[i]) {
                    bits[i / 8] |= static_cast<std::byte>(0x80 >> (i % 8));
                }
            }

            m.len = htonl(1 + size);
            m.id = 5;
            sendBuff = std::span{(std::byte *) &m, 5};
            co_await rt::write_all(s, sendBuff);
            co_await rt::write_all(s, bits);

            break;
        }

        case message_type::request:
            m.len = htonl(13);
            m.id = 6;
            message.block.length = htonl(message.block.length);
            message.block.offset = htonl(message.block.offset);
            message.block.piece_index = htonl(message.block.piece_index);
            sendBuff = std::span{(std::byte *)&m, 5};
            co_await rt::write_all(s, sendBuff);
            sendBuff = std::span{(std::byte *)&message.block, 12};
            co_await rt::write_all(s, sendBuff);
            break;

        case message_type::piece:
            m.len = htonl(9 + message.data.size());
            m.id = 7;
            message.block.offset = htonl(message.block.offset);
            message.block.piece_index = htonl(message.block.piece_index);
            sendBuff = std::span{(std::byte *)&m, 5};
            co_await rt::write_all(s, sendBuff);
            sendBuff = std::span{(std::byte *)&message.block, 8};
            co_await rt::write_all(s, sendBuff);
            
            co_await rt::write_all(s, message.data);
            break;
        case message_type::keep_alive:
            m.len = 0;
            sendBuff = std::span{(std::byte *)&m, 4};
            co_await rt::write_all(s, sendBuff);
            break;
        case message_type::cancel: 
            m.len = htonl(13);
            m.id = 8;
            message.block.length = htonl(message.block.length);
            message.block.offset = htonl(message.block.offset);
            message.block.piece_index = htonl(message.block.piece_index);
            sendBuff = std::span{(std::byte *)&m, 5};
            co_await rt::write_all(s, sendBuff);
            sendBuff = std::span{(std::byte *)&message.block, 12};
            co_await rt::write_all(s, sendBuff);
        case message_type::unknown:
            break;
        }
    }

    // every 30 sec
    std::vector<int> choose_unchoked_peers(const std::vector<choke_candidate> &peers,
                                           bool seeding)
    {
        const std::size_t UPLOAD_SLOTS = 3;
        std::vector<int> chosen;

        auto cmpFun = [seeding](choke_candidate a, choke_candidate b)
        {
            if (seeding) 
            {
                return a.uploaded_to > b.uploaded_to;
            }
            return a.downloaded_from > b.downloaded_from;
        
        };
        
        std::vector<choke_candidate> sorted = peers;
        std::sort(sorted.begin(), sorted.end(), cmpFun);

        for (const choke_candidate &p : sorted)
        {
            if (p.interested && chosen.size() < UPLOAD_SLOTS)
            {
                chosen.push_back(p.id);
            }
        }
        bool changed = true;
        for (int attempt = 0; attempt < 100 && changed; attempt++)
        {
            for (const choke_candidate &p : sorted)
            {

                if (!p.interested || p.unchoked || std::find(chosen.begin(), chosen.end(), p.id) != chosen.end())
                {
                    continue;
                }

                static std::default_random_engine generator(std::random_device{}());
                double probablity = (p.downloaded_from == 0) ? 0.75 : 0.25;
                std::bernoulli_distribution distribution(probablity);
                if (distribution(generator))
                {
                    chosen.push_back(p.id);
                    changed = false;
                    break;
                }
            }
        }
        return chosen;
    }

    rt::task<peer_id> exchange_handshake(const net::socket &s, sha1_hash info_hash,
                                         peer_id my_id, std::chrono::milliseconds timeout)
    {
        std::array<std::byte, HBODY_LEN> message{};
        memcpy(&message[PROTOCOL_BYTE], PSTR, PSTR_LEN);
        message[LENGTH_BYTE] = std::byte{PSTR_LEN};
        

        memcpy(&message[HASH_BYTE], info_hash.data(), 20);
        memcpy(&message[ID_BYTE],my_id.data(), 20);
        
        co_await rt::write_all(s, message, timeout);
        
        
        std::array<std::byte, HBODY_LEN> body{};            
        co_await rt::read_exact(s, body, timeout);
        
        uint8_t plen = static_cast<uint8_t>(body[0]);
        if (plen != PSTR_LEN)
        {
            throw std::runtime_error("peer sent invalid handshake");
        }
        
        if (memcmp(&body[PROTOCOL_BYTE], PSTR, PSTR_LEN) != 0 || memcmp(&body[HASH_BYTE], info_hash.data(), 20) != 0)
        {
            throw std::runtime_error("peer sent invalid handshake");
        }
        
        peer_id ret_val;
        memcpy(ret_val.data(), &body[ID_BYTE], 20);
        if (ret_val == my_id) {     // drop connections to self
            throw std::runtime_error("Connection to self");
        }
        co_return ret_val;
    }


} // namespace bt
