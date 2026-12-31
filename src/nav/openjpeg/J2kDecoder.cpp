// FlightMap C++ decoder for the raw, single-component GRIB2 J2K profile.
// Packet and reversible transform rules adapted from OpenJPEG 2.5.4.
// See LICENSE.md and NOTICES.txt for copyright and redistribution terms.
#include "J2kDecoder.h"
#include "CodeBlock.h"

#include <algorithm>
#include <array>
#include <new>
#include <utility>

namespace flightmap::j2k {
namespace {

struct InvalidStream {};
void require(bool condition) {
    if (!condition) throw InvalidStream{};
}

class Reader {
    const std::uint8_t* ptr;
    std::size_t left;
public:
    Reader(const std::uint8_t* data, std::size_t size) : ptr(data), left(size) {}
    bool empty() const { return !left; }
    const std::uint8_t* take(std::size_t n) {
        require(n <= left);
        const auto* start = ptr;
        ptr += n;
        left -= n;
        return start;
    }
    unsigned byte() { return *take(1); }
    unsigned word() {
        const auto* p = take(2);
        return (unsigned(p[0]) << 8) | p[1];
    }
    std::uint32_t dword() {
        const std::uint32_t high = word();
        return (high << 16) | word();
    }
    Reader segment() {
        const unsigned length = word();
        require(length >= 2);
        return {take(length - 2), length - 2};
    }
};

class PacketBits {
    Reader& input;
    unsigned current = 0;
    int left = 0;
public:
    explicit PacketBits(Reader& r) : input(r) {}
    int bit() {
        if (!left) {
            left = current == 0xff ? 7 : 8;
            current = input.byte();
            require(left == 8 || current < 128);
        }
        return (current >> --left) & 1;
    }
    unsigned bits(int n) {
        unsigned result = 0;
        while (n--) result = 2 * result + bit();
        return result;
    }
    int passes() {
        if (!bit()) return 1;
        if (!bit()) return 2;
        int n = bits(2);
        if (n < 3) return n + 3;
        n = bits(5);
        return n < 31 ? 6 + n : 37 + bits(7);
    }
    void align() {
        if (current == 0xff) require(input.byte() < 128);
    }
};

int ceilDiv(int x, int n) { return (x + n - 1) / n; }

// Each precinct has one inclusion tree and one zero-bit-plane tree per band.
// With a single quality layer each node is decoded at most once.
class TagTree {
    struct Level { int offset, width; };
    std::vector<Level> levels;
    std::vector<signed char> values;
public:
    TagTree(int width, int height) {
        int size = 0;
        for (;;) {
            levels.push_back({size, width});
            size += width * height;
            if (width == 1 && height == 1) break;
            width = (width + 1) / 2;
            height = (height + 1) / 2;
        }
        values.assign(size, -1);
    }
    int read(PacketBits& bits, int x, int y, int limit) {
        int value = 0;
        for (int i = int(levels.size()) - 1; i >= 0 && value < limit; --i) {
            const auto& level = levels[i];
            auto& node = values[level.offset + (y >> i) * level.width + (x >> i)];
            if (node < 0) {
                while (value < limit && !bits.bit()) ++value;
                node = static_cast<signed char>(value);
            }
            value = node;
        }
        return value;
    }
};

struct Layout {
    int width, height, tileWidth = 0, tileHeight = 0;
    int depth = 0, precision = 0, blockWidth = 0, blockHeight = 0;
    static constexpr int maxDepth = 8;
    std::array<int, maxDepth+1> precinctWidth{}, precinctHeight{};
    std::array<int, maxDepth*3+1> planes{};

    void size(Reader r) {
        require(r.word() == 0); // JPEG 2000 Part 1
        require(r.dword() == unsigned(width) && r.dword() == unsigned(height));
        require(r.dword() == 0 && r.dword() == 0);
        const auto tw = r.dword(), th = r.dword();
        require(tw && th && tw <= 2000000 && th <= 2000000);
        tileWidth = std::min(width, int(tw));
        tileHeight = std::min(height, int(th));
        require(r.dword() == 0 && r.dword() == 0 && r.word() == 1);
        precision = int(r.byte()) + 1; // unsigned, no subsampling
        require(precision <= 16 && r.byte() == 1 && r.byte() == 1 && r.empty());
    }

    void coding(Reader r) {
        const unsigned explicitPrecincts = r.byte();
        require(explicitPrecincts <= 1 && r.byte() <= 1 && r.word() == 1 && r.byte() == 0);
        depth = r.byte();
        const int bx = r.byte() + 2, by = r.byte() + 2;
        require(depth <= maxDepth && bx + by <= 12 && r.byte() == 0 && r.byte() == 1);
        blockWidth = 1 << bx;
        blockHeight = 1 << by;
        for (int level = 0; level <= depth; ++level) {
            const unsigned p = explicitPrecincts ? r.byte() : 0xff;
            precinctWidth[level] = 1 << (p & 15);
            precinctHeight[level] = 1 << (p >> 4);
            if (level) require(precinctWidth[level] >= 2 && precinctHeight[level] >= 2);
        }
        require(r.empty());
    }

    void quantization(Reader r) {
        const unsigned style = r.byte();
        require((style & 31) == 0); // reversible, no quantization
        for (int i = 0; i <= 3 * depth; ++i) {
            planes[i] = int(r.byte() >> 3) + int(style >> 5) - 1;
            require(planes[i] > 0 && planes[i] <= precision + 4);
        }
        require(r.empty());
    }
};

// Subbands are stored in quadrants of a single tile-sized buffer. The
// low-resolution corner is reconstructed in place before the next scale.
void inverse53(std::int32_t* data, int length, int stride, std::vector<std::int32_t>& tmp) {
    if (length <= 1) return;
    const int low = (length + 1) / 2;
    for (int i = 0; i < length / 2; ++i) tmp[2*i+1] = data[(low+i)*stride];
    for (int i = 0; i < length; i += 2) {
        const auto a = tmp[i ? i-1 : 1];
        const auto b = tmp[i+1 < length ? i+1 : i-1];
        tmp[i] = data[(i/2)*stride] - ((a+b+2) >> 2);
    }
    for (int i = 1; i < length; i += 2) {
        const auto right = tmp[i+1 < length ? i+1 : i-1];
        tmp[i] += (tmp[i-1]+right) >> 1;
    }
    for (int i = 0; i < length; ++i) data[i*stride] = tmp[i];
}

class Tile {
    const Layout& layout;
    int width, height;
    std::vector<std::int32_t> samples, scratch;
    std::vector<CodeBlock> blocks;

    void bandHeader(PacketBits& bits, int band, int level, int w, int h, int px, int py) {
        const bool highX = band & 1, highY = band & 2;
        const int split = level == 0 ? 1 : 2;
        const int pw = layout.precinctWidth[level] / split;
        const int ph = layout.precinctHeight[level] / split;
        const int bw = std::min(pw, layout.blockWidth), bh = std::min(ph, layout.blockHeight);
        const int lowW = (w+1)/2, lowH = (h+1)/2;
        const int bandW = level == 0 ? w : (highX ? w/2 : lowW);
        const int bandH = level == 0 ? h : (highY ? h/2 : lowH);
        const int x0 = px*pw, y0 = py*ph;
        const int dx = std::min(pw, bandW-x0), dy = std::min(ph, bandH-y0);
        if (dx <= 0 || dy <= 0) return;
        const int cols = ceilDiv(dx, bw), rows = ceilDiv(dy, bh);
        TagTree inclusion(cols, rows), zeroes(cols, rows);
        const int maxPlanes = layout.planes[level ? (level-1)*3 + band : 0];
        for (int y = 0; y < rows; ++y) {
            for (int x = 0; x < cols; ++x) {
                if (inclusion.read(bits, x, y, 1)) continue;
                const int planes = maxPlanes - zeroes.read(bits, x, y, maxPlanes);
                const int passes = bits.passes();
                require(planes > 0 && passes == 3 * planes - 2);
                int n = 3;
                for (int v = passes; v > 1; v >>= 1) ++n;
                while (bits.bit()) require(++n <= 30);
                const auto size = bits.bits(n);
                require(size != 0);
                blocks.push_back({(highX ? lowW : 0) + x0 + x*bw,
                                  (highY ? lowH : 0) + y0 + y*bh,
                                  std::min(bw,dx-x*bw), std::min(bh,dy-y*bh),
                                  band, planes, size});
            }
        }
    }

    void packet(Reader& input, int level, int w, int h, int px, int py) {
        blocks.clear();
        PacketBits bits(input);
        if (bits.bit()) {
            if (!level) bandHeader(bits, 0, level, w, h, px, py);
            else for (int band = 1; band <= 3; ++band)
                bandHeader(bits, band, level, w, h, px, py);
        }
        bits.align();
        for (const auto& b : blocks) {
            auto* out = samples.data() + b.y*width + b.x;
            require(decodeBlock(b, input.take(b.bytes), out, width));
        }
    }

public:
    Tile(const Layout& spec, int w, int h)
        : layout(spec), width(w), height(h), samples(w*h), scratch(std::max(w,h)) {}

    void decode(Reader input, std::int32_t* out) {
        for (int level = 0; level <= layout.depth; ++level) {
            const int scale = 1 << (layout.depth - level);
            const int w = ceilDiv(width, scale), h = ceilDiv(height, scale);
            const int cols = ceilDiv(w, layout.precinctWidth[level]);
            const int rows = ceilDiv(h, layout.precinctHeight[level]);
            for (int y = 0; y < rows; ++y)
                for (int x = 0; x < cols; ++x) packet(input, level, w, h, x, y);
            if (!level) continue;
            for (int y = 0; y < h; ++y) inverse53(samples.data()+y*width, w, 1, scratch);
            for (int x = 0; x < w; ++x) inverse53(samples.data()+x, h, width, scratch);
        }
        require(input.empty());
        const int shift = 1 << (layout.precision-1);
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                const int value = samples[y*width+x] + shift;
                require(value >= 0 && value < 2*shift);
                out[y*layout.width+x] = value;
            }
        }
    }
};

void readStream(Reader input, Layout& layout, std::vector<std::int32_t>& output) {
    require(input.word() == 0xff4f && input.word() == 0xff51);
    layout.size(input.segment());
    bool coding = false, quantized = false;
    unsigned marker = input.word();
    while (marker != 0xff90) {
        auto segment = input.segment();
        switch (marker) {
        case 0xff52: require(!coding); layout.coding(segment); coding = true; break;
        case 0xff5c: require(coding && !quantized); layout.quantization(segment); quantized = true; break;
        case 0xff64: break; // COM
        default: throw InvalidStream{};
        }
        marker = input.word();
    }
    require(coding && quantized);
    const int cols = ceilDiv(layout.width, layout.tileWidth);
    const int rows = ceilDiv(layout.height, layout.tileHeight);
    require(cols * rows <= 65535);
    // Every subsequent tile must start on a precinct boundary at each scale.
    for (int level = 0; level <= layout.depth; ++level) {
        const int scale = 1 << (layout.depth-level);
        require(cols == 1 || layout.tileWidth % (scale * layout.precinctWidth[level]) == 0);
        require(rows == 1 || layout.tileHeight % (scale * layout.precinctHeight[level]) == 0);
    }
    output.resize(layout.width*layout.height);
    for (int index = 0; index < cols*rows; ++index) {
        require(marker == 0xff90 && input.word() == 10 && input.word() == unsigned(index));
        const auto length = input.dword();
        require(length >= 14 && input.byte() == 0 && input.byte() <= 1 && input.word() == 0xff93);
        const int x = index % cols * layout.tileWidth, y = index / cols * layout.tileHeight;
        Tile tile(layout, std::min(layout.tileWidth, layout.width-x),
                  std::min(layout.tileHeight, layout.height-y));
        tile.decode({input.take(length-14),length-14}, output.data() + y*layout.width + x);
        marker = input.word();
    }
    require(marker == 0xffd9 && input.empty());
}

} // namespace

bool decode(const std::uint8_t* bytes, std::size_t size, int width, int height,
            std::vector<std::int32_t>& samples) {
    if (!bytes || width <= 0 || height <= 0 || std::int64_t(width)*height > 2000000) return false;
    try {
        Layout layout{width,height};
        std::vector<std::int32_t> decoded;
        readStream({bytes,size}, layout, decoded);
        samples.swap(decoded);
        return true;
    } catch (const InvalidStream&) {
        return false;
    } catch (const std::bad_alloc&) {
        return false;
    }
}

} // namespace flightmap::j2k
