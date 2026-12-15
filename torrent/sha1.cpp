#include "torrent/sha1.hpp"

#include <openssl/evp.h>

#include "torrent/metainfo.hpp"

namespace bt {

sha1_hash sha1(std::string_view bytes) {
    // EVP_Digest is OpenSSL's one-shot hash: set up, feed all the bytes, write the result.
    sha1_hash digest{};
    unsigned int written = 0;
    const int ok = EVP_Digest(bytes.data(), bytes.size(), digest.data(), &written, EVP_sha1(), nullptr);
    if (ok != 1 || written != digest.size()) {
        throw Error("sha1: OpenSSL could not compute the digest");
    }
    return digest;
}

std::string to_hex(const sha1_hash& digest) {
    static constexpr char kHexDigits[] = "0123456789abcdef";
    std::string hex;
    hex.reserve(digest.size() * 2);
    for (const std::uint8_t byte : digest) {          
        hex.push_back(kHexDigits[byte >> 4]);         // high 4 bits
        hex.push_back(kHexDigits[byte & 0x0F]);       // low 4 bits
    }
    return hex;
}

bool verify_piece(const metainfo& meta, std::size_t index, std::string_view data) {
    if (index >= meta.num_pieces()) {
        return false;
    }
    // Check the size first
    if (static_cast<std::int64_t>(data.size()) != meta.piece_size(index)) {
        return false;
    }
    return sha1(data) == meta.piece_hashes[index];
}

}
