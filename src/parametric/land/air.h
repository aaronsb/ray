#pragma once
// The air of a planet, as weather.cpp, kinds.cpp and storms.cpp share it: noise
// for many places at a time, the jets and vortices, and where the air of each
// place came from. high_clouds.cpp takes its vectors from here.
#include "rules.h"
#include "weather.h"
#include <atomic>
#include <mutex>
#include <thread>

namespace parametric {
using namespace rules;
namespace airy {
using Vec = Planet::Vec;
using Small = Planet::Small;
using Tile = Planet::Tile;

inline Vec operator+(const Vec& a, const Vec& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
inline Vec operator-(const Vec& a, const Vec& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
inline Vec operator*(const Vec& a, double s) { return {a[0] * s, a[1] * s, a[2] * s}; }
inline double dot(const Vec& a, const Vec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline Vec cross(const Vec& a, const Vec& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
inline Vec unit(const Vec& a) { return a * (1 / std::sqrt(dot(a, a))); }
inline Vec wide(const Small& a) { return {a[0], a[1], a[2]}; }
inline Small small3(const Vec& a) { return {float(a[0]), float(a[1]), float(a[2])}; }

// Work for several threads. Each piece writes to a place of its own.
template <class Work> void parallel(int count, const Work& work) {
    std::atomic<int> next{0};
    std::vector<std::thread> pool;
    const auto run = [&] { for (int i; (i = next++) < count;) work(i); };
    for (int k = std::min({16, count, int(std::thread::hardware_concurrency()) / 2}); k > 1; --k) pool.emplace_back(run);
    run();
    for (auto& t : pool) t.join();
}

// ---- Faces of the cube, as in planet.cpp

inline constexpr struct Face { int n, x, z; double sn, sx, sz; } faces[6] = {
    {0, 2, 1, 1, -1, -1}, {0, 2, 1, -1, 1, -1}, {1, 0, 2, 1, 1, 1}, {1, 0, 2, -1, 1, -1}, {2, 0, 1, 1, 1, -1}, {2, 0, 1, -1, -1, -1}};

// The direction of a place on a face, from -1 to 1 between its sides.
inline Vec towards(int face, double x, double z) {
    const Face& a = faces[face];
    Vec up;
    up[a.n] = a.sn, up[a.x] = a.sx * std::tan(x * (M_PI / 4)), up[a.z] = a.sz * std::tan(z * (M_PI / 4));
    return unit(up);
}

// The same for a direction that may lie beyond the sides.
inline std::array<double, 2> on(int face, const Vec& up) {
    const Face& a = faces[face];
    const double n = a.sn * up[a.n];
    return {std::atan(a.sx * up[a.x] / n) * (4 / M_PI), std::atan(a.sz * up[a.z] / n) * (4 / M_PI)};
}
// How a place on the ball moves for one step across a face, in meters.
inline std::array<Vec, 2> edges(int face, double x, double z, double radius = Planet::radius) {
    const Face& a = faces[face];
    const double p = std::tan(x * (M_PI / 4)), q = std::tan(z * (M_PI / 4)), r = std::sqrt(1 + p * p + q * q);
    const Vec up = towards(face, x, z);
    std::array<Vec, 2> out{};
    out[0][a.x] = a.sx * (1 + p * p) * (M_PI / 4), out[1][a.z] = a.sz * (1 + q * q) * (M_PI / 4);
    for (Vec& e : out) e = (e - up * dot(e, up)) * (radius / r);
    return out;
}

// ---- Noise for 16 places at a time

inline constexpr int lanes = 16;
typedef float F __attribute__((vector_size(4 * lanes)));
typedef int32_t I __attribute__((vector_size(4 * lanes)));
typedef uint32_t U __attribute__((vector_size(4 * lanes)));
struct F3 { F x, y, z; };

inline F least(F a, F b) { return a < b ? a : b; }
inline F most(F a, F b) { return a > b ? a : b; }
inline F size(F a) { return a < 0 ? -a : a; }
inline F clip(F a, float lo, float hi) { return least(most(a, F{} + lo), F{} + hi); }
inline F step(float a, float b, F x) {
    const F t = clip((x - a) / (b - a), 0, 1);
    return t * t * (3 - 2 * t);
}
inline F root(F a) {
    for (int k = 0; k < lanes; ++k) a[k] = std::sqrt(a[k]);
    return a;
}
// 1 at 0, a half near .64, and hardly anything from 3 on.
inline F bump(F t) {
    t = 1 / (1 + t * t);
    return t * t;
}
inline bool any(F a) {
    bool out = false;
    for (int k = 0; k < lanes; ++k) out |= a[k] != 0;
    return out;
}
inline F dot(const F3& a, const F3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline I below(F a) { // floor
    const I cut = __builtin_convertvector(a, I);
    return cut + (__builtin_convertvector(cut, F) > a); // true is -1
}
inline F real(I a) { return __builtin_convertvector(a, F); }
// The share of a bell curve below x.
inline F share(F x) {
    const F a = size(x) * float(M_SQRT1_2);
    F t = 1 + a * (.278393f + a * (.230389f + a * (.000972f + a * .078108f)));
    t = 1 / (t * t), t = .5f * t * t;
    return x > 0 ? 1 - t : t;
}

inline U mix(U h) {
    h = (h ^ (h >> 15)) * 0x2C1B3C6Du;
    h = (h ^ (h >> 12)) * 0x297A2D39u;
    return h ^ (h >> 15);
}
inline constexpr uint32_t p1 = 0x9E3779B1u, p2 = 0x85EBCA77u, p3 = 0xC2B2AE3Du;

// One band of noise in three dimensions with waves of about the length given,
// a mean of 0 and a spread of 1. The ball cuts through it. Each band is turned
// some way of its own, or its lattice would show where the ball runs along it.
class Wave {
  public:
    double wave;
    Wave() = default;
    Wave(int64_t seed, double wave, int layer) : wave(wave) {
        Random random{tupleHash({seed, int64_t(wave), layer, 51})};
        const Vec a = unit({random.normal(1), random.normal(1), random.normal(1)});
        const Vec b = unit(cross(a, unit({random.normal(1), random.normal(1), random.normal(1)})));
        const Vec rows[3] = {a, b, cross(a, b)};
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < 3; ++j) turn[i][j] = float(rows[i][j] * 2 / wave * Planet::radius);
            shift[i] = float(random.uniform(0, 1000));
        }
        key = uint32_t(mixed(random.state));
    }
    // Gradients at the corners of cubes, as by Perlin.
    F operator()(const F3& p) const {
        F f[3];
        U at[3];
        place(p, f, at);
        F sum[8];
        for (int c = 0; c < 8; ++c) {
            const I h = I(mix((at[0] + (c & 1)) * p1 ^ (at[1] + (c >> 1 & 1)) * p2 ^ (at[2] + (c >> 2)) * p3 ^ key));
            const F gx = real(h << 22 >> 22), gy = real(h << 12 >> 22), gz = real(h << 2 >> 22);
            sum[c] = gx * (f[0] - float(c & 1)) + gy * (f[1] - float(c >> 1 & 1)) + gz * (f[2] - float(c >> 2));
        }
        for (F& t : f) t = t * t * t * (t * (t * 6 - 15) + 10);
        for (int c = 0; c < 4; ++c) sum[c] = sum[2 * c] + (sum[2 * c + 1] - sum[2 * c]) * f[0];
        for (int c = 0; c < 2; ++c) sum[c] = sum[2 * c] + (sum[2 * c + 1] - sum[2 * c]) * f[1];
        return (sum[0] + (sum[1] - sum[0]) * f[2]) * (4.7f / 512);
    }
    // Distance from the nearest of points strewn at random, one for each cube:
    // low in the middle of a cell, high along its rim.
    F cells(const F3& p) const {
        F f[3];
        U at[3];
        place(p, f, at);
        F nearest = F{} + 9;
        for (int c = 0; c < 27; ++c) {
            const int i = c % 3 - 1, j = c / 3 % 3 - 1, k = c / 9 - 1;
            const I h = I(mix((at[0] + i) * p1 ^ (at[1] + j) * p2 ^ (at[2] + k) * p3 ^ key) >> 2);
            const F x = real(h & 1023) * (1 / 1024.f) + float(i) - f[0], y = real(h >> 10 & 1023) * (1 / 1024.f) + float(j) - f[1], z = real(h >> 20) * (1 / 1024.f) + float(k) - f[2];
            nearest = least(nearest, x * x + y * y + z * z);
        }
        return (root(nearest) - .554f) * (1 / .188f);
    }

  private:
    float turn[3][3], shift[3];
    uint32_t key;
    void place(const F3& p, F* f, U* at) const {
        for (int i = 0; i < 3; ++i) {
            const F q = turn[i][0] * p.x + turn[i][1] * p.y + turn[i][2] * p.z + shift[i];
            const I c = below(q);
            f[i] = q - real(c), at[i] = U(c);
        }
    }
};

// ---- The flow

inline constexpr double km = 1000 / Planet::radius;
inline constexpr float softness = .5f; // of a cell in a field of cloud, in cells
inline constexpr float clear = .012f;  // cover that is not worth a Gaussian


// Air that turns around a center. Its speed is greatest at the core and ends
// at the reach.
struct Vortex {
    Vec center;
    double core, reach, turns, drift; // turns at the center and drift to the east, for the whole time
    enum Kind { Low, Small, High, Storm } kind;
    // The center when a share of the time is still to come.
    Vec before(double share) const {
        const double a = -drift * share * M_PI / 180, c = std::cos(a), s = std::sin(a);
        return {center[0] * c + center[2] * s, center[1], center[2] * c - center[0] * s};
    }
};

inline std::vector<Vortex> vorticesOf(int64_t seed, const Vec& home) {
    std::vector<Vortex> out;
    Random random{tupleHash({seed, 52})};
    const auto add = [&](double lat, double lon, double away, Vortex v) {
        const double y = std::sin(lat * M_PI / 180), r = std::sqrt(1 - y * y);
        v.center = {r * std::cos(lon * M_PI / 180), y, r * std::sin(lon * M_PI / 180)};
        if (dot(v.center, home) < std::cos(away * km)) out.push_back(v);
    };
    // One draw in each statement: C++ leaves open in which order the arguments of
    // a call are worked out, and compilers differ.
    const auto draw = [&](double least, double most) { return random.uniform(least, most); };
    for (int s : {1, -1}) {
        // Seen from above, lows turn against the clock in the north.
        const int lows = 7 + int(random.uniform(0, 2));
        const double first = random.uniform(0, 360);
        for (int k = 0; k < lows; ++k) {
            const Vortex v{{}, draw(190, 330) * km, draw(1500, 2400) * km, s * draw(1., 1.9), draw(6, 20), Vortex::Low}; // braces have an order
            const double lon = first + (k + draw(-.33, .33)) * 360 / lows, lat = s * draw(46, 60);
            add(lat, lon, 1500, v);
        }
        for (int k = 0; k < 6; ++k) {
            const Vortex v{{}, draw(60, 130) * km, draw(450, 900) * km, s * draw(.5, 1.2), draw(0, 16), Vortex::Small};
            const double lon = draw(0, 360), lat = s * draw(32, 74);
            add(lat, lon, 900, v);
        }
        for (int k = 0; k < 6; ++k) {
            const Vortex v{{}, draw(500, 900) * km, draw(1800, 2600) * km, -s * draw(.12, .3), 0, Vortex::High};
            const double lon = (k + draw(-.3, .3)) * 60, lat = s * draw(24, 36);
            add(lat, lon, 0, v);
        }
        for (int k = 0; k < 2; ++k) {
            const Vortex v{{}, draw(55, 90) * km, draw(700, 1100) * km, s * draw(2, 3), draw(-12, -6), Vortex::Storm};
            const double lon = draw(0, 360), lat = s * draw(12, 23);
            add(lat, lon, 2000, v);
        }
    }
    return out;
}

} // namespace airy
using namespace airy;


// All that is worked out in advance.
struct Weather::Air {
    int64_t seed;
    Planet planet;
    Vec home; // the middle of the fair weather, of length 1
    std::vector<Vortex> vortices;
    std::vector<Wave> eddies, streaks, puffs, tones;
    std::vector<Small> lows; // where they started
    std::array<Wave, 2> comb, rolls;
    Wave bases;
    Small street;

    // For each place on a map of the ball: where its air came from, and how
    // much narrower things have become on the way. Each face of the cube has
    // a sheet that reaches over its edges, and there the sheets blend.
    static constexpr int side = 384, spare = 4, row = side + 2 * spare;
    static constexpr int steps = 40; // back in time
    struct Now { float x, y, z, spin; };
    std::vector<Now> then;
    typedef float Four __attribute__((vector_size(16)));
    std::vector<Four> map;
    // Cover of cells of level 13 up, each the mean of those below it.
    struct Mean { float cover, thick; };
    static constexpr int firstMean = 13;
    std::array<std::vector<Mean>, Planet::levels - firstMean> means;

    Look look;
    std::array<Vec, 3> turn{Vec{1, 0, 0}, Vec{0, 1, 0}, Vec{0, 0, 1}}; // rows, from the planet to its sky
    Vec turned(const Vec& a) const { return look.kinds() ? Vec{dot(turn[0], a), dot(turn[1], a), dot(turn[2], a)} : a; }
    Vec back(const Vec& a) const { return look.kinds() ? turn[0] * a[0] + turn[1] * a[1] + turn[2] * a[2] : a; }

    Air(int64_t seed, const Look& look, const Planet& planet, const Vec& fair);
    void columns(const std::vector<Vec>& up, double cell, Column* out, unsigned wanted) const;
    // In the sky, before any turn. At a warm front, that many km ahead of it.
    Vec example(State state, float front = 0) const;
    void face(const std::string& name);
    void stir();
    void narrowness();
    void average();
    // A smooth value from a map with so many cells along a face.
    static Four read(const std::vector<Four>& map, int side, const Vec& up);
    Four from(const Vec& up) const { return read(map, side, up); }
    // How far on the cold side of the front the origin of some air lies, as a
    // difference of sines of latitude. It is negative in warm air.
    F cold(const F3& from, F tone) const;
    struct Sky { F cover, thick; };
    Sky sky(const F3& p, const F3& from, F narrow, float cell) const;
    F3 flow(const F3& p, int time) const;
    // The turn in degrees that lays the x of a model along the wind.
    double wind(int face, const Vec& up) const;
    Vec along(const Vec& up) const;
    // Height of the bases above the ball, where no mountain lifts them.
    double base(const Vec& up) const;
    static Mean mean(float a, float ta, float b, float tb, float c, float tc, float d, float td) {
        const float sum = a + b + c + d + 1e-9f;
        return {sum / 4, (a * ta + b * tb + c * tc + d * td + 1e-9f * 500) / sum};
    }
    Mean mean(int level, int face, double x, double z) const;
    struct Placed { int tile, face; uint32_t model; double x, z; Vec up; float scale, turn; };
    std::vector<Placed> placed(const std::vector<Tile>& tiles) const;
    void paint(const Tile& tile, std::vector<float>& cover, std::vector<float>& thick) const;
    // The kinds of clouds, see kinds.cpp. Worked out when first asked for.
    struct Kinds;
    const Kinds& kinds() const;
    mutable std::once_flag once;
    mutable std::shared_ptr<const Kinds> made;
    struct Storms; // storms.cpp
    const Storms& storms() const;
    Vec beforeStorms() const;
    double towers(const Vec& up) const; // the share of cumulonimbus that the weather wants
    mutable std::once_flag stormy;
    mutable std::shared_ptr<const Storms> gathered;
    // The same for any number of places.
    void sky(const std::vector<Vec>& up, double cell, float* cover, float* thick) const;
};

} // namespace parametric
