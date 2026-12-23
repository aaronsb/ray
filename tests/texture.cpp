// Textures without a graphics card: the compressed blocks, the smaller copies,
// and the piece of a wall that a pixel sees, against many rays.
#include "../src/apps/ray/texture_blocks.h"
#include "glsl.h"
#include <cstdio>
#include <cstdlib>
#include <random>

using namespace texture;
using glsl::vec3;

static void require(bool ok, const char* what) {
    if (ok) return;
    std::fprintf(stderr, "failed: %s\n", what);
    std::exit(1);
}

// Blocks as the Vulkan data formats define them.
struct Reader {
    const uint8_t* bytes;
    int at = 0;
    int get(int count) {
        int value = 0;
        for (int i = 0; i < count; ++i, ++at) value |= (bytes[at/8] >> at%8 & 1) << i;
        return value;
    }
};
static int between(int a, int b, int step) { return (a*(64 - steps16[step]) + b*steps16[step] + 32) >> 6; }

static void readColor(const uint8_t* block, float (*out)[3]) {
    Reader in{block};
    require(in.get(7) == 64, "BC7 mode");
    int end[2][4], low[2];
    for (int k = 0; k < 4; ++k) for (int e = 0; e < 2; ++e) end[e][k] = in.get(7);
    for (int& l : low) l = in.get(1);
    for (int i = 0; i < 16; ++i) {
        const int step = in.get(i ? 4 : 3);
        for (int k = 0; k < 3; ++k) out[i][k] = fromSRGB(between(2*end[0][k] + low[0], 2*end[1][k] + low[1], step)/255.f);
        require(2*end[0][3] + low[0] >= 254 && 2*end[1][3] + low[1] >= 254, "BC7 is opaque");
    }
}

static void readValue(const uint8_t* block, bool negative, float (*out)[3], int k) {
    const float a = negative ? float(std::max(-127, int(int8_t(block[0])))) : block[0], b = negative ? float(std::max(-127, int(int8_t(block[1])))) : block[1];
    Reader in{block, 16};
    for (int i = 0; i < 16; ++i) {
        const int c = in.get(3);
        const float v = c == 0 ? a : c == 1 ? b : a > b ? ((8 - c)*a + (c - 1)*b)/7 : c < 6 ? ((6 - c)*a + (c - 1)*b)/5 : c == 6 ? (negative ? -127.f : 0.f) : (negative ? 127.f : 255.f);
        out[i][k] = v/(negative ? 127 : 255);
    }
}

static std::vector<Plane> decoded(const Compressed& image) {
    std::vector<Plane> all;
    for (size_t l = 0; l < image.level.size(); ++l) {
        Plane p(std::max(1, image.width >> l), std::max(1, image.height >> l), image.kind == Kind::Value ? 1 : image.kind == Kind::Color ? 3 : 2);
        const int across = (p.width + 3)/4;
        require(image.level[l].size() == size_t(across)*((p.height + 3)/4)*blockBytes(image.kind), "bytes of a level");
        for (int by = 0; by < (p.height + 3)/4; ++by) for (int bx = 0; bx < across; ++bx) {
            const uint8_t* block = &image.level[l][size_t(by*across + bx)*blockBytes(image.kind)];
            float texel[16][3]{};
            if (image.kind == Kind::Color) readColor(block, texel);
            else {
                readValue(block, image.kind == Kind::Normal, texel, 0);
                if (image.kind != Kind::Value) readValue(block + 8, image.kind == Kind::Normal, texel, 1);
            }
            for (int i = 0; i < 16; ++i) if (4*bx + i%4 < p.width && 4*by + i/4 < p.height)
                std::memcpy(p.at(4*bx + i%4, 4*by + i/4), texel[i], sizeof(float)*p.values);
        }
        all.push_back(std::move(p));
    }
    return all;
}

static double rms(const Plane& a, const Plane& b) {
    double sum = 0;
    for (size_t i = 0; i < a.data.size(); ++i) sum += (a.data[i] - b.data[i])*(a.data[i] - b.data[i]);
    return std::sqrt(sum/a.data.size());
}
static double mean(const Plane& p, int k) {
    double sum = 0;
    for (size_t i = k; i < p.data.size(); i += p.values) sum += p.data[i];
    return sum*p.values/p.data.size();
}

// Courses of stone with dark joints, like the walls this is for. Heights from 0 to 1.
static Plane stones(int size, bool heights) {
    Plane p(size, size, heights ? 1 : 3);
    for (int y = 0; y < size; ++y) for (int x = 0; x < size; ++x) {
        const int courses = 5, blocks = 3, row = y*courses/size;
        const double v = double(y)*courses/size - row, u = std::fmod(double(x)*blocks/size + .37*row + 9, blocks);
        const int stone = 7*row + int(u);
        const double edge = std::min({v, 1 - v, u - std::floor(u), 1 - u + std::floor(u)}), face = std::clamp(edge/.05, 0., 1.);
        const double turn = 2*M_PI/size, grain = .5 + .2*std::sin(23*turn*x + 3*std::sin(7*turn*y)) + .2*std::sin(61*turn*y + 2*std::cos(11*turn*x)) + .1*std::sin(211*turn*(x + y));
        if (heights) *p.at(x, y) = float(face*(.6 + .25*grain + .1*std::sin(stone)));
        else for (int k = 0; k < 3; ++k)
            p.at(x, y)[k] = float(face < 1 ? .12 : (.35 + .3*grain)*(1 - .15*k)*(1 + .12*std::sin(5.*stone)));
    }
    return p;
}

static void testBlocks() {
    // Flat blocks keep their color, and masks keep every hard edge.
    for (int level = 0; level < 256; level += 5) {
        Plane flat(4, 4, 3);
        for (int i = 0; i < 16; ++i) for (int k = 0; k < 3; ++k) flat.at(i%4, i/4)[k] = fromSRGB((level + 40*k)%256/255.f);
        const auto back = decoded(compress({flat}, Kind::Color))[0];
        for (int k = 0; k < 3; ++k) require(std::abs(toSRGB(back.data[k]) - toSRGB(flat.data[k])) < 1.6f/255, "a flat color");
    }
    std::mt19937 dice(1);
    Plane mask(16, 16, 1);
    for (auto& v : mask.data) v = float(dice() & 1);
    require(rms(decoded(compress({mask}, Kind::Value))[0], mask) == 0, "a mask");
    // Pairs of values, also below zero. A flat wall stays exactly flat.
    for (Kind kind : {Kind::Normal, Kind::Pair}) {
        Plane pair(64, 64, 2);
        for (int i = 0; i < 64*64; ++i) for (int k = 0; k < 2; ++k)
            pair.at(i%64, i/64)[k] = i < 2048 ? 0.f : float(kind == Kind::Pair ? .5 + .5*std::sin(.1*i + k) : std::sin(.1*i + k));
        const auto back = decoded(compress({pair}, kind))[0];
        for (int i = 0; i < 2048; ++i) require(back.data[2*i] == 0 && back.data[2*i + 1] == 0, "a flat wall");
        require(rms(back, pair) < .05, "pairs of values");
    }
    const Plane color = stones(256, false);
    const double off = rms(decoded(compress({color}, Kind::Color))[0], color);
    std::printf("compressed color is off by %.4f\n", off);
    require(off < .012, "colors of stone");
}

static void testLevels() {
    // The mean stays, also where a side is odd.
    for (auto [w, h] : {std::pair(256, 256), {37, 11}, {1, 7}, {300, 200}}) {
        Plane p(w, h, 3);
        std::mt19937 dice(2);
        for (auto& v : p.data) v = float(dice()%1000)/1000;
        const auto all = levels(p);
        require(all.back().width == 1 && all.back().height == 1, "the last level");
        for (size_t l = 0; l < all.size(); ++l) {
            require(all[l].width == std::max(1, w >> l) && all[l].height == std::max(1, h >> l), "the size of a level");
            for (int k = 0; k < 3; ++k) require(std::abs(mean(all[l], k) - mean(p, k)) < 1e-4, "the mean of a level");
        }
    }
    // What a mask cuts away does not count.
    Plane leaf(8, 8, 3), weight(8, 8, 1);
    for (int i = 0; i < 64; ++i) {
        *weight.at(i%8, i/8) = i%3 ? 1.f : 0.f;
        for (int k = 0; k < 3; ++k) leaf.at(i%8, i/8)[k] = i%3 ? .5f : 0.f;
    }
    const auto all = levels(leaf, weight);
    for (size_t l = 1; l < all.size(); ++l) for (float v : all[l].data) require(std::abs(v - .5f) < 1e-5, "a mask in the smaller copies");
}

// The sampler: wraps around, blends four texels and two levels, and takes up
// to eight places along the longer side of what a pixel sees.
struct Sampler {
    std::vector<Plane> level;
    static double wrap(double x) { return x - std::floor(x); }
    void add(int l, double u, double v, double weight, double* out) const {
        const Plane& p = level[l];
        const double x = wrap(u)*p.width - .5, y = wrap(v)*p.height - .5;
        const int ix = int(std::floor(x)), iy = int(std::floor(y));
        for (int j = 0; j < 2; ++j) for (int i = 0; i < 2; ++i) {
            const double w = weight*(i ? x - ix : 1 - x + ix)*(j ? y - iy : 1 - y + iy);
            const float* t = p.at((ix + i + p.width)%p.width, (iy + j + p.height)%p.height);
            for (int k = 0; k < p.values; ++k) out[k] += w*t[k];
        }
    }
    std::array<double, 3> operator()(double u, double v, double ax, double ay, double bx, double by, bool nearest = false) const {
        const double w = level[0].width, h = level[0].height;
        double a = std::hypot(ax*w, ay*h), b = std::hypot(bx*w, by*h);
        if (a > b) { std::swap(a, b); std::swap(ax, bx); std::swap(ay, by); }
        const int taps = std::clamp(int(std::ceil(b/std::max(a, 1e-9))), 1, 8);
        const double lod = nearest ? 0 : std::clamp(std::log2(std::max(b/taps, 1e-9)), 0., double(level.size() - 1));
        const int l = std::min(int(lod), int(level.size()) - 2);
        std::array<double, 3> out{};
        for (int i = 0; i < taps; ++i) {
            const double along = (i + .5)/taps - .5;
            add(l, u + along*bx, v + along*by, (1 - lod + l)/taps, out.data());
            add(l + 1, u + along*bx, v + along*by, (lod - l)/taps, out.data());
        }
        return out;
    }
};

// A wall in the plane z = 0 before a camera of 997 rows with a lens of 30 mm.
struct View {
    vec3 eye, forward, right, up;
    static constexpr double pixel = .8/997;
    View(double far, double degrees, double slide) {
        const double a = degrees*M_PI/180;
        eye = vec3(slide + far*std::sin(a), 1.7, far*std::cos(a));
        forward = vec3(-std::sin(a), 0, -std::cos(a));
        right = normalize(cross(forward, vec3(0, 1, 0)));
        up = cross(right, forward);
    }
    vec3 ray(double x, double y) const { return normalize(forward + x*pixel*right + y*pixel*up); }
    vec3 hit(vec3 d) const { return eye + d*(-eye.z/d.z); }
};
constexpr double tile = 2;

static std::array<double, 3> seen(const Sampler& picture, const View& view, double x, double y, bool nearest = false) {
    const vec3 n(0, 0, 1), d = view.ray(x, y), p = view.hit(d);
    vec3 u, v, across, along;
    glsl::wallAxes(n, u, v);
    glsl::footprint(n, d, float(length(p - view.eye)*View::pixel), across, along);
    return picture(dot(p, u)/tile, -dot(p, v)/tile, dot(u, across)/tile, -dot(v, across)/tile, dot(u, along)/tile, -dot(v, along)/tile, nearest);
}

static void testFootprint() {
    const Plane color = stones(1024, false);
    const Sampler picture{decoded(compress(levels(color), Kind::Color))};
    std::mt19937 dice(3);
    std::uniform_real_distribution<double> part(-.5, .5), wide(-90, 90); // further out, a wall seen flatly ends
    for (double far : {1., 10., 50., 200., 1000.}) for (double degrees : {0., 80.}) {
        // The truth: the mean of 1,500 rays through the pixel.
        double off = 0, point = 0, drift = 0, spread = 0, jump = 0, pointJump = 0;
        const int pixels = 150;
        for (int i = 0; i < pixels; ++i) {
            const double x = wide(dice), y = wide(dice);
            // The camera then moves by a fifth of a pixel.
            const View view(far, degrees, .013*i), next(far, degrees, .013*i + .2*far*View::pixel);
            double truth = 0, later = 0;
            const int rays = 1500;
            for (int r = 0; r < rays; ++r) {
                const vec3 d = view.ray(x + part(dice), y + part(dice));
                for (const View* from : {&view, &next}) {
                    const vec3 p = from->hit(d);
                    const double u = Sampler::wrap(p.x/tile), v = Sampler::wrap(-p.y/tile);
                    (from == &view ? truth : later) += color.at(std::min(1023, int(u*1024)), std::min(1023, int(v*1024)))[0]/double(rays);
                }
            }
            const double here = seen(picture, view, x, y)[0], rough = seen(picture, view, x, y, true)[0];
            off += (here - truth)*(here - truth);
            point += (rough - truth)*(rough - truth);
            drift += here - truth;
            spread += truth*truth;
            // Flicker is the change that the truth does not make.
            jump += std::pow(seen(picture, next, x, y)[0] - here - later + truth, 2);
            pointJump += std::pow(seen(picture, next, x, y, true)[0] - rough - later + truth, 2);
        }
        for (double* v : {&off, &point, &jump, &pointJump}) *v = std::sqrt(*v/pixels);
        drift /= pixels;
        std::printf("%4.0f m at %2.0f degrees: off %.4f, one sharp texel %.4f, mean %+.4f, flicker %.4f and %.4f\n", far, degrees, off, point, drift, jump, pointJump);
        require(off < .03, "a pixel against many rays");
        require(std::abs(drift) < .012, "the brightness of a wall by distance");
        if (far >= 200) require(jump < .02 && jump < .3*pointJump, "a far wall flickers");
    }
}

static void testAxes() {
    std::mt19937 dice(4);
    std::uniform_real_distribution<double> any(-1, 1);
    for (int i = 0; i < 2000; ++i) {
        const bool leans = i%2;
        const vec3 n = normalize(vec3(any(dice), leans ? .6*any(dice) : 0, any(dice) + 1e-3));
        if (std::abs(n.y) > .98) continue; // a floor
        vec3 u, v;
        glsl::wallAxes(n, u, v);
        require(std::abs(u.y) < 1e-6, "courses are level");
        require(v.y > 0 && std::abs(dot(u, v)) < 1e-6 && std::abs(dot(u, n)) < 1e-6 && std::abs(length(u) - 1) < 1e-5, "axes of a wall");
        require(length(cross(u, v) - n) < 1e-5, "a picture is not mirrored");
    }
    // Around a tower the picture goes on at the same pace and closes.
    const float radius = 2.3f, perMeter = .5f;
    float before = 0, first = 0, pace = 0;
    for (int i = 0; i <= 360; ++i) {
        const double a = i*M_PI/180 + .01;
        const vec3 n(std::cos(a), 0, std::sin(a));
        float around, perArc;
        require(glsl::roundWall(n*radius + vec3(0, 3, 0), vec3(0, 1, 0), n, perMeter, around, perArc), "a round wall");
        if (!i) first = around;
        else {
            float step = around - before;
            step -= std::round(step);
            vec3 u, v;
            glsl::wallAxes(n, u, v);
            // One degree on, seen from outside, goes against u.
            require(std::abs(step + perArc*radius*M_PI/180) < 1e-4, "the pace around a tower");
            pace = perArc;
        }
        before = around;
    }
    require(std::abs(before - first - std::round(before - first)) < 1e-4, "a tower closes");
    require(std::abs(pace - perMeter) < .1*perMeter, "the size of stones on a tower");
    float around, perArc;
    require(!glsl::roundWall(vec3(1, 3, 0), vec3(0, 1, 0), vec3(0, 1, 0), perMeter, around, perArc), "the top of a tower");
}

int main() {
    testBlocks();
    testLevels();
    testAxes();
    testFootprint();
    std::puts("textures hold");
}
