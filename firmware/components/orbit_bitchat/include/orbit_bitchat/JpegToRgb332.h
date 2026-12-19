#pragma once

#include <cstddef>
#include <cstdint>

namespace orbit_bitchat {

bool jpegToRgb332(const uint8_t* jpeg, size_t len, int outSide, uint8_t* out);

}
