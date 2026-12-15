#pragma once
// The bencode layer, a thin safe wrapper around fbdtemme/bencode.
// Bdecoding (bytes -> values): DecodedDoc, plus the require_* / as_* lookups.
// Bencoding (values -> bytes): encode().
// Decoding use:
//     bt::DecodedDoc doc(std::move(file_bytes));
//     auto root = bt::as_dict(doc.root(), "metainfo");
//     auto info = bt::require_dict(root, "info");
//     std::int64_t piece_length = bt::require_int(info, "piece length");
//     std::string_view info_bytes = doc.raw(bt::require_value(root, "info"));   //hash
//     if (info.contains("length")) { ... }                    //key present or not

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

#include <bencode/bencode.hpp>

#include "common/types.hpp"

namespace bt {

// A decoded bencode document that owns its bytes.
// It keeps the input bytes and the library's descriptor table together, so every view taken from root() stays valid for as long as this object lives, including after it is moved.
class DecodedDoc {
public:
    explicit DecodedDoc(std::string bytes);

    DecodedDoc(DecodedDoc&&) noexcept = default;
    DecodedDoc& operator=(DecodedDoc&&) noexcept = default;
    DecodedDoc(const DecodedDoc&) = delete;
    DecodedDoc& operator=(const DecodedDoc&) = delete;

    // The top-level value.
    bencode::bview root() const noexcept;

    // The exact encoded bytes of 'value'
    // Use raw(info) for the info_hash. Do not use the library's bview::bencoded_view()
        std::string_view raw(const bencode::bview& value) const;

    // All the input bytes.
    std::string_view bytes() const noexcept { return *buffer_; }

private:
    void validate(const bencode::bview& value) const;

    std::unique_ptr<const std::string> buffer_; 
    bencode::descriptor_table table_;
};

// Dictionary lookups. 
bencode::bview      require_value(const bencode::dict_bview& dict, std::string_view key);
bencode::dict_bview require_dict(const bencode::dict_bview& dict, std::string_view key);
bencode::list_bview require_list(const bencode::dict_bview& dict, std::string_view key);
std::string_view    require_string(const bencode::dict_bview& dict, std::string_view key);
std::int64_t        require_int(const bencode::dict_bview& dict, std::string_view key);

// Type checks on one value.'what' names the value in the error.
bencode::dict_bview as_dict(const bencode::bview& value, std::string_view what);
bencode::list_bview as_list(const bencode::bview& value, std::string_view what);
std::string_view    as_string(const bencode::bview& value, std::string_view what);
std::int64_t        as_int(const bencode::bview& value, std::string_view what);

//Bencoding
// Build a value with the library's bencode::bvalue, then encode it:
// The output follows the rules
//   strings    <length>:<bytes>      "4:spam"  (binary-safe: any bytes, including zero bytes)
//   integers   i<base ten>e          "i3e", "i-3e", "i0e"; never leading zeros or "-0"
//   lists      l<items>e             "l4:spam4:eggse"
//   dicts      d<key><value>...e     keys are strings, written sorted as raw bytes

//  Bencodes `value`. Before returning, it decodes its own output with DecodedDoc, so anything
//  encode() returns is guaranteed to be accepted bencode.
std::string encode(const bencode::bvalue& value);

// Copies a decoded value into an editable bencode::bvalue that owns its data
bencode::bvalue to_value(const bencode::bview& view);

} 
