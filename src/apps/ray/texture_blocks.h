#pragma once

// Texture images as the graphics card reads them: mip levels, and blocks of 4 x 4 texels in 8 or 16 bytes.
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <thread>
#include <vector>

namespace texture {

template <class Work> void sideBySide(int count, const Work& work) {
    std::atomic<int> next = 0;
    auto run = [&] { for (int i; (i = next++) < count;) work(i); };
    std::vector<std::thread> others;
    for (int i = 1; i < std::min({count, int(std::thread::hardware_concurrency()), 16}); ++i) others.emplace_back(run);
    run();
    for (auto& t : others) t.join();
}

// Texels of one or three values, from the top row down.
struct Plane {
    int width = 0, height = 0, values = 1;
    std::vector<float> data;
    Plane() = default;
    Plane(int w, int h, int v) : width(w), height(h), values(v), data(size_t(w)*h*v) {}
    float* at(int x, int y) { return &data[(size_t(y)*width + x)*values]; }
    const float* at(int x, int y) const { return &data[(size_t(y)*width + x)*values]; }
};

// Half as wide and high. Each texel is the mean of what it covers, also where
// a side is odd. Texels count by their weight if there is a plane of weights.
inline Plane halved(const Plane& from, const Plane* weight = nullptr) {
    Plane to(std::max(1, from.width/2), std::max(1, from.height/2), from.values);
    const double sx = double(from.width)/to.width, sy = double(from.height)/to.height;
    sideBySide(to.height, [&](int y) {
        const double top = y*sy, bottom = top + sy;
        for (int x = 0; x < to.width; ++x) {
            const double left = x*sx, right = left + sx;
            double sum[4]{}, plain[4]{}, all = 0, area = 0;
            for (int j = int(top); j < std::min(from.height, int(std::ceil(bottom - 1e-9))); ++j)
                for (int i = int(left); i < std::min(from.width, int(std::ceil(right - 1e-9))); ++i) {
                    const double part = (std::min(bottom, j + 1.) - std::max(top, double(j)))*
                                        (std::min(right, i + 1.) - std::max(left, double(i)));
                    const double counts = weight ? part*weight->at(i, j)[0] : part;
                    const float* v = from.at(i, j);
                    for (int k = 0; k < from.values; ++k) { sum[k] += counts*v[k]; plain[k] += part*v[k]; }
                    all += counts;
                    area += part;
                }
            for (int k = 0; k < from.values; ++k) to.at(x, y)[k] = float(all > 1e-6 ? sum[k]/all : plain[k]/area);
        }
    });
    return to;
}

// All mip levels of an image, down to a single texel.
inline std::vector<Plane> levels(Plane first, Plane weight = {}) {
    std::vector<Plane> all{std::move(first)};
    while (all.back().width > 1 || all.back().height > 1) {
        const bool weighted = weight.width == all.back().width && weight.height == all.back().height;
        all.push_back(halved(all.back(), weighted ? &weight : nullptr));
        if (weighted) weight = halved(weight);
    }
    return all;
}

inline float toSRGB(float c) {
    c = std::clamp(c, 0.f, 1.f);
    return c <= .0031308f ? 12.92f*c : 1.055f*std::pow(c, 1/2.4f) - .055f;
}
inline float fromSRGB(float c) { return c <= .04045f ? c/12.92f : std::pow((c + .055f)/1.055f, 2.4f); }

using Block = std::array<uint8_t, 16>;

struct Bits {
    Block bytes{};
    int at = 0;
    void put(uint32_t value, int count) {
        for (int i = 0; i < count; ++i, ++at) bytes[at/8] |= uint8_t((value >> i & 1) << at%8);
    }
};

// The straight line that 16 colors lie closest to, by its two ends.
struct Line { std::array<float, 3> from{}, to{}; };
inline Line lineThrough(const float (*texel)[3]) {
    float mean[3]{}, spread[3][3]{};
    for (int i = 0; i < 16; ++i) for (int k = 0; k < 3; ++k) mean[k] += texel[i][k]/16;
    for (int i = 0; i < 16; ++i) for (int a = 0; a < 3; ++a) for (int b = 0; b < 3; ++b)
        spread[a][b] += (texel[i][a] - mean[a])*(texel[i][b] - mean[b]);
    // Start on the widest axis, so that the way cannot be at right angles to it.
    int widest = 0;
    for (int k = 1; k < 3; ++k) if (spread[k][k] > spread[widest][widest]) widest = k;
    float way[3] = {spread[widest][0], spread[widest][1], spread[widest][2]};
    for (int round = 0; round < 8; ++round) {
        float next[3]{};
        for (int a = 0; a < 3; ++a) for (int b = 0; b < 3; ++b) next[a] += spread[a][b]*way[b];
        const float size = std::sqrt(next[0]*next[0] + next[1]*next[1] + next[2]*next[2]);
        if (size < 1e-20f) break;
        for (int k = 0; k < 3; ++k) way[k] = next[k]/size;
    }
    const float size = std::sqrt(way[0]*way[0] + way[1]*way[1] + way[2]*way[2]);
    Line line;
    float low = 0, high = 0;
    if (size > 1e-12f) {
        for (float& w : way) w /= size;
        for (int i = 0; i < 16; ++i) {
            float along = 0;
            for (int k = 0; k < 3; ++k) along += (texel[i][k] - mean[k])*way[k];
            low = std::min(low, along);
            high = std::max(high, along);
        }
    }
    for (int k = 0; k < 3; ++k) { line.from[k] = mean[k] + low*way[k]; line.to[k] = mean[k] + high*way[k]; }
    return line;
}

inline constexpr int steps16[16] = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};

// The step along a line that each texel comes closest to, and how far off all are.
inline float pickSteps(const float (*texel)[3], const float* from, const float* to, int* step) {
    float way[3], square = 0, off = 0;
    for (int k = 0; k < 3; ++k) { way[k] = to[k] - from[k]; square += way[k]*way[k]; }
    for (int i = 0; i < 16; ++i) {
        float along = 0;
        for (int k = 0; k < 3; ++k) along += (texel[i][k] - from[k])*way[k];
        along = square > 0 ? std::clamp(along/square, 0.f, 1.f) : 0;
        int best = std::clamp(int(along*15 + .5f), 0, 15);
        for (int near : {best - 1, best + 1})
            if (near >= 0 && near < 16 && std::abs(steps16[near]/64.f - along) < std::abs(steps16[best]/64.f - along)) best = near;
        step[i] = best;
        for (int k = 0; k < 3; ++k) {
            const float d = from[k] + way[k]*(steps16[best]/64.f) - texel[i][k];
            off += d*d;
        }
    }
    return off;
}

// The ends that fit best once each texel has its step.
inline bool refit(const float (*texel)[3], const int* step, Line& line) {
    float aa = 0, ab = 0, bb = 0, a[3]{}, b[3]{};
    for (int i = 0; i < 16; ++i) {
        const float t = steps16[step[i]]/64.f, s = 1 - t;
        aa += s*s; ab += s*t; bb += t*t;
        for (int k = 0; k < 3; ++k) { a[k] += s*texel[i][k]; b[k] += t*texel[i][k]; }
    }
    const float det = aa*bb - ab*ab;
    if (det < 1e-3f) return false;
    for (int k = 0; k < 3; ++k) { line.from[k] = (bb*a[k] - ab*b[k])/det; line.to[k] = (aa*b[k] - ab*a[k])/det; }
    return true;
}

// The first step is written without its top bit, so it has to be below 8.
inline void putSteps(Bits& bits, const int* step, bool turn) {
    for (int i = 0; i < 16; ++i) bits.put(uint32_t(turn ? 15 - step[i] : step[i]), i ? 4 : 3);
}

// BC7 in its mode 6: one line of 16 colors. Values are 0 to 255.
inline Block colorBlock(const float (*texel)[3]) {
    Line line = lineThrough(texel);
    int best[2][3]{}, low[2]{}, steps[16]{};
    float least = 1e30f;
    for (int round = 0; round < 2; ++round) {
        // Seven bits for each value, and one more that all values of an end share.
        for (int shared = 0; shared < 4; ++shared) {
            int ends[2][3], step[16];
            float full[2][3];
            for (int e = 0; e < 2; ++e) for (int k = 0; k < 3; ++k) {
                const int bit = shared >> e & 1;
                ends[e][k] = std::clamp(int(std::lround(((e ? line.to : line.from)[k] - bit)/2)), 0, 127);
                full[e][k] = float(2*ends[e][k] + bit);
            }
            const float off = pickSteps(texel, full[0], full[1], step);
            if (off < least) {
                least = off;
                std::memcpy(best, ends, sizeof(best));
                std::memcpy(steps, step, sizeof(steps));
                low[0] = shared & 1; low[1] = shared >> 1;
            }
        }
        if (round || !refit(texel, steps, line)) break;
    }
    const bool turn = steps[0] > 7;
    if (turn) { std::swap(best[0], best[1]); std::swap(low[0], low[1]); }
    Bits bits;
    bits.put(64, 7);
    for (int k = 0; k < 3; ++k) for (int e = 0; e < 2; ++e) bits.put(uint32_t(best[e][k]), 7);
    bits.put(127, 7); bits.put(127, 7); // opaque
    bits.put(uint32_t(low[0]), 1); bits.put(uint32_t(low[1]), 1);
    putSteps(bits, steps, turn);
    return bits.bytes;
}

// BC4: eight steps between two values from 0 to 255.
inline void valueBlock(const float* texel, uint8_t* out) {
    const auto [low, high] = std::minmax_element(texel, texel + 16);
    const int a = std::clamp(int(std::lround(*high)), 0, 255), b = std::clamp(int(std::lround(*low)), 0, 255);
    out[0] = uint8_t(a);
    out[1] = uint8_t(b);
    uint64_t codes = 0;
    if (a > b)
        for (int i = 0; i < 16; ++i) {
            const int step = std::clamp(int((a - texel[i])/(a - b)*7 + .5f), 0, 7);
            codes |= uint64_t(step == 0 ? 0 : step == 7 ? 1 : step + 1) << 3*i;
        }
    for (int i = 0; i < 6; ++i) out[2 + i] = uint8_t(codes >> 8*i);
}

enum class Kind { Color, Value, Plain, Value16 }; // BC7, BC4, RGBA8 or R16
inline int blockBytes(Kind kind) { return kind == Kind::Value ? 8 : 16; }

// All blocks of one level. Colors arrive in linear light and leave as sRGB.
inline std::vector<uint8_t> compressed(const Plane& plane, Kind kind) {
    if (kind == Kind::Value16) {
        // R16_UNORM is uncompressed. Pad only the end of the level so
        // the next staging copy still starts on a four-byte boundary.
        std::vector<uint8_t> out((plane.data.size()*2 + 3) & ~size_t(3));
        for (size_t i = 0; i < plane.data.size(); ++i) {
            const auto value = uint16_t(std::lround(std::clamp(plane.data[i], 0.f, 1.f)*65535));
            std::memcpy(out.data() + 2*i, &value, sizeof(value));
        }
        return out;
    }
    const int across = (plane.width + 3)/4, down = (plane.height + 3)/4, size = blockBytes(kind);
    std::vector<uint8_t> out(size_t(across)*down*size);
    sideBySide(down, [&](int by) {
        for (int bx = 0; bx < across; ++bx) {
            float texel[16][3]{}, single[16]{};
            for (int i = 0; i < 16; ++i) {
                const float* v = plane.at(std::min(4*bx + i%4, plane.width - 1), std::min(4*by + i/4, plane.height - 1));
                if (kind == Kind::Value) single[i] = 255*v[0];
                else for (int k = 0; k < 3; ++k) texel[i][k] = 255*toSRGB(v[k]);
            }
            uint8_t* to = &out[(size_t(by)*across + bx)*size];
            if (kind == Kind::Color) std::memcpy(to, colorBlock(texel).data(), 16);
            else valueBlock(single, to);
        }
    });
    return out;
}

// An image with all its levels, ready to send.
struct Compressed {
    Kind kind = Kind::Color;
    int width = 1, height = 1;
    std::vector<std::vector<uint8_t>> level;
    size_t bytes() const { size_t sum = 0; for (const auto& l : level) sum += l.size(); return sum; }
};
inline Compressed compress(const std::vector<Plane>& planes, Kind kind) {
    Compressed out{kind, planes[0].width, planes[0].height, {}};
    for (const auto& p : planes) out.level.push_back(compressed(p, kind));
    return out;
}

// Decode RGBA8 into one linear channel before averaging across byte carries.
inline Compressed sheetMap(int width, int height, const uint8_t* rgba, size_t stride, bool depth16) {
    Plane scalar(width, height, 1);
    for (int y = 0; y < height; ++y) {
        const auto* row = rgba + y*stride;
        for (int x = 0; x < width; ++x)
            *scalar.at(x,y) = depth16 ? (256*row[4*x] + row[4*x+1])/65535.f : row[4*x]/255.f;
    }
    return compress(levels(std::move(scalar)), depth16 ? Kind::Value16 : Kind::Value);
}

} // namespace texture
