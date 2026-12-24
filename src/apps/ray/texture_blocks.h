#pragma once

// Texture images as the graphics card reads them: smaller copies for distance,
// and blocks of 4 x 4 texels in 8 or 16 bytes.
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

// Texels of one to four values, from the top row down.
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

// The image and all smaller copies, down to a single texel.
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
struct Line { std::array<float, 4> from{}, to{}; };
inline Line lineThrough(const float (*texel)[4]) {
    float mean[4]{}, spread[4][4]{};
    for (int i = 0; i < 16; ++i) for (int k = 0; k < 4; ++k) mean[k] += texel[i][k]/16;
    for (int i = 0; i < 16; ++i) for (int a = 0; a < 4; ++a) for (int b = 0; b < 4; ++b)
        spread[a][b] += (texel[i][a] - mean[a])*(texel[i][b] - mean[b]);
    // Start on the widest axis, so that the way cannot be at right angles to it.
    int widest = 0;
    for (int k = 1; k < 4; ++k) if (spread[k][k] > spread[widest][widest]) widest = k;
    float way[4] = {spread[widest][0], spread[widest][1], spread[widest][2], spread[widest][3]};
    for (int round = 0; round < 8; ++round) {
        float next[4]{};
        for (int a = 0; a < 4; ++a) for (int b = 0; b < 4; ++b) next[a] += spread[a][b]*way[b];
        const float size = std::sqrt(next[0]*next[0] + next[1]*next[1] + next[2]*next[2] + next[3]*next[3]);
        if (size < 1e-20f) break;
        for (int k = 0; k < 4; ++k) way[k] = next[k]/size;
    }
    const float size = std::sqrt(way[0]*way[0] + way[1]*way[1] + way[2]*way[2] + way[3]*way[3]);
    Line line;
    float low = 0, high = 0;
    if (size > 1e-12f) {
        for (float& w : way) w /= size;
        for (int i = 0; i < 16; ++i) {
            float along = 0;
            for (int k = 0; k < 4; ++k) along += (texel[i][k] - mean[k])*way[k];
            low = std::min(low, along);
            high = std::max(high, along);
        }
    }
    for (int k = 0; k < 4; ++k) { line.from[k] = mean[k] + low*way[k]; line.to[k] = mean[k] + high*way[k]; }
    return line;
}

inline constexpr int steps16[16] = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};

// The step along a line that each texel comes closest to, and how far off all are.
inline float pickSteps(const float (*texel)[4], const float* from, const float* to, int* step) {
    float way[4], square = 0, off = 0;
    for (int k = 0; k < 4; ++k) { way[k] = to[k] - from[k]; square += way[k]*way[k]; }
    for (int i = 0; i < 16; ++i) {
        float along = 0;
        for (int k = 0; k < 4; ++k) along += (texel[i][k] - from[k])*way[k];
        along = square > 0 ? std::clamp(along/square, 0.f, 1.f) : 0;
        int best = std::clamp(int(along*15 + .5f), 0, 15);
        for (int near : {best - 1, best + 1})
            if (near >= 0 && near < 16 && std::abs(steps16[near]/64.f - along) < std::abs(steps16[best]/64.f - along)) best = near;
        step[i] = best;
        for (int k = 0; k < 4; ++k) {
            const float d = from[k] + way[k]*(steps16[best]/64.f) - texel[i][k];
            off += d*d;
        }
    }
    return off;
}

// The ends that fit best once each texel has its step.
inline bool refit(const float (*texel)[4], const int* step, Line& line) {
    float aa = 0, ab = 0, bb = 0, a[4]{}, b[4]{};
    for (int i = 0; i < 16; ++i) {
        const float t = steps16[step[i]]/64.f, s = 1 - t;
        aa += s*s; ab += s*t; bb += t*t;
        for (int k = 0; k < 4; ++k) { a[k] += s*texel[i][k]; b[k] += t*texel[i][k]; }
    }
    const float det = aa*bb - ab*ab;
    if (det < 1e-3f) return false;
    for (int k = 0; k < 4; ++k) { line.from[k] = (bb*a[k] - ab*b[k])/det; line.to[k] = (aa*b[k] - ab*a[k])/det; }
    return true;
}

// The first step is written without its top bit, so it has to be below 8.
inline void putSteps(Bits& bits, const int* step, bool turn) {
    for (int i = 0; i < 16; ++i) bits.put(uint32_t(turn ? 15 - step[i] : step[i]), i ? 4 : 3);
}

// BC7 in its mode 6: one line of 16 colors with an alpha. Values are 0 to 255.
inline Block colorBlock(const float (*texel)[4]) {
    Line line = lineThrough(texel);
    int best[2][4]{}, low[2]{}, steps[16]{};
    float least = 1e30f;
    for (int round = 0; round < 2; ++round) {
        // Seven bits for each value, and one more that all values of an end share.
        for (int shared = 0; shared < 4; ++shared) {
            int ends[2][4], step[16];
            float full[2][4];
            for (int e = 0; e < 2; ++e) for (int k = 0; k < 4; ++k) {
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
    for (int k = 0; k < 4; ++k) for (int e = 0; e < 2; ++e) bits.put(uint32_t(best[e][k]), 7);
    bits.put(uint32_t(low[0]), 1); bits.put(uint32_t(low[1]), 1);
    putSteps(bits, steps, turn);
    return bits.bytes;
}

// BC4: eight steps between two values, here -127 to 127 or 0 to 255.
inline void valueBlock(const float* texel, bool negative, uint8_t* out) {
    const auto [low, high] = std::minmax_element(texel, texel + 16);
    const int least = negative ? -127 : 0, most = negative ? 127 : 255;
    const int a = std::clamp(int(std::lround(*high)), least, most), b = std::clamp(int(std::lround(*low)), least, most);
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

// Normal holds two values from -1 to 1, Pair two and Value one from 0 to 1.
// Pieces and Palette stay as they are: two bytes a texel, and four.
enum class Kind { Color, Normal, Pair, Value, Pieces, Palette };
inline int blockBytes(Kind kind) { return kind == Kind::Value ? 8 : 16; }

// All blocks of one level. Colors arrive in linear light and leave as sRGB.
inline std::vector<uint8_t> compressed(const Plane& plane, Kind kind) {
    const int across = (plane.width + 3)/4, down = (plane.height + 3)/4, size = blockBytes(kind);
    std::vector<uint8_t> out(size_t(across)*down*size);
    sideBySide(down, [&](int by) {
        for (int bx = 0; bx < across; ++bx) {
            float texel[16][4]{}, single[2][16]{};
            for (auto& t : texel) t[3] = 255; // opaque
            for (int i = 0; i < 16; ++i) {
                const float* v = plane.at(std::min(4*bx + i%4, plane.width - 1), std::min(4*by + i/4, plane.height - 1));
                for (int k = 0; k < plane.values; ++k) {
                    texel[i][k] = kind == Kind::Color ? 255*(k < 3 ? toSRGB(v[k]) : v[k]) : v[k];
                    if (k < 2) single[k][i] = v[k]*(kind == Kind::Normal ? 127 : 255);
                }
            }
            uint8_t* to = &out[(size_t(by)*across + bx)*size];
            if (kind == Kind::Color) std::memcpy(to, colorBlock(texel).data(), 16);
            else {
                valueBlock(single[0], kind == Kind::Normal, to);
                if (kind != Kind::Value) valueBlock(single[1], kind == Kind::Normal, to + 8);
            }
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

// What the light needs to know of a relief: the part of the unit normal that
// lies in the wall, x to the right and y up, and the squares of x, of y and of
// (x + y)/sqrt(2). Their means in the smaller copies tell how far the normals
// spread there. Heights go from 0 to 1 over the depth, and the picture
// repeats. See shaders/includes/relief.glsl.
struct Relief { Plane normal, squares, diagonal; };
inline Relief relief(const Plane& height, float depth, float repeat) {
    const int w = height.width, h = height.height;
    Relief out{{w, h, 2}, {w, h, 2}, {w, h, 1}};
    const float across = depth*w/(2*repeat), up = depth*h/(2*repeat);
    sideBySide(h, [&](int y) {
        for (int x = 0; x < w; ++x) {
            const float sx = (*height.at((x + 1)%w, y) - *height.at((x + w - 1)%w, y))*across;
            const float sy = (*height.at(x, (y + h - 1)%h) - *height.at(x, (y + 1)%h))*up;
            const float level = 1/std::sqrt(1 + sx*sx + sy*sy), nx = -sx*level, ny = -sy*level;
            out.normal.at(x, y)[0] = nx;
            out.normal.at(x, y)[1] = ny;
            out.squares.at(x, y)[0] = nx*nx;
            out.squares.at(x, y)[1] = ny*ny;
            *out.diagonal.at(x, y) = .5f*(nx + ny)*(nx + ny);
        }
    });
    return out;
}

// How much of the light from all around reaches each place of a relief, against
// a flat wall. Along a way the relief hides all below its horizon, and the mean
// of the squared cosine of that is what a matte surface counts. Heights go from
// 0 to 1 over the depth, and the picture repeats.
inline Plane openness(const Plane& height, float depth, float repeat) {
    const int w = height.width, h = height.height;
    Plane out(w, h, 1);
    const float texel = repeat/w;
    // Joints are up to 2 cm wide. What is further away hides little.
    const int most = std::clamp(int(.03f/texel), 2, 40);
    sideBySide(h, [&](int y) {
        for (int x = 0; x < w; ++x) {
            const float here = *height.at(x, y);
            float sum = 0;
            for (int way = 0; way < 8; ++way) {
                const float c = std::cos(way*float(M_PI)/4), s = std::sin(way*float(M_PI)/4);
                float rise = 0;
                for (int r = 1; r <= most; r += 1 + r/9) {
                    const int i = x + int(std::lround(r*c)), j = y + int(std::lround(r*s));
                    rise = std::max(rise, (*height.at((i + w)%w, (j + h)%h) - here)*depth/(r*texel));
                }
                sum += 1/(1 + rise*rise);
            }
            *out.at(x, y) = sum/8;
        }
    });
    return out;
}

// Two maps of one value each, side by side in one picture.
inline Plane paired(const Plane& a, const Plane& b) {
    Plane out(a.width, a.height, 2);
    for (size_t i = 0; i < a.data.size(); ++i) { out.data[2*i] = a.data[i]; out.data[2*i + 1] = b.data[i]; }
    return out;
}

// The pieces of a picture that repeats, such as stones in a wall, by a map of
// their numbers, 0 for the joints. A piece may cross the edge of the picture.
// So each texel also knows on which side of the edge the middle of its piece
// lies, and both halves of a stone can choose the same color.
struct Pieces {
    Compressed map;       // the number, and (1 + side across) + 3 (1 + side down)
    int count = 0;
    float bed = -1;       // a joint that runs all the way across, down from the top, or -1
    float size = 1;       // of a piece, against the picture
};
inline Pieces pieces(const std::vector<uint8_t>& number, int w, int h, int most = 1024) {
    Pieces out;
    std::array<double, 256> x{}, y{};
    std::array<int, 256> n{}, x0{}, y0{};
    const auto near = [](int d, int size) { return d > size/2 ? d - size : d < -size/2 ? d + size : d; };
    int widest = 0;
    for (int j = 0; j < h; ++j) {
        int joint = 0;
        for (int i = 0; i < w; ++i) {
            const int id = number[size_t(j)*w + i];
            if (!id) { ++joint; continue; }
            if (!n[id]++) { x0[id] = i; y0[id] = j; }
            x[id] += near(i - x0[id], w);
            y[id] += near(j - y0[id], h);
        }
        if (joint > widest) { widest = joint; out.bed = (j + .5f)/h; }
    }
    if (widest < w*7/10) out.bed = -1;
    std::array<double, 256> u{}, v{};
    for (int id = 1; id < 256; ++id) if (n[id]) {
        ++out.count;
        u[id] = (x0[id] + x[id]/n[id] + .5)/w; u[id] -= std::floor(u[id]);
        v[id] = (y0[id] + y[id]/n[id] + .5)/h; v[id] -= std::floor(v[id]);
    }
    if (out.count) out.size = 1/std::sqrt(float(out.count));
    // Half as fine is enough, since a joint is wider than two texels.
    const int step = std::max(1, (std::max(w, h) + most - 1)/most);
    out.map = {Kind::Pieces, w/step, h/step, {std::vector<uint8_t>(size_t(w/step)*(h/step)*2)}};
    for (int j = 0; j < h/step; ++j) for (int i = 0; i < w/step; ++i) {
        const int sx = i*step + step/2, sy = j*step + step/2, id = number[size_t(sy)*w + sx];
        uint8_t* to = &out.map.level[0][(size_t(j)*(w/step) + i)*2];
        to[0] = uint8_t(id);
        const int across = int(std::floor((sx + .5)/w - u[id] + .5)), down = int(std::floor((sy + .5)/h - v[id] + .5));
        to[1] = uint8_t(id ? 1 + across + 3*(1 + down) : 4);
    }
    return out;
}

// Colors to choose from, as factors with a mean of exactly one. 128 stands for one.
inline Compressed palette(std::vector<std::array<float, 3>> colors) {
    std::array<double, 3> mean{};
    for (const auto& c : colors) for (int k = 0; k < 3; ++k) mean[k] += c[k]/colors.size();
    Compressed out{Kind::Palette, int(colors.size()), 1, {std::vector<uint8_t>(colors.size()*4, 255)}};
    for (size_t i = 0; i < colors.size(); ++i) for (int k = 0; k < 3; ++k)
        out.level[0][4*i + k] = uint8_t(std::clamp(std::lround(128*colors[i][k]/mean[k]), 0l, 255l));
    return out;
}

} // namespace texture
