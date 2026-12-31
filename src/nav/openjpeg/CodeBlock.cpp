// FlightMap C++ implementation of the JPEG 2000 Part 1 MQ and bit-plane decoder.
// State transitions and context rules adapted from OpenJPEG 2.5.4 (mqc, t1).
// See LICENSE.md and NOTICES.txt for copyright and redistribution terms.
#include "CodeBlock.h"

#include <algorithm>
#include <array>
#include <vector>

namespace flightmap::j2k {
namespace {

struct Transition {
    std::uint16_t qe;
    std::uint8_t probable, rare;
    bool flip;
};

// One row per probability state. The most probable symbol is stored separately.
constexpr Transition states[] = {
    {0x5601, 1, 1, true}, {0x3401, 2, 6, false}, {0x1801, 3, 9, false},
    {0x0ac1, 4, 12, false}, {0x0521, 5, 29, false}, {0x0221, 38, 33, false},
    {0x5601, 7, 6, true}, {0x5401, 8, 14, false}, {0x4801, 9, 14, false},
    {0x3801, 10, 14, false}, {0x3001, 11, 17, false}, {0x2401, 12, 18, false},
    {0x1c01, 13, 20, false}, {0x1601, 29, 21, false}, {0x5601, 15, 14, true},
    {0x5401, 16, 14, false}, {0x5101, 17, 15, false}, {0x4801, 18, 16, false},
    {0x3801, 19, 17, false}, {0x3401, 20, 18, false}, {0x3001, 21, 19, false},
    {0x2801, 22, 19, false}, {0x2401, 23, 20, false}, {0x2201, 24, 21, false},
    {0x1c01, 25, 22, false}, {0x1801, 26, 23, false}, {0x1601, 27, 24, false},
    {0x1401, 28, 25, false}, {0x1201, 29, 26, false}, {0x1101, 30, 27, false},
    {0x0ac1, 31, 28, false}, {0x09c1, 32, 29, false}, {0x08a1, 33, 30, false},
    {0x0521, 34, 31, false}, {0x0441, 35, 32, false}, {0x02a1, 36, 33, false},
    {0x0221, 37, 34, false}, {0x0141, 38, 35, false}, {0x0111, 39, 36, false},
    {0x0085, 40, 37, false}, {0x0049, 41, 38, false}, {0x0025, 42, 39, false},
    {0x0015, 43, 40, false}, {0x0009, 44, 41, false}, {0x0005, 45, 42, false},
    {0x0001, 45, 43, false}, {0x5601, 46, 46, false}
};

class MqDecoder {
    struct Context {
        std::uint8_t state = 0;
        bool symbol = false;
    };
    std::array<Context, 19> contexts{};
    const std::uint8_t* cursor;
    const std::uint8_t* end;
    std::uint32_t interval = 0x8000;
    std::uint32_t code;
    int remaining = 0;
    int padding = 0;

    void refill() {
        const bool stuffed = *cursor == 0xff;
        const unsigned next = cursor + 1 == end ? 0xff : cursor[1];
        if (stuffed && next > 0x8f) {
            // A terminated segment is extended with virtual marker bytes.
            code += 0xff00;
            remaining = 8;
            ++padding;
        } else {
            if (cursor + 1 != end) ++cursor;
            else ++padding;
            code += next << (stuffed ? 9 : 8);
            remaining = stuffed ? 7 : 8;
        }
    }

public:
    MqDecoder(const std::uint8_t* data, std::size_t size)
        : cursor(data), end(data + size), code(std::uint32_t(*data) << 16) {
        contexts[0].state = 4;
        contexts[17].state = 3;
        contexts[18].state = 46;
        refill();
        code <<= 7;
        remaining -= 7;
    }

    bool bit(int index) {
        auto& ctx = contexts[index];
        const auto& state = states[ctx.state];
        interval -= state.qe;
        const bool lower = (code >> 16) < state.qe;
        if (!lower) {
            code -= std::uint32_t(state.qe) << 16;
            if (interval >= 0x8000) return ctx.symbol;
        }
        const bool rare = lower != (interval < state.qe);
        if (lower) interval = state.qe;
        const bool result = ctx.symbol != rare;
        ctx.state = rare ? state.rare : state.probable;
        if (rare && state.flip) ctx.symbol = !ctx.symbol;
        do {
            if (!remaining) refill();
            interval <<= 1;
            code <<= 1;
            --remaining;
        } while (interval < 0x8000);
        return result;
    }

    bool valid() const { return padding <= 3; }
};

// JPEG 2000 visits vertical stripes in groups of four. Store each group
// contiguously so a single zero test can skip all four empty samples.
// Each byte of neighbours counts horizontal, vertical and diagonal
// contributions in bits [0..1], [2..3] and [4..6]. No byte can overflow.
struct Column {
    std::int32_t value[4]{};
    std::uint32_t neighbours = 0;
    unsigned significant = 0, visited = 0, refined = 0;
};

constexpr int significance(int band, unsigned counts) {
    int h = counts & 3, v = (counts >> 2) & 3, d = counts >> 4;
    if (band == 3) {
        if (d < 2) return 3 * d + std::min(2, h + v);
        return d == 2 ? 6 + (h + v != 0) : 8;
    }
    if (band == 1) { const int t = h; h = v; v = t; }
    if (h == 2) return 8;
    if (h == 1) return v ? 7 : 5 + (d != 0);
    return v ? 2 + v : std::min(d, 2);
}

constexpr auto contextTable() {
    std::array<std::array<std::uint8_t, 128>, 4> result{};
    for (int b = 0; b < 4; ++b)
        for (int n = 0; n < 128; ++n)
            result[b][n] = static_cast<std::uint8_t>(significance(b, n));
    return result;
}
constexpr auto contextsByBand = contextTable();

class BitPlanes {
    const CodeBlock& block;
    const int pitch;
    const std::array<std::uint8_t,128>& contexts;
    std::vector<Column> buffer;
    MqDecoder mq;

    static int sign(int v) { return (v > 0) - (v < 0); }

    void becomeSignificant(Column* p, int row, int weight) {
        Column* above = row == 0 ? p-pitch : p;
        Column* below = row == 3 ? p+pitch : p;
        const int up = (row+3) % 4, down = (row+1) % 4;
        const int h = sign(sign(p[-1].value[row]) + sign(p[1].value[row]));
        const int v = sign(sign(above->value[up]) + sign(below->value[down]));
        const bool predictNegative = h < 0 || (!h && v < 0);
        const int context = h ? 12 + h * v : 9 + (v != 0);
        p->value[row] = mq.bit(context) != predictNegative ? -weight : weight;
        p->significant |= 1u << row;
        above->neighbours += 4u << (up*8);
        below->neighbours += 4u << (down*8);
        for (int side : {-1, 1}) {
            p[side].neighbours += 1u << (row*8);
            above[side].neighbours += 16u << (up*8);
            below[side].neighbours += 16u << (down*8);
        }
    }

    template<class Visit> void scan(Visit visit) {
        for (int y = 0; y < block.height; y += 4) {
            const int rows = std::min(4, block.height-y);
            auto* first = buffer.data() + (y/4 + 1)*pitch + 1;
            for (int x = 0; x < block.width; ++x) visit(first + x, rows);
        }
    }

    void propagate(int weight) {
        scan([&](Column* p, int rows) {
            if (!p->neighbours || p->significant == 15) return;
            for (int i = 0; i < rows; ++i) {
                const auto n = (p->neighbours >> (i*8)) & 127;
                if (!n || (p->significant & (1u << i))) continue;
                p->visited |= 1u << i;
                if (mq.bit(contexts[n])) becomeSignificant(p, i, weight);
            }
        });
    }

    void refine(int weight) {
        scan([&](Column* p, int rows) {
            const unsigned mask = p->significant & ~p->visited;
            if (!mask) return;
            for (int i = 0; i < rows; ++i) {
                if (!(mask & (1u << i))) continue;
                const bool adjacent = (p->neighbours & (127u << (i*8))) != 0;
                if (mq.bit((p->refined & (1u << i)) ? 16 : 14 + adjacent))
                    p->value[i] += p->value[i] > 0 ? weight : -weight;
            }
            p->refined |= mask;
        });
    }

    void cleanup(int weight) {
        scan([&](Column* p, int rows) {
            const unsigned skip = p->significant | p->visited;
            p->visited = 0;
            if (skip == 15) return;
            int first = 0;
            if (rows == 4 && !skip && !p->neighbours) {
                if (!mq.bit(17)) return;
                first = mq.bit(18) ? 2 : 0;
                first += mq.bit(18);
                becomeSignificant(p, first, weight);
                ++first;
            }
            for (int i = first; i < rows; ++i) {
                if (skip & (1u << i)) continue;
                const unsigned n = (p->neighbours >> (i*8)) & 127;
                if (mq.bit(contexts[n])) becomeSignificant(p, i, weight);
            }
        });
    }

public:
    BitPlanes(const CodeBlock& b, const std::uint8_t* data)
        : block(b), pitch(b.width + 2), contexts(contextsByBand[b.band]),
          buffer(pitch * ((b.height+3)/4 + 2)), mq(data, b.bytes) {}

    bool decode(std::int32_t* out, int stride) {
        for (int plane = block.planes - 1; plane >= 0; --plane) {
            const int weight = 1 << plane;
            if (plane != block.planes - 1) {
                propagate(weight);
                refine(weight);
            }
            cleanup(weight);
            if (!mq.valid()) return false;
        }
        for (int y = 0; y < block.height; ++y)
            for (int x = 0; x < block.width; ++x)
                out[y * stride + x] = buffer[(y/4 + 1) * pitch + x + 1].value[y%4];
        return true;
    }
};

} // namespace

bool decodeBlock(const CodeBlock& block, const std::uint8_t* data,
                 std::int32_t* output, int stride) {
    if (!block.bytes || block.planes < 1 || block.planes > 24) return false;
    return BitPlanes(block, data).decode(output, stride);
}

} // namespace flightmap::j2k
