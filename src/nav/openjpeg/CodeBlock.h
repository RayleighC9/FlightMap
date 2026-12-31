#pragma once

#include <cstddef>
#include <cstdint>

namespace flightmap::j2k {

struct CodeBlock {
    int x, y, width, height;
    int band, planes;
    std::size_t bytes;
};

// One independent, fully coded MQ segment. The packet reader checks bounds.
bool decodeBlock(const CodeBlock& block, const std::uint8_t* data,
                 std::int32_t* output, int stride);

} // namespace flightmap::j2k
