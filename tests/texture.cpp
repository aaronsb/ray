// Textures without a graphics card: the compressed blocks, the smaller copies,
// the piece of a wall that a pixel sees, and the light on a relief that is finer
// than a pixel, against many rays.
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

static void readColor(const uint8_t* block, float (*out)[4]) {
    Reader in{block};
    require(in.get(7) == 64, "BC7 mode");
    int end[2][4], low[2];
    for (int k = 0; k < 4; ++k) for (int e = 0; e < 2; ++e) end[e][k] = in.get(7);
    for (int& l : low) l = in.get(1);
    for (int i = 0; i < 16; ++i) {
        const int step = in.get(i ? 4 : 3);
        for (int k = 0; k < 3; ++k) out[i][k] = fromSRGB(between(2*end[0][k] + low[0], 2*end[1][k] + low[1], step)/255.f);
        out[i][3] = between(2*end[0][3] + low[0], 2*end[1][3] + low[1], step)/255.f;
    }
}

static void readValue(const uint8_t* block, bool negative, float (*out)[4], int k) {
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
            float texel[16][4]{};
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

static void testOpenness() {
    // Colors keep their quality beside a fourth value, and that is kept too.
    // In a long straight groove the bottom sees what a flat place does, times
    // the width by the way to an upper edge from the middle, twice.
    const int n = 256;
    const float repeat = .25f, depth = .012f; // texels of about 1 mm
    for (int wide : {9, 17}) {
        Plane groove(n, n, 1);
        for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x) *groove.at(x, y) = std::abs(x - 100) <= wide/2 ? .5f : 1.f;
        const Plane open = openness(groove, depth, repeat);
        // The nearest texel of the edge stands half a groove and half a texel away.
        const double half = (wide/2 + 1)*repeat/n, d = .5*depth;
        // Eight ways, two of them along the groove.
        const double want = (2 + 2/(1 + std::pow(d/half, 2)) + 4/(1 + std::pow(d/(half*std::sqrt(2.)), 2)))/8;
        std::printf("a groove of %d texels lets %.3f in, for %.3f\n", wide, *open.at(100, 50), want);
        require(std::abs(*open.at(100, 50) - want) < .04, "the light in a groove");
        require(*open.at(180, 50) == 1, "the light on a flat place");
        require(*open.at(100 - wide/2, 50) < *open.at(100, 50) + 1e-4, "the light in a corner");
    }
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
    // A soft edge takes all eight steps, and each value comes back within half a step.
    Plane ramp(16, 16, 1);
    for (int i = 0; i < 256; ++i) *ramp.at(i%16, i/16) = float(i%16 + i/16)/30;
    const auto soft = decoded(compress({ramp}, Kind::Value))[0];
    for (int i = 0; i < 256; ++i) require(std::abs(soft.data[i] - ramp.data[i]) < .5/7*6/30 + 1.5/255, "a soft mask");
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
        double off = 0, point = 0, drift = 0, jump = 0, pointJump = 0, trueJump = 0;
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
            // A pixel may change as much as the truth does, and no more.
            jump += std::pow(seen(picture, next, x, y)[0] - here, 2);
            pointJump += std::pow(seen(picture, next, x, y, true)[0] - rough, 2);
            trueJump += std::pow(later - truth, 2);
        }
        for (double* v : {&off, &point, &jump, &pointJump, &trueJump}) *v = std::sqrt(*v/pixels);
        drift /= pixels;
        std::printf("%4.0f m at %2.0f degrees: off %.4f, one sharp texel %.4f, mean %+.4f, a small move changes %.4f, one texel %.4f, the truth %.4f\n", far, degrees, off, point, drift, jump, pointJump, trueJump);
        require(off < .03, "a pixel against many rays");
        require(std::abs(drift) < .012, "the brightness of a wall by distance");
        require(jump < 1.15*trueJump + .002, "a wall flickers");
    }
}

static vec3 sunAt(double height, double around) {
    const double h = height*M_PI/180, a = around*M_PI/180;
    return vec3(std::cos(h)*std::cos(a), std::cos(h)*std::sin(a), std::sin(h));
}

// The light of a window on a floor: one look at a smaller copy, as in
// panes.glsl, against 256 rays to the disk of the sun.
static void testPane() {
    // Strong colors in cells with dark lines between them, 4 m wide.
    constexpr int size = 1024;
    constexpr double wide = 4;
    Plane glass(size, size, 3);
    for (int y = 0; y < size; ++y) for (int x = 0; x < size; ++x) {
        const double dx = x - size/2, dy = y - size/2, far = std::hypot(dx, dy)/(size/2), turn = std::atan2(dy, dx)/(2*M_PI) + .5;
        const int ring = int(far*5), part = int(turn*12);
        const bool line = far > 1 || far*5 - ring < .06 || std::abs(turn*12 - part - .5) > .5 - .04/std::max(.1, far);
        for (int k = 0; k < 3; ++k) glass.at(x, y)[k] = line ? 0.f : float(.08 + .8*std::pow(.5 + .5*std::sin(1.7*ring + 2.4*part + 2.1*k), 2));
    }
    const Sampler picture{decoded(compress(levels(glass), Kind::Color))};
    // The faces of the glass, against light that goes to and fro between them.
    double before = 1;
    for (double angle : {0., 40., 60., 80., 88.}) {
        const double c = std::cos(angle*M_PI/180), f = glsl::fresnel(float(c), 1.5f);
        double inside = 1 - f, passed = 0;
        for (int i = 0; i < 200; ++i) { passed += inside*(1 - f); inside *= f*f; }
        const double share = glsl::paneShare(float(c));
        require(std::abs(share - passed/(.96/1.04)) < 1e-4 && share <= before + 1e-6, "the light that a slanted pane lets through");
        before = share;
    }
    require(std::abs(glsl::paneShare(1) - 1) < 1e-5 && before < .3, "a pane seen straight and flat");
    const double sunRadius = .27*M_PI/180;
    const vec3 sun = sunAt(50, 90), n(0, 0, 1); // 40 degrees off the window
    for (double far : {2., 8., 20., 60.}) {
        double off = 0, sum[2][3]{}, square = 0;
        const int points = 1500, rays = 256;
        for (int i = 0; i < points; ++i) {
            // Where the middle of the sun meets the window, inside its edge.
            const double r = 1.8*std::sqrt((i + .5)/points), a = 2.39996*i;
            const vec3 hit(r*std::cos(a), r*std::sin(a), 0);
            const auto at = [&](vec3 p) { return std::pair(p.x/wide + .5, .5 - p.y/wide); };
            std::array<double, 3> truth{}, here{};
            vec3 u = normalize(cross(sun, vec3(1, 0, 0))), v = cross(sun, u);
            for (int k = 0; k < rays; ++k) {
                const double s = far*std::tan(sunRadius)*std::sqrt((k + .5)/rays), b = 2.39996*k;
                vec3 p = hit + s*std::cos(b)*u + s*std::sin(b)*v;
                p = p - sun*(p.z/sun.z);
                const auto [x, y] = at(p);
                if (x < 0 || y < 0 || x >= 1 || y >= 1) continue;
                const float* t = glass.at(int(x*size), int(y*size));
                for (int c = 0; c < 3; ++c) truth[c] += t[c]/double(rays);
            }
            vec3 across, along;
            glsl::footprint(n, sun, float(far*std::tan(sunRadius)), across, along);
            const auto [x, y] = at(hit);
            for (int k = 0; k < 7; ++k) {
                float px, py;
                glsl::diskPlace(k, px, py);
                const vec3 to = px*across + py*along;
                const double w = glsl::diskWidth;
                const auto t = picture(x + to.x/wide, y - to.y/wide, w*across.x/wide, -w*across.y/wide, w*along.x/wide, -w*along.y/wide);
                for (int c = 0; c < 3; ++c) here[c] += t[c]/7;
            }
            for (int c = 0; c < 3; ++c) {
                off += std::pow(here[c] - truth[c], 2)/(3*points);
                square += truth[c]*truth[c]/(3*points);
                sum[0][c] += here[c];
                sum[1][c] += truth[c];
            }
        }
        std::printf("a window %2.0f m from its light: off %.4f of %.4f, means %.3f %.3f %.3f of the truth\n", far, std::sqrt(off), std::sqrt(square),
                    sum[0][0]/sum[1][0], sum[0][1]/sum[1][1], sum[0][2]/sum[1][2]);
        for (int c = 0; c < 3; ++c) require(std::abs(sum[0][c]/sum[1][c] - 1) < .05, "the color of a window's light");
        require(std::sqrt(off) < .12*std::sqrt(square), "the blur of a window's light");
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

static void testSpread() {
    // The mean of what is above zero, against its integral.
    for (double mean = -.6; mean < 1; mean += .05) for (double spread : {0., .001, .02, .1, .3, .6}) {
        double sum = 0, all = 0;
        for (double t = -7; t <= 7; t += .002) {
            const double w = std::exp(-.5*t*t);
            sum += w*std::max(0., mean + t*spread);
            all += w;
        }
        require(std::abs(glsl::aboveZero(float(mean), float(spread)) - sum/all) < 3e-4, "the light on spread facets");
    }
}

// A wall with the relief of the stones, and what the card knows of it.
struct Wall {
    static constexpr float depth = .012f;
    static constexpr int size = 1024;
    Plane height = stones(size, true);
    std::vector<Plane> fineNormal, fineSquares, fineRest;
    Sampler normal, squares, rest;
    glsl::Relief all;
    vec3 n{0, 0, 1}, u, v;
    Wall() {
        Relief r = relief(height, depth, float(tile));
        Plane rough(size, size, 1);
        for (size_t i = 0; i < rough.data.size(); ++i) rough.data[i] = .75f;
        fineNormal = levels(r.normal);
        fineSquares = levels(r.squares);
        fineRest = levels(paired(r.diagonal, rough));
        normal.level = decoded(compress(fineNormal, Kind::Normal));
        squares.level = decoded(compress(fineSquares, Kind::Pair));
        rest.level = decoded(compress(fineRest, Kind::Pair));
        const auto &a = fineNormal.back().data, &b = fineSquares.back().data;
        all = glsl::readRelief(a[0], a[1], vec3(b[0], b[1], fineRest.back().data[0]));
        glsl::wallAxes(n, u, v);
    }
    // As wearSet() in texture_set.glsl.
    glsl::Relief at(double x, double y, vec3 squaresAt, double rough) const {
        glsl::Relief r = glsl::readRelief(float(x), float(y), squaresAt);
        r.normal = r.normal.x*u + r.normal.y*v + r.normal.z*n;
        r.allNormal = all.normal.x*u + all.normal.y*v + all.normal.z*n;
        r.allSpread = all.spread;
        r.u = u;
        r.v = v;
        r.roughness = float(rough);
        return r;
    }
    glsl::Relief seenBy(const View& view, double x, double y) const {
        const auto a = seen(normal, view, x, y), b = seen(squares, view, x, y), c = seen(rest, view, x, y);
        return at(a[0], a[1], vec3(b[0], b[1], c[0]), c[1]);
    }
    glsl::Relief sharp(double px, double py) const { // the one texel at a place of the wall
        const int x = std::min(size - 1, int(Sampler::wrap(px/tile)*size)), y = std::min(size - 1, int(Sampler::wrap(-py/tile)*size));
        const float *a = fineNormal[0].at(x, y), *b = fineSquares[0].at(x, y), *c = fineRest[0].at(x, y);
        return at(a[0], a[1], vec3(b[0], b[1], c[0]), c[1]);
    }
    // Whether the relief lets the light to a texel. The light comes along l.
    bool open(int x, int y, vec3 l) const {
        const double flat = std::hypot(l.x, l.y), step = tile/size, rise = l.z/flat*step/depth;
        const double from = *height.at(x, y);
        for (int i = 1; from + i*rise < 1; ++i) {
            const int sx = int(std::floor(x + .5 + i*l.x/flat)), sy = int(std::floor(y + .5 - i*l.y/flat));
            if (*height.at((sx%size + size)%size, (sy%size + size)%size) > from + (i + .5)*rise) return false;
        }
        return true;
    }
};

static void testRelief(const Wall& wall) {
    // Bumps to the right of a ridge look to the right, and those above it up.
    Plane ridge(32, 32, 1);
    for (int y = 0; y < 32; ++y) for (int x = 0; x < 32; ++x) *ridge.at(x, y) = float(std::max(0, 8 - std::max(std::abs(x - 16), std::abs(y - 16))))/8;
    const Relief r = relief(ridge, .1f, 2);
    require(r.normal.at(20, 16)[0] > .1 && r.normal.at(12, 16)[0] < -.1 && r.normal.at(16, 12)[1] > .1 && r.normal.at(16, 20)[1] < -.1, "the way a relief faces");
    require(std::abs(r.normal.at(20, 16)[0] - .2/std::sqrt(1.04)) < 1e-4, "the slope of a relief"); // 1/8 of .1 m on 2/32 m

    // The brightness of the whole wall, from every copy, against facets that
    // shade each other.
    for (double height : {3., 8., 20., 60.}) for (double around : {0., 50., 90.}) {
        const vec3 sun = sunAt(height, around);
        double truth = 0, bumps = 0;
        int count = 0;
        for (int y = 1; y < Wall::size; y += 5) for (int x = 0; x < Wall::size; x += 5, ++count) {
            const float *a = wall.fineNormal[0].at(x, y), *b = wall.fineSquares[0].at(x, y);
            const double lit = glsl::max(0., a[0]*sun.x + a[1]*sun.y + std::sqrt(std::max(0.f, 1 - b[0] - b[1]))*sun.z);
            bumps += lit;
            if (lit > 0 && wall.open(x, y, sun)) truth += lit;
        }
        truth /= count;
        bumps /= count;
        double least = 1, most = 0;
        for (size_t l = 0; l < wall.normal.level.size(); ++l) {
            double sum = 0;
            const Plane &a = wall.normal.level[l], &b = wall.squares.level[l], &c = wall.rest.level[l];
            for (int y = 0; y < a.height; ++y) for (int x = 0; x < a.width; ++x)
                sum += sun.z*glsl::reliefGain(wall.at(a.at(x, y)[0], a.at(x, y)[1], vec3(b.at(x, y)[0], b.at(x, y)[1], c.at(x, y)[0]), .75), wall.n, sun);
            sum /= double(a.width)*a.height;
            least = std::min(least, sum);
            most = std::max(most, sum);
        }
        std::printf("sun at %2.0f, %2.0f degrees: flat %.4f, traced %.4f, bumps without shade %.4f, copies %.4f to %.4f\n", height, around, sun.z, truth, bumps, least, most);
        require(most <= 1.05*sun.z, "a relief takes no more light than there is");
        require(std::abs(least/truth - 1) < (height < 5 ? .2 : .08) && std::abs(most/truth - 1) < (height < 5 ? .2 : .08), "the brightness of a relief");
        require(most/least < (height < 5 ? 1.25 : 1.03), "the brightness of a relief by distance");
    }

    // One pixel against 6,000 rays that each see a single facet.
    std::mt19937 dice(5);
    std::uniform_real_distribution<double> part(-.5, .5), wide(-90, 90);
    for (double far : {1., 10., 50., 200.}) for (double degrees : {0., 80.}) {
        // The second sun stands where the wall sends it to the eye.
        const vec3 sun = sunAt(8, 20), across = sunAt(degrees ? 14 : 80, 178);
        double off = 0, flat = 0, jump = 0, sharpJump = 0, trueJump = 0, drift = 0, glint = 0, glintTruth = 0, glintOff = 0, glintSquares = 0;
        const int pixels = 120, rays = 6000;
        for (int i = 0; i < pixels; ++i) {
            const double x = wide(dice), y = wide(dice);
            const View view(far, degrees, .017*i), next(far, degrees, .017*i + .2*far*View::pixel);
            double truth = 0, later = 0, shine = 0;
            for (int k = 0; k < rays; ++k) {
                const vec3 d = view.ray(x + part(dice), y + part(dice));
                const vec3 p = view.hit(d), q = next.hit(d);
                const auto facet = wall.sharp(p.x, p.y);
                truth += glsl::reliefGain(facet, wall.n, sun)/rays;
                later += glsl::reliefGain(wall.sharp(q.x, q.y), wall.n, sun)/rays;
                shine += glsl::glintRelief(facet, wall.n, across, -d)/rays;
            }
            const vec3 d = view.ray(x, y);
            const auto here = wall.seenBy(view, x, y), then = wall.seenBy(next, x, y);
            const double gain = glsl::reliefGain(here, wall.n, sun), after = glsl::reliefGain(then, wall.n, sun);
            const vec3 p = view.hit(d), q = next.hit(d);
            off += std::pow(gain - truth, 2)/pixels;
            flat += std::pow(1 - truth, 2)/pixels;
            drift += (gain - truth)/pixels;
            jump += std::pow(after - gain, 2)/pixels;
            trueJump += std::pow(later - truth, 2)/pixels;
            sharpJump += std::pow(glsl::reliefGain(wall.sharp(q.x, q.y), wall.n, sun) - glsl::reliefGain(wall.sharp(p.x, p.y), wall.n, sun), 2)/pixels;
            const double shown = glsl::glintRelief(here, wall.n, across, -d);
            glint += shown/pixels;
            glintTruth += shine/pixels;
            glintOff += std::pow(shown - shine, 2)/pixels;
            glintSquares += shine*shine/pixels;
        }
        for (double* value : {&off, &flat, &jump, &sharpJump, &trueJump}) *value = std::sqrt(*value);
        std::printf("%4.0f m at %2.0f degrees: gain off by %.3f (a flat wall %.3f), mean %+.3f, a small move changes %.3f, one facet %.3f, the truth %.3f, glint %.4f for %.4f, off %.4f of %.4f\n", far, degrees, off, flat, drift, jump, sharpJump, trueJump, glint, glintTruth, std::sqrt(glintOff), std::sqrt(glintSquares - glintTruth*glintTruth));
        require(off < .75*flat || (far >= 200 && off < .09), "the relief that a pixel sees");
        require(std::abs(drift) < .05, "the brightness of a pixel of relief");
        require(jump < 1.5*trueJump + .01, "a relief flickers");
        require(glintTruth > .02 && std::abs(glint - glintTruth) < .1*glintTruth, "the glint of a relief");
        if (far <= 10) require(glintOff < .3*(glintSquares - glintTruth*glintTruth), "the glint of a facet");
    }
}

// Stones that cross the edges of the picture count as one on both sides.
static void testPieces() {
    // Three courses of 40 rows with joints of 6, two stones each, moved so that
    // stones cross every edge.
    const int n = 120;
    std::vector<uint8_t> number(n*n);
    const auto stone = [&](int x, int y) {
        const int v = (y + 17)%n, row = v/40, u = (x + 25 + 13*row)%n, col = u/60;
        return v%40 < 6 || u%60 < 6 ? 0 : 1 + 2*row + col;
    };
    for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x) number[y*n + x] = uint8_t(stone(x, y));
    const auto found = pieces(number, n, n);
    require(found.count == 6 && std::abs(found.size - 1/std::sqrt(6.f)) < 1e-5 && found.map.width == n, "the pieces of a picture");
    require(found.bed > 0 && stone(3, int(found.bed*n)) == 0 && stone(77, int(found.bed*n)) == 0, "a joint all the way across");
    // Walk from each texel to its right and lower neighbor, also into the next
    // copy. Within a stone nothing may change.
    const auto who = [&](int x, int y) {
        const auto* t = &found.map.level[0][(y%n*n + x%n)*2];
        return std::array<int, 3>{t[0], x/n + t[1]%3 - 1, y/n + t[1]/3 - 1};
    };
    int same = 0, across = 0;
    for (int y = 0; y < 2*n; ++y) for (int x = 0; x < 2*n; ++x) for (auto [i, j] : {std::pair(1, 0), {0, 1}}) {
        const auto a = who(x, y), b = who(x + i, y + j);
        if (!a[0] || !b[0]) continue;
        require(a == b, "a stone is one on both sides of an edge");
        ++same;
        across += x/n != (x + i)/n || y/n != (y + j)/n;
    }
    require(same > 40000 && across > 150, "stones that cross an edge");
    // Two copies are different stones.
    require(who(30, 30) != who(30 + n, 30), "copies differ");
    const auto finer = pieces(std::vector<uint8_t>(2048*2048, 7), 2048, 2048);
    require(finer.map.width == 1024 && finer.map.bytes() == 2097152 && finer.bed == -1, "the size of the map of pieces");
    // The colors to choose from have a mean of one.
    const auto colors = palette({{.6f, .5f, .4f}, {.7f, .6f, .5f}, {.5f, .55f, .3f}});
    for (int k = 0; k < 3; ++k) {
        double sum = 0;
        for (int i = 0; i < 3; ++i) sum += colors.level[0][4*i + k]/128./3;
        require(std::abs(sum - 1) < .004, "the mean of a palette");
    }
}

int main() {
    testBlocks();
    testLevels();
    testOpenness();
    testPieces();
    testAxes();
    testFootprint();
    testPane();
    testSpread();
    testRelief(Wall());
    std::puts("textures hold");
}
