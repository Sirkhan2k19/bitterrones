#include "bencoding/bencode_util.hpp"

#include <cstdint>
#include <functional>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace bt {

namespace {

std::string quoted(std::string_view key) {
    return "'" + std::string(key) + "'";
}

// "4:spam" -> rejects a length prefix like "04" or "00". The library already rejects some of these.
void check_string_length_prefix(std::string_view encoded) {
    const std::string_view length = encoded.substr(0, encoded.find(':'));
    if (length.size() > 1 && length.front() == '0') {
        throw ParseError("bencode: string length has a leading zero");
    }
}

}

// DecodedDoc
DecodedDoc::DecodedDoc(std::string bytes)
    : buffer_(std::make_unique<const std::string>(std::move(bytes))) {
    if (buffer_->empty()) {
        throw ParseError("bencode: empty input");
    }
    // The library stores positions as 32-bit numbers.
    if (buffer_->size() > std::numeric_limits<std::uint32_t>::max()) {
        throw ParseError("bencode: input too large");
    }

    try {
        table_ = bencode::decode_view(std::string_view(*buffer_));
    } catch (const bencode::exception& e) {
        throw ParseError(std::string("bencode: ") + e.what());
    }

    if (raw(root()).size() != buffer_->size()) {
        throw ParseError("bencode: unexpected data after the end of the value");
    }
    validate(root());
}

bencode::bview DecodedDoc::root() const noexcept {
    return table_.get_root();
}

std::string_view DecodedDoc::raw(const bencode::bview& value) const {
    const bencode::descriptor* desc = bencode::detail::get_storage(value);
    const auto& all = table_.descriptors();
    const std::less<const bencode::descriptor*> before{};
    if (desc == nullptr || before(desc, all.data()) || !before(desc, all.data() + all.size())) {
        throw std::invalid_argument("DecodedDoc::raw: value does not belong to this document");
    }

    const std::string_view text = *buffer_;
    const std::size_t start = desc->position();
    std::size_t end = 0;

    switch (value.type()) {
    case bencode::bencode_type::integer: {            
        const std::size_t e = text.find('e', start);
        if (e == std::string_view::npos) {
            throw ParseError("bencode: unterminated integer");
        }
        end = e + 1;
        break;
    }
    case bencode::bencode_type::string:              
        end = start + desc->offset() + desc->size();
        break;
    case bencode::bencode_type::list:                
    case bencode::bencode_type::dict:                
        end = std::next(desc, desc->offset())->position() + 1;
        break;
    default:
        throw std::invalid_argument("DecodedDoc::raw: uninitialized value");
    }
    return text.substr(start, end - start);
}

void DecodedDoc::validate(const bencode::bview& value) const {
    switch (value.type()) {
    case bencode::bencode_type::integer: {
        //"i03e" and "i-0e" rejected but accepts "i00e".
        std::string_view digits = raw(value);
        digits = digits.substr(1, digits.size() - 2);
        if (digits.starts_with('-')) {
            digits.remove_prefix(1);
        }
        if (digits.size() > 1 && digits.front() == '0') {
            throw ParseError("bencode: integer has a leading zero");
        }
        break;
    }
    case bencode::bencode_type::string:
        check_string_length_prefix(raw(value));
        break;
    case bencode::bencode_type::list:
        for (bencode::bview element : bencode::get_list(value)) {
            validate(element);
        }
        break;
    case bencode::bencode_type::dict: {
        std::string_view previous;
        bool first = true;
        for (auto [key, element] : bencode::get_dict(value)) {       
            const std::string_view k = key;
            check_string_length_prefix(raw(key));
            if (!first && k <= previous) {
                throw ParseError(k == previous ? "bencode: duplicate dictionary key " + quoted(k) : "bencode: dictionary keys are not sorted at " + quoted(k));
            }
            previous = k;
            first = false;
            validate(element);
        }
        break;
    }
    default:
        throw ParseError("bencode: uninitialized value");
    }
}

// Lookups and type checks
bencode::bview require_value(const bencode::dict_bview& dict, std::string_view key) {
    const auto it = dict.find(key);
    if (it == dict.end()) {
        throw ParseError("missing key " + quoted(key));
    }
    return (*it).second;     // copy now
}

bencode::dict_bview require_dict(const bencode::dict_bview& dict, std::string_view key) {
    return as_dict(require_value(dict, key), key);
}

bencode::list_bview require_list(const bencode::dict_bview& dict, std::string_view key) {
    return as_list(require_value(dict, key), key);
}

std::string_view require_string(const bencode::dict_bview& dict, std::string_view key) {
    return as_string(require_value(dict, key), key);
}

std::int64_t require_int(const bencode::dict_bview& dict, std::string_view key) {
    return as_int(require_value(dict, key), key);
}

bencode::dict_bview as_dict(const bencode::bview& value, std::string_view what) {
    if (!bencode::holds_dict(value)) {
        throw ParseError(quoted(what) + " must be a dictionary");
    }
    return bencode::get_dict(value);
}

bencode::list_bview as_list(const bencode::bview& value, std::string_view what) {
    if (!bencode::holds_list(value)) {
        throw ParseError(quoted(what) + " must be a list");
    }
    return bencode::get_list(value);
}

std::string_view as_string(const bencode::bview& value, std::string_view what) {
    if (!bencode::holds_string(value)) {
        throw ParseError(quoted(what) + " must be a string");
    }
    return bencode::get_string(value);
}

std::int64_t as_int(const bencode::bview& value, std::string_view what) {
    if (!bencode::holds_integer(value)) {
        throw ParseError(quoted(what) + " must be an integer");
    }
    return bencode::get_integer(value).value();
}

// Bencoding
std::string encode(const bencode::bvalue& value) {
    if (bencode::holds_uninitialized(value)) {
        throw std::invalid_argument("bt::encode: the value is empty (never assigned)");
    }
    std::string bytes = bencode::encode(value);

    // Self-check: decode what was written. 
    try {
        const DecodedDoc check(bytes);
    } catch (const ParseError& e) {
        throw std::invalid_argument(std::string("bt::encode: the value contains an empty item (") + e.what() + ")");
    }
    return bytes;
}

bencode::bvalue to_value(const bencode::bview& view) {
    switch (view.type()) {
    case bencode::bencode_type::integer:
        return bencode::bvalue(bencode::get_integer(view).value());
    case bencode::bencode_type::string:
        return bencode::bvalue(std::string(std::string_view(bencode::get_string(view))));
    case bencode::bencode_type::list: {
        bencode::bvalue out(bencode::btype::list);
        auto& items = bencode::get_list(out);
        for (const bencode::bview element : bencode::get_list(view)) {
            items.push_back(to_value(element));
        }
        return out;
    }
    case bencode::bencode_type::dict: {
        bencode::bvalue out(bencode::btype::dict);
        auto& entries = bencode::get_dict(out);
        for (auto [key, element] : bencode::get_dict(view)) {
            entries.emplace(std::string(std::string_view(key)), to_value(element));
        }
        return out;
    }
    default:
        throw std::invalid_argument("bt::to_value: uninitialized value");
    }
}

}
