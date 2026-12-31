#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace flightmap::j2k {

// Raw lossless JPEG 2000 as used in X-Plane GRIB2 template 5.40.
// On failure the caller's samples are unchanged. See README.md for the profile.
bool decode(const std::uint8_t* bytes, std::size_t size, int width, int height,
            std::vector<std::int32_t>& samples);

} // namespace flightmap::j2k
