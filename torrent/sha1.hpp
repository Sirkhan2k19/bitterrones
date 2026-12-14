// SHA-1, for the info hash and for checking pieces.

// Owner: Jerome
// Used by: Cole (storage)
#pragma once

#include <cstddef>
#include <vector>

#include "common/types.hpp"

namespace bt {

sha1_hash sha1_of(std::vector<std::byte> data);

}  // namespace bt
