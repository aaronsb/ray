#include "weather.h"
#include "rules.h"
#include <atomic>
#include <thread>

namespace parametric {
using namespace rules;
namespace {
using Vec = Planet::Vec;
using Small = Planet::Small;
using Tile = Planet::Tile;

Vec operator+(const Vec& a, const Vec& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec operator-(const Vec& a, const Vec& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec operator*(const Vec& a, double s) { return {a[0] * s, a[1] * s, a[2] * s}; }
double dot(const Vec& a, const Vec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec cross(const Vec& a, const Vec& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
Vec unit(const Vec& a) { return a * (1 / std::sqrt(dot(a, a))); }
Vec wide(const Small& a) { return {a[0], a[1], a[2]}; }
Small small3(const Vec& a) { return {float(a[0]), float(a[1]), float(a[2])}; }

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

constexpr struct Face { int n, x, z; double sn, sx, sz; } faces[6] = {
    {0, 2, 1, 1, -1, -1}, {0, 2, 1, -1, 1, -1}, {1, 0, 2, 1, 1, 1}, {1, 0, 2, -1, 1, -1}, {2, 0, 1, 1, 1, -1}, {2, 0, 1, -1, -1, -1}};

// The direction of a place on a face, from -1 to 1 between its sides.
Vec towards(int face, double x, double z) {
    const Face& a = faces[face];
    Vec up;
    up[a.n] = a.sn, up[a.x] = a.sx * std::tan(x * (M_PI / 4)), up[a.z] = a.sz * std::tan(z * (M_PI / 4));
    return unit(up);
}

// The same for a direction that may lie beyond the sides.
std::array<double, 2> on(int face, const Vec& up) {
    const Face& a = faces[face];
    const double n = a.sn * up[a.n];
    return {std::atan(a.sx * up[a.x] / n) * (4 / M_PI), std::atan(a.sz * up[a.z] / n) * (4 / M_PI)};
}
// How a place on the ball moves for one step across a face, in meters.
std::array<Vec, 2> edges(int face, double x, double z) {
    const Face& a = faces[face];
    const double p = std::tan(x * (M_PI / 4)), q = std::tan(z * (M_PI / 4)), r = std::sqrt(1 + p * p + q * q);
    const Vec up = towards(face, x, z);
    std::array<Vec, 2> out{};
    out[0][a.x] = a.sx * (1 + p * p) * (M_PI / 4), out[1][a.z] = a.sz * (1 + q * q) * (M_PI / 4);
    for (Vec& e : out) e = (e - up * dot(e, up)) * (Planet::radius / r);
    return out;
}

// ---- Noise for 16 places at a time

constexpr int lanes = 16;
typedef float F __attribute__((vector_size(4 * lanes)));
typedef int32_t I __attribute__((vector_size(4 * lanes)));
typedef uint32_t U __attribute__((vector_size(4 * lanes)));
struct F3 { F x, y, z; };

F least(F a, F b) { return a < b ? a : b; }
F most(F a, F b) { return a > b ? a : b; }
F size(F a) { return a < 0 ? -a : a; }
F clip(F a, float lo, float hi) { return least(most(a, F{} + lo), F{} + hi); }
F step(float a, float b, F x) {
    const F t = clip((x - a) / (b - a), 0, 1);
    return t * t * (3 - 2 * t);
}
F root(F a) {
    for (int k = 0; k < lanes; ++k) a[k] = std::sqrt(a[k]);
    return a;
}
// 1 at 0, a half near .64, and hardly anything from 3 on.
F bump(F t) {
    t = 1 / (1 + t * t);
    return t * t;
}
bool any(F a) {
    bool out = false;
    for (int k = 0; k < lanes; ++k) out |= a[k] != 0;
    return out;
}
F dot(const F3& a, const F3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
I below(F a) { // floor
    const I cut = __builtin_convertvector(a, I);
    return cut + (__builtin_convertvector(cut, F) > a); // true is -1
}
F real(I a) { return __builtin_convertvector(a, F); }
// The share of a bell curve below x.
F share(F x) {
    const F a = size(x) * float(M_SQRT1_2);
    F t = 1 + a * (.278393f + a * (.230389f + a * (.000972f + a * .078108f)));
    t = 1 / (t * t), t = .5f * t * t;
    return x > 0 ? 1 - t : t;
}

U mix(U h) {
    h = (h ^ (h >> 15)) * 0x2C1B3C6Du;
    h = (h ^ (h >> 12)) * 0x297A2D39u;
    return h ^ (h >> 15);
}
constexpr uint32_t p1 = 0x9E3779B1u, p2 = 0x85EBCA77u, p3 = 0xC2B2AE3Du;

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

constexpr double km = 1000 / Planet::radius;
constexpr float softness = .5f; // of a cell in a field of cloud, in cells
constexpr float clear = .012f;  // cover that is not worth a Gaussian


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

std::vector<Vortex> vorticesOf(int64_t seed, const Vec& home) {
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

} // namespace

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

    Air(int64_t seed, const Planet& planet, const Vec& fair);
    void stir();
    void narrowness();
    void average();
    Four from(const Vec& up) const;
    struct Sky { F cover, thick; };
    Sky sky(const F3& p, const F3& from, F narrow, float cell) const;
    F3 flow(const F3& p, int time) const;
    // The turn in degrees that lays the x of a model along the wind.
    double wind(int face, const Vec& up) const;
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
    // The same for any number of places.
    void sky(const std::vector<Vec>& up, double cell, float* cover, float* thick) const;
};

Weather::Air::Air(int64_t seed, const Planet& planet, const Vec& fair) : seed(seed), planet(planet), home(unit(fair)), vortices(vorticesOf(seed, home)) {
    for (double wave : {3200e3, 1700e3, 900e3, 480e3}) eddies.emplace_back(seed, wave, 1);
    for (double wave = 3000e3; wave > 20e3; wave /= 2) streaks.emplace_back(seed, wave, 2);
    for (double wave = 768e3; wave > 2e3; wave /= 2) puffs.emplace_back(seed, wave, 3);
    for (int k = 0; k < 5; ++k) tones.emplace_back(seed, k == 0 ? 6000e3 : k == 1 ? 3500e3 : k == 2 ? 1400e3 : 2500e3, 4 + k);
    bases = Wave(seed, 1800e3, 11);
    comb = {Wave(seed, 90e3, 9), Wave(seed, 38e3, 10)};
    for (const auto& v : vortices)
        if (v.kind == Vortex::Low) lows.push_back(small3(v.before(1)));
    stir();
    const F3 v = flow({F{} + float(home[0]), F{} + float(home[1]), F{} + float(home[2])}, 0);
    street = small3(unit({v.x[0], v.y[0], v.z[0]})), rolls = {Wave(seed, 10e3, 12), Wave(seed, 5e3, 12)};
    narrowness();
    average();
}

// The motion of the air, as a turn of the ball for the whole time.
F3 Weather::Air::flow(const F3& p, int s) const {
    // Rotation around the axis: westerlies in the middle latitudes.
    const F jet = jetOf(p.y * p.y);
    F3 out{jet * p.z, F{}, -jet * p.x};
    const Now* now = &then[size_t(s) * vortices.size()];
    for (size_t k = 0; k < vortices.size(); ++k) {
        const auto& v = vortices[k];
        const F3 d{p.x - now[k].x, p.y - now[k].y, p.z - now[k].z};
        const F far = dot(d, d), edge = most(1 - far * float(1 / (v.reach * v.reach)), F{});
        const F spin = now[k].spin * edge * edge / (1 + far * float(1 / (v.core * v.core)));
        // The air also runs in towards a low.
        const F in = -.16f * size(spin);
        out.x += spin * (now[k].y * p.z - now[k].z * p.y) + in * d.x;
        out.y += spin * (now[k].z * p.x - now[k].x * p.z) + in * d.y;
        out.z += spin * (now[k].x * p.y - now[k].y * p.x) + in * d.z;
    }
    // Eddies, along the lines where a noise is constant.
    for (size_t k = 0; k < eddies.size(); ++k) {
        const auto& e = eddies[k];
        const float h = float(.02 * e.wave / Planet::radius), a = float(.032 * std::pow(.8, k) * std::pow(e.wave / Planet::radius, 2)) / h;
        const F here = e(p), gx = e({p.x + h, p.y, p.z}) - here, gy = e({p.x, p.y + h, p.z}) - here, gz = e({p.x, p.y, p.z + h}) - here;
        out.x += a * (p.y * gz - p.z * gy), out.y += a * (p.z * gx - p.x * gz), out.z += a * (p.x * gy - p.y * gx);
    }
    return out;
}

// Follows the air back in time from every place on the map.
void Weather::Air::stir() {
    // Where each vortex was at each half step, and how fast it turned.
    for (int s = 0; s <= 2 * steps; ++s)
        for (const auto& v : vortices) {
            const double back = double(s) / (2 * steps);
            const Vec c = v.before(back);
            then.push_back({float(c[0]), float(c[1]), float(c[2]), float(v.turns * 2 * M_PI * 1.5 * (1 - back * back))});
        }
    map.resize(size_t(6) * row * row);
    parallel(6 * row, [&](int line) {
        Four* to = &map[size_t(line) * row];
        for (int i = 0; i < row; i += lanes) {
            F3 p;
            for (int k = 0; k < lanes; ++k) {
                const Vec up = towards(line / row, (std::min(i + k, row - 1) - spare + .5) / side * 2 - 1, (line % row - spare + .5) / side * 2 - 1);
                p.x[k] = float(up[0]), p.y[k] = float(up[1]), p.z[k] = float(up[2]);
            }
            const auto go = [](const F3& p, const F3& v, float t) {
                F3 q{p.x - v.x * t, p.y - v.y * t, p.z - v.z * t};
                const F r = 1 / root(dot(q, q));
                return F3{q.x * r, q.y * r, q.z * r};
            };
            for (int s = 0; s < steps; ++s) p = go(p, flow(go(p, flow(p, 2 * s), .5f / steps), 2 * s + 1), 1.f / steps);
            for (int k = 0; k < lanes && i + k < row; ++k) to[i + k] = Four{p.x[k], p.y[k], p.z[k], 1};
        }
    });
}

void Weather::Air::narrowness() {
    // How far apart the origins of neighbors are, along the direction in which
    // that is most.
    for (int f = 0; f < 6; ++f)
        for (int j = 0; j < row; ++j)
            for (int i = 0; i < row; ++i) {
                const auto at = [&](int x, int z) { return &map[(size_t(f) * row + std::clamp(z, 0, row - 1)) * row + std::clamp(x, 0, row - 1)]; };
                const auto a = *at(i + 1, j) - *at(i - 1, j), b = *at(i, j + 1) - *at(i, j - 1);
                const double e = a[0] * a[0] + a[1] * a[1] + a[2] * a[2], g = b[0] * b[0] + b[1] * b[1] + b[2] * b[2], h = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
                const double most = (e + g) / 2 + std::sqrt((e - g) * (e - g) / 4 + h * h), cell = 2 * (M_PI / 2) / side * .92;
                (*at(i, j))[3] = float(std::clamp(std::sqrt(most) / cell, 1., 40.));
            }
}

Weather::Air::Four Weather::Air::from(const Vec& up) const {
    Four sum{};
    float all = 0;
    for (int f = 0; f < 6; ++f) {
        const Face& g = faces[f];
        const double n = g.sn * up[g.n];
        if (n < .5) continue;
        const float x = float(std::atan(g.sx * up[g.x] / n) * (2 * side / M_PI)), z = float(std::atan(g.sz * up[g.z] / n) * (2 * side / M_PI));
        const float inside = side / 2 + 2 - std::max(std::abs(x), std::abs(z));
        if (inside <= 0) continue;
        const float weight = inside >= 4 ? 1 : inside * inside * inside / 64 * (10 - inside * (15 - inside * 1.5f) / 4);
        const float u = x + side / 2 + spare - .5f, v = z + side / 2 + spare - .5f;
        const int i = int(u), j = int(v);
        const auto spline = [](float t, float* w) {
            const float r = 1 - t;
            w[0] = r * r * r / 6, w[1] = (3 * t * t * t - 6 * t * t + 4) / 6, w[3] = t * t * t / 6, w[2] = 1 - w[0] - w[1] - w[3];
        };
        float a[4], b[4];
        spline(u - i, a), spline(v - j, b);
        Four here{};
        for (int k = 0; k < 4; ++k) {
            const Four* m = &map[(size_t(f) * row + j - 1 + k) * row + i - 1];
            here += b[k] * (a[0] * m[0] + a[1] * m[1] + a[2] * m[2] + a[3] * m[3]);
        }
        sum += weight * here, all += weight;
        if (weight == 1) return here;
    }
    return sum / all;
}

double Weather::Air::wind(int face, const Vec& up) const {
    const F3 v = flow({F{} + float(up[0]), F{} + float(up[1]), F{} + float(up[2])}, 0);
    const auto axes = Planet::axes(face, {0, {}, small3(up), 1, 0});
    const Vec w{v.x[0], v.y[0], v.z[0]};
    return std::atan2(-dot(w, wide(axes[2])), dot(w, wide(axes[0]))) * 180 / M_PI;
}

double Weather::Air::base(const Vec& up) const {
    const F3 p{F{} + float(up[0]), F{} + float(up[1]), F{} + float(up[2])};
    const Vec d = up - home;
    const double far = rules::step(100 * km, 1000 * km, std::sqrt(dot(d, d)));
    return 1450 + far * rules::clip(250 + 330. * bases(p)[0], -250, 750);
}

Weather::Air::Mean Weather::Air::mean(int level, int face, double x, double z) const {
    if (std::max(std::abs(x), std::abs(z)) > 1) {
        const Vec up = towards(face, x, z);
        face = Planet::under(up, level).face;
        const auto there = on(face, up);
        x = there[0], z = there[1];
    }
    const int n = Planet::cells << (Planet::levels - 1 - level);
    const auto at = [&](double a) { return std::clamp(int((a + 1) / 2 * n), 0, n - 1); };
    return means[level - firstMean][(size_t(face) * n + at(z)) * n + at(x)];
}

// ---- Cover

// The sum of many waves is close to a bell curve, and the sky is covered where
// it lies above some level. What a cell cannot show makes that border soft, so
// a wide cell has the mean cover of the small ones in it.
Weather::Air::Sky Weather::Air::sky(const F3& p, const F3& q, F narrow, float cell) const {
    const float ground = float(cell / Planet::radius);
    F known{}, hidden{};
    const auto add = [&](const Wave& w, const F3& at, F tall, F wave, bool cells) {
        const F seen = step(2, 4.5, wave / ground);
        hidden += tall * tall * (1 - seen * seen);
        if (any(tall * seen)) known += tall * seen * (cells ? w.cells(at) : w(at));
    };
    const F dx = p.x - float(home[0]), dy = p.y - float(home[1]), dz = p.z - float(home[2]);
    const F t0 = tones[0](p), t1 = tones[1](q), t2 = tones[2](q), t3 = tones[3](p), t4 = tones[4](p);
    const F away = root(dx * dx + dy * dy + dz * dz), blur = puffs[0](p) * .5f + puffs[1](p) * .3f;
    const F fair = 1 - step(float(120 * km), float(1000 * km), away * (1 + .5f * blur * step(float(80 * km), float(400 * km), away)));
    const F strong = 1 - fair;
    const F rain = bump((p.y - .07f - .05f * t0) / .12f), dry = bump((size(p.y) - .40f - .04f * t0) / .15f);
    // Where cold air met warm air. Every low has grown on that line.
    F line = .70f + .05f * t1, all = F{} + 1;
    for (const auto& v : lows) {
        const F x = q.x - v[0], y = q.y - v[1], z = q.z - v[2], near = 4 * bump((x * x + y * y + z * z) * float(1 / (1300 * km * 1300 * km)));
        line += near * (std::abs(v[1]) - .035f), all += near;
    }
    const F front = bump((size(q.y) - line / all) / (.042f * (1 + .4f * clip(t2, -2, 2))));
    F level = -.03f + .75f * rain - .9f * dry + 1.7f * front - 1.1f * bump(away / float(1600 * km));
    const F loose = clip(.55f + .4f * t3 + .3f * rain - .8f * front, .05, 1); // how much it breaks into cells
    const F soft = (.9f - .52f * loose) * strong + .4f * fair;
    hidden += soft * soft;
    level = level * strong - .65f * fair;
    // Storms of the tropics: a shield of cloud with an eye, and arms that wind
    // in towards it.
    for (const auto& v : vortices) {
        if (v.kind != Vortex::Storm) continue;
        const F x = p.x - float(v.center[0]), y = p.y - float(v.center[1]), z = p.z - float(v.center[2]), far = root(x * x + y * y + z * z) / float(km);
        level += 1.f * bump(far / 700) + 2.2f * bump(far / 190) - 7.f * bump(far / 30);
        const Vec e = unit(cross({0, 1, 0}, v.center)), f = cross(v.center, e);
        for (int k = 0; k < lanes; ++k) {
            if (far[k] > 1200) continue;
            const Vec d{x[k], y[k], z[k]};
            const double around = std::atan2(dot(d, f), dot(d, e)) + (v.center[1] > 0 ? 2.6 : -2.6) * std::log(far[k] + 40.);
            level[k] += float(1.2 * std::sin(2 * around + .5 * t2[k]) * rules::step(60, 260, far[k]) * (1 - rules::step(420, 1200, far[k])));
        }
    }
    for (const auto& w : streaks) {
        const F wave = float(w.wave / Planet::radius) / narrow;
        const F tall = .58f * root(clip(wave / float(800 * km), 0, 1)) * step(float(4 * km), float(12 * km), wave);
        add(w, q, tall * (1 - .75f * fair), wave, false);
    }
    const F open = clip(1.6f * t4, -1, 1);
    for (const auto& w : comb) add(w, p, .5f * loose * open * (1 - .7f * fair), F{} + float(.6 * w.wave / Planet::radius), true);
    // Around the start the wind has rolled up streets of clouds here and there.
    if (any(fair)) {
        const F some = .3f * fair * step(-1.2f, 1.6f, puffs[2](p) + .4f * puffs[4](p));
        const F along = .84f * (p.x * street[0] + p.y * street[1] + p.z * street[2]), bent = float(2.4 * km) * puffs[3](p) + float(.6 * km) * puffs[4](p);
        const F3 at{p.x - along * street[0], p.y - along * street[1] + bent, p.z - along * street[2]};
        for (const auto& w : rolls) add(w, at, some, F{} + float(w.wave / Planet::radius), false);
    }
    for (const auto& w : puffs) {
        const bool broad = w.wave > 60e3;
        add(w, p, broad ? .36f * loose * strong : float(.34 * std::pow(w.wave / 48e3, .36)) * (.3f + .7f * loose) * (1 + .1f * fair), F{} + float(w.wave / Planet::radius), false);
    }
    // Where the noise is highest, the clouds are thickest.
    const F height = level + known;
    return {share(height / root(hidden)), 450 + 2000 * share((height - .75f) * 1.05f)};
}

void Weather::Air::sky(const std::vector<Vec>& up, double cell, float* cover, float* thick) const {
    for (size_t first = 0; first < up.size(); first += lanes) {
        F3 p, q;
        F narrow;
        const size_t n = std::min(size_t(lanes), up.size() - first);
        for (size_t k = 0; k < lanes; ++k) {
            const Vec& u = up[first + std::min(k, n - 1)];
            const Four f = from(u);
            p.x[k] = float(u[0]), p.y[k] = float(u[1]), p.z[k] = float(u[2]);
            q.x[k] = f[0], q.y[k] = f[1], q.z[k] = f[2], narrow[k] = f[3];
        }
        const Sky s = sky(p, q, narrow, float(cell));
        for (size_t k = 0; k < n; ++k) {
            cover[first + k] = s.cover[k];
            if (thick) thick[first + k] = s.thick[k];
        }
    }
}

// Cells of level 13 up are few, so all of them are made in advance.
void Weather::Air::average() {
    const auto level = [](int k) { return Planet::cells << (Planet::levels - 1 - firstMean - k); }; // cells along a face
    const int n = level(0);
    means[0].resize(size_t(6) * n * n);
    parallel(6 * n, [&](int line) {
        const int face = line / n, j = line % n, m = 2 * n; // from four cells of level 12 each
        std::vector<Vec> up;
        for (int b = 0; b < 2; ++b)
            for (int i = 0; i < m; ++i) up.push_back(towards(face, (i + .5) / n - 1, (2 * j + b + .5) / n - 1));
        std::vector<float> cover(up.size()), thick(up.size());
        sky(up, Tile{0, firstMean - 1}.cell(), cover.data(), thick.data());
        for (int i = 0; i < n; ++i) means[0][size_t(line) * n + i] = mean(cover[2 * i], thick[2 * i], cover[2 * i + 1], thick[2 * i + 1], cover[m + 2 * i], thick[m + 2 * i], cover[m + 2 * i + 1], thick[m + 2 * i + 1]);
    });
    for (size_t k = 1; k < means.size(); ++k) {
        const int m = level(int(k));
        for (int line = 0; line < 6 * m; ++line)
            for (int i = 0; i < m; ++i) {
                const Mean* a = &means[k - 1][(size_t(line / m) * 2 * m + 2 * (line % m)) * 2 * m + 2 * i], *b = a + 2 * m;
                means[k].push_back(mean(a[0].cover, a[0].thick, a[1].cover, a[1].thick, b[0].cover, b[0].thick, b[1].cover, b[1].thick));
            }
    }
}

// ---- Models

namespace {
// clouds.py explains how a cloud grows: columns of bubbles, with smaller ones
// on their sides. A flat one has many low columns, all alike.
struct Kind { double wide, tall; bool flat; };
constexpr Kind kindsOfCloud[] = {
    {140, 110, false}, {180, 170, false}, {230, 150, false}, {290, 260, false}, {340, 210, false}, {420, 260, false}, {480, 430, false}, {600, 420, false},
    {520, 640, false}, {700, 520, false}, {900, 620, false}, {760, 900, false}, {1000, 760, false}, {1150, 1050, false}, {1300, 800, false}, {900, 1500, false},
    {1150, 1900, false}, {1100, 2500, false}, {1400, 3000, false}, {700, 230, true}, {1000, 270, true}, {1300, 330, true}, {1600, 400, true}, {1900, 480, true}};
constexpr int mostPuffs = 9000, fewestPuffs = 1500;

// What each model hides from above, on a square around its middle.
struct Footprint {
    static constexpr int side = 48;
    float reach = 0;
    std::vector<float> hides = std::vector<float>(side * side);
};
struct Grown {
    std::vector<Weather::Model> models;
    std::vector<Footprint> footprints;
};

Weather::Model grow(int index, Footprint& foot) {
    const auto [wide, tall, flat] = kindsOfCloud[index];
    Random random{tupleHash({index, 31})};
    struct Bubble { float x, y, z, r; };
    std::vector<Bubble> all, last;
    const auto add = [&](double x, double y, double z, double r) { last.push_back({float(x), float(y), float(z), float(r)}); };
    const int count = flat ? int(1.5 * wide * wide / (.3 * tall * tall)) : 16 + int(random.uniform(0, 8));
    for (int k = 0; k < count; ++k) {
        // A few strong columns share a foot of many low ones.
        const bool strong = !flat && k < 3 + count / 6;
        const double r = wide * std::sqrt(random.uniform()) * (strong ? .42 : .74), around = random.uniform(0, 2 * M_PI);
        const double x = 1.35 * r * std::cos(around), z = .8 * r * std::sin(around), low = 1.15 - .7 * r / wide;
        const double top = tall * (strong ? random.uniform(.6, 1.05) : flat ? random.uniform(.55, 1.1) * low : random.uniform(.16, .42) * low);
        const double size = std::min(wide * random.uniform(.17, .27), (flat ? .8 : .62) * top);
        for (double y = .55 * size; y < top;) {
            const double now = size * (.85 + .45 * y / std::max(top, 1.)) * std::sqrt(std::max(.12, 1 - std::pow(y / top, 3)));
            const double toZ = random.normal(.12 * now), toX = random.normal(.12 * now); // in this order with every compiler
            add(x + y * .22 + toX, y, z + toZ, now);
            y += .62 * now;
        }
    }
    all = last;
    std::vector<Bubble> bodies = last;
    // Buds down to a size that small clouds need to look like clouds.
    const float least = float(std::min(9., wide / 50));
    for (int level = 0; level < 3; ++level) {
        const auto parents = std::move(last);
        last.clear();
        const size_t n = bodies.size();
        std::vector<float> x(n), y(n), z(n), r(n);
        for (size_t k = 0; k < n; ++k) x[k] = bodies[k].x, y[k] = bodies[k].y, z[k] = bodies[k].z, r[k] = .72f * .72f * bodies[k].r * bodies[k].r;
        for (const auto& p : parents)
            for (int k = 0; k < 13 - 4 * level + (level == 2 ? 2 : 0); ++k) {
                // They sit on their parent, more of them above than below.
                const Vec d = unit({random.normal(1), random.normal(1) + .45, random.normal(1)});
                const double out = p.r * random.uniform(.75, 1), small = p.r * random.uniform(.34, .56);
                const float a = float(p.x + d[0] * out), b = float(p.y + d[1] * out), c = float(p.z + d[2] * out);
                if (b <= .25 * small || small <= least) continue;
                // Those deep inside another bubble would not show.
                int inside = 0;
                for (size_t i = 0; i < n; ++i) inside |= (a - x[i]) * (a - x[i]) + (b - y[i]) * (b - y[i]) + (c - z[i]) * (c - z[i]) < r[i];
                if (!inside) add(a, b, c, small);
            }
        all.insert(all.end(), last.begin(), last.end());
        if (!level) bodies.insert(bodies.end(), last.begin(), last.end());
    }
    if (all.size() > mostPuffs) {
        std::stable_sort(all.begin(), all.end(), [](const Bubble& a, const Bubble& b) { return a.r > b.r; });
        all.resize(mostPuffs);
    }
    double middle[2]{}, weight = 0;
    for (const auto& b : all) middle[0] += b.x * b.r * b.r, middle[1] += b.z * b.r * b.r, weight += b.r * b.r;
    Weather::Model out{{}, 0, 0, 0, 0, flat};
    for (auto& b : all) {
        b.x -= float(middle[0] / weight), b.z -= float(middle[1] / weight);
        // Puffs are a little flat, along the surface they roll over. None
        // hangs far below the base.
        const Vec n = unit({b.x + 1e-6, b.y - .3 * tall, b.z + 1e-6});
        const double s = .5 * b.r, low = rules::clip(b.y / (1.9 * s), .35, 1), squash[3] = {1, low, 1};
        const double thick = .028 + .05 * std::exp(-b.r / 40);
        Weather::Puff p{{b.x, b.y, b.z}, {}, float(thick * std::pow(2 * M_PI, 1.5) * s * s * s * low * 1.25 * std::sqrt(.7))};
        for (int k = 0, i = 0; i < 3; ++i)
            for (int j = i; j < 3; ++j) p.shape[k++] = float(s * s * ((i == j ? 1.25 : 0) - .55 * n[i] * n[j]) * squash[i] * squash[j]);
        out.puffs.push_back(p);
        out.wide = std::max(out.wide, std::hypot(b.x, b.z) + b.r), out.tall = std::max(out.tall, b.y + b.r);
    }
    // The optical depth straight down, then what gets through.
    constexpr int side = Footprint::side;
    const float cell = 2 * out.wide / side;
    std::vector<float> depth(side * side), high(side * side);
    foot.reach = out.wide;
    for (const auto& p : out.puffs) {
        const float a = p.shape[0] + cell * cell / 12, b = p.shape[2], c = p.shape[5] + cell * cell / 12, det = a * c - b * b;
        const float x = (p.at[0] + out.wide) / cell - .5f, z = (p.at[2] + out.wide) / cell - .5f, far = 3 * std::sqrt(std::max(a, c)) / cell;
        for (int j = std::max(0, int(std::ceil(z - far))); j <= std::min(side - 1, int(z + far)); ++j)
            for (int i = std::max(0, int(std::ceil(x - far))); i <= std::min(side - 1, int(x + far)); ++i) {
                const float u = (float(i) - x) * cell, v = (float(j) - z) * cell;
                depth[j * side + i] += p.area / (6.2831853f * std::sqrt(det)) * std::exp(-.5f * (c * u * u - 2 * b * u * v + a * v * v) / det);
                high[j * side + i] = std::max(high[j * side + i], p.at[1] + std::sqrt(p.shape[3]));
            }
    }
    for (int k = 0; k < side * side; ++k) {
        const float hides = foot.hides[k] = 1 - std::exp(-depth[k]);
        out.hidden += hides * cell * cell, out.mean += hides * cell * cell * high[k];
    }
    out.mean /= out.hidden;
    return out;
}

const Grown& grown() {
    static const Grown all = [] {
        constexpr int count = int(std::size(kindsOfCloud));
        Grown out{std::vector<Weather::Model>(count), std::vector<Footprint>(count)};
        // The large ones first, so that none is left for the end.
        parallel(count, [&](int k) { out.models[count - 1 - k] = grow(count - 1 - k, out.footprints[count - 1 - k]); });
        return out;
    }();
    return all;
}
} // namespace

const std::vector<Weather::Model>& Weather::models() { return grown().models; }

// ---- Single clouds

// Slots along x and z of a tile, each with one cloud at most.
namespace {
constexpr int slotsX = 8, slotsZ = 6;
static_assert(slotsX * slotsZ == Weather::mostClouds);
// They overlap by chance, but less than Poisson says, since each has a slot.
double crowd(double c) { return 1 / (1 + .45 * c); }
}

std::vector<Weather::Air::Placed> Weather::Air::placed(const std::vector<Tile>& tiles) const {
    struct Slot { double x, z, area; float size, pick, turn; };
    std::vector<Slot> slots;
    std::vector<Vec> up;
    std::vector<double> winds;
    for (const Tile& t : tiles) {
        Random random{tupleHash({seed, t.face, t.x, t.z, 53})};
        const double n = double(t.count()) / 2, x = (double(t.x) + .5) / n - 1, z = (double(t.z) + .5) / n - 1;
        const auto [e, f] = edges(t.face, x, z);
        const double area = std::sqrt(dot(cross(e, f), cross(e, f))) / (n * n) / mostClouds;
        winds.push_back(wind(t.face, towards(t.face, x, z)));
        for (int k = 0; k < mostClouds; ++k) {
            const double a = (k % slotsX + random.uniform()) / slotsX, b = (k / slotsX + random.uniform()) / slotsZ;
            slots.push_back({(double(t.x) + a) / n - 1, (double(t.z) + b) / n - 1, area, float(random.uniform()), float(random.uniform()), float(random.normal(14))});
            up.push_back(towards(t.face, slots.back().x, slots.back().z));
        }
    }
    std::vector<float> cover(up.size()), thick(up.size());
    sky(up, 600, cover.data(), thick.data());
    const auto& models = Weather::models();
    std::vector<Placed> out;
    for (size_t k = 0; k < slots.size(); ++k) {
        const Slot& s = slots[k];
        // Clouds overlap by chance, so they need more area than they cover.
        const double c = std::min(.985f, cover[k]), wanted = s.area * -std::log(1 - c) * crowd(c);
        // Sizes differ, but less where the sky is full. Below some size there
        // are fewer clouds, not smaller ones.
        const double spread = 2.4 * (1 - .7 * c), smallest = 6e4;
        double area = wanted * std::exp(spread * (s.size - .5)) * (spread / (2 * std::sinh(spread / 2)));
        float pick = s.pick;
        if (area < smallest) {
            if (pick * smallest > area) continue;
            pick = float(pick * smallest / area), area = smallest;
        }
        // Of the models that can have this size, those as high as the weather
        // wants them are the most likely.
        float like[std::size(kindsOfCloud)], sum = 0;
        for (size_t m = 0; m < models.size(); ++m) {
            const float scale = std::sqrt(float(area) / models[m].hidden), fit = std::log(models[m].mean * scale / thick[k]) / .45f;
            like[m] = sum += scale < .72f || scale > 1.4f ? 0 : 1 / (1 + fit * fit * fit * fit) * (models[m].flat ? c > .7 ? 2 : 0 : 1);
        }
        size_t m = 0;
        if (sum > 0) while (m + 1 < models.size() && like[m] <= pick * sum) ++m;
        else m = area < models[0].hidden ? 0 : models.size() - 1;
        const Tile& t = tiles[k / mostClouds];
        // Clouds lie along the wind, one way or the other.
        out.push_back({int(k / mostClouds), t.face, uint32_t(m), s.x, s.z, up[k], float(std::sqrt(area / models[m].hidden)),
                       float(winds[k / mostClouds] + s.turn + (s.size > .5 ? 180 : 0))});
    }
    return out;
}

namespace {
// Where the ground ends below a cloud, from some of its heights. It may rise
// higher between them, and more so where they differ much.
struct Ridge {
    double low = 1e30, high = -1e30;
    void add(double y) { low = std::min(low, y), high = std::max(high, y); }
    double top() const { return high + .5 * (high - low) + 100; }
};
} // namespace

std::vector<Weather::Cloud> Weather::clouds(const Tile& tile) const {
    std::vector<Cloud> out;
    if (tile.level != cloudLevel) return out;
    const Vec origin = tile.origin();
    // A whole tile of heights costs as much as a hundred single ones.
    const auto ground = air->planet.surface(tile);
    const auto height = [&](double x, double z) { return ground.heightAt(std::clamp(x - tile.west(), 0., tile.size()), std::clamp(z - tile.north(), 0., tile.size())); };
    for (const auto& p : air->placed({tile})) {
        const double reach = .6 * models()[p.model].wide * p.scale;
        Ridge ridge;
        for (int k = 0; k < 9; ++k) ridge.add(height(p.x * Planet::side / 2 + (k % 3 - 1) * reach, p.z * Planet::side / 2 + (k / 3 - 1) * reach));
        const double base = std::max(air->base(p.up), ridge.top());
        out.push_back({p.model, small3(p.up * (Planet::radius + base) - origin), small3(p.up), p.scale, p.turn});
    }
    return out;
}

// ---- Fields of cloud

namespace {
constexpr int rim = 4, broad = Planet::cells + 2 * rim; // cells around a tile that shine into it
using Cells = std::vector<float>;

// Soft clouds spread over the sides of their cells and would hide more than
// they should. This finds the optical depths that hide as much as wanted.
Cells depthsOf(const Cells& cover) {
    // What reaches two places in each cell from the five around it.
    float share[2][5];
    for (int s = 0; s < 2; ++s)
        for (int d = 0; d < 5; ++d) share[s][d] = std::exp(-.5f * std::pow((d - 2 - (s ? .25f : -.25f)) / softness, 2.f)) / (softness * 2.5066283f);
    Cells depth(cover.size()), rows(2 * cover.size()), hides(cover.size());
    for (size_t k = 0; k < cover.size(); ++k) depth[k] = -std::log(1 - std::min(cover[k], .985f));
    for (int round = 0; round < 2; ++round) {
        for (int j = 0; j < broad; ++j)
            for (int s = 0; s < 2; ++s)
                for (int i = 2; i < broad - 2; ++i) {
                    float sum = 0;
                    for (int d = 0; d < 5; ++d) sum += share[s][d] * depth[j * broad + i + d - 2];
                    rows[(2 * j + s) * broad + i] = sum;
                }
        for (int j = 2; j < broad - 2; ++j)
            for (int i = 2; i < broad - 2; ++i) {
                float sum = 0;
                for (int s = 0; s < 4; ++s) {
                    float t = 0;
                    for (int d = 0; d < 5; ++d) t += share[s >> 1][d] * rows[(2 * (j + d - 2) + (s & 1)) * broad + i];
                    t = std::max(0.f, 1 - t / 256); // exp(-t)
                    for (int k = 0; k < 8; ++k) t *= t;
                    sum += 1 - t;
                }
                hides[j * broad + i] = sum / 4;
            }
        const int in = 3;
        for (int j = in; j < broad - in; ++j)
            for (int i = in; i < broad - in; ++i) {
                float a = 1e-6f, b = 1e-6f;
                for (int v = -1; v < 2; ++v)
                    for (int u = -1; u < 2; ++u) {
                        const int k = (j + v) * broad + i + u;
                        const float w = (u ? 1 : 2) * (v ? 1 : 2);
                        a += w * std::min(cover[k], .985f), b += w * hides[k];
                    }
                depth[j * broad + i] *= std::min(1.5f, a / b * (a / b));
            }
    }
    return depth;
}
} // namespace

// What single clouds hide of the cells of a tile and those around it.
void Weather::Air::paint(const Tile& tile, std::vector<float>& cover, std::vector<float>& thick) const {
    const int span = 1 << (tile.level - cloudLevel), per = tile.level - firstDeck + 2, n = broad * per;
    const int64_t count = Tile{0, cloudLevel}.count();
    std::vector<Tile> tiles;
    for (int64_t z = tile.z * span - 1; z <= (tile.z + 1) * span; ++z)
        for (int64_t x = tile.x * span - 1; x <= (tile.x + 1) * span; ++x) {
            const int64_t a = std::clamp(x, int64_t(0), count - 1), b = std::clamp(z, int64_t(0), count - 1);
            const Tile t{tile.face, cloudLevel, a, b};
            if (a != x && b != z) continue; // three tiles meet at a corner of the cube
            tiles.push_back(a != x ? t.neighbor(x < 0 ? 0 : 1) : b != z ? t.neighbor(z < 0 ? 2 : 3) : t);
        }
    std::vector<float> through(size_t(n) * n, 1), high(size_t(n) * n), sum(size_t(n) * n);
    const double cells = double(tile.count()) * Planet::cells / 2 * per; // for one step across the face
    const double west = (double(tile.x * Planet::cells - rim) * per - cells), north = (double(tile.z * Planet::cells - rim) * per - cells);
    for (const auto& p : placed(tiles)) {
        const auto [x, z] = p.face == tile.face ? std::array{p.x, p.z} : on(tile.face, p.up);
        const auto [e, f] = edges(tile.face, x, z);
        const auto axes = Planet::axes(p.face, {p.model, {}, small3(p.up), p.scale, p.turn});
        const auto& foot = grown().footprints[p.model];
        const auto& model = grown().models[p.model];
        // Steps through the footprint for one step along x and z.
        const double size = Footprint::side / (2. * foot.reach * p.scale * cells), reach = foot.reach * p.scale * cells;
        const float ux = float(dot(wide(axes[0]), e) * size), uz = float(dot(wide(axes[2]), e) * size), vx = float(dot(wide(axes[0]), f) * size), vz = float(dot(wide(axes[2]), f) * size);
        const double u = x * cells - west - .5, v = z * cells - north - .5, a = reach / std::sqrt(dot(e, e)) * 1.2, b = reach / std::sqrt(dot(f, f)) * 1.2;
        const float tall = model.mean * p.scale;
        for (int j = std::max(0, int(std::ceil(v - b))); j <= std::min(n - 1, int(std::floor(v + b))); ++j)
            for (int i = std::max(0, int(std::ceil(u - a))); i <= std::min(n - 1, int(std::floor(u + a))); ++i) {
                const float du = float(i - u), dv = float(j - v), s = ux * du + vx * dv + Footprint::side / 2, t = uz * du + vz * dv + Footprint::side / 2;
                if (s < 0 || t < 0 || s >= Footprint::side || t >= Footprint::side) continue;
                const float hides = foot.hides[int(t) * Footprint::side + int(s)];
                const size_t k = size_t(j) * n + i;
                through[k] *= 1 - hides, high[k] += hides * tall, sum[k] += hides;
            }
    }
    for (int j = 0; j < broad; ++j)
        for (int i = 0; i < broad; ++i) {
            float hides = 0, top = 0, all = 1e-6f;
            for (int k = 0; k < per * per; ++k) {
                const size_t at = size_t(j * per + k / per) * n + i * per + k % per;
                hides += 1 - through[at], top += high[at], all += sum[at];
            }
            cover[size_t(j) * broad + i] = hides / float(per * per), thick[size_t(j) * broad + i] = top / all;
        }
}

std::vector<Weather::Puff> Weather::deck(const Tile& tile) const {
    std::vector<Puff> out;
    if (tile.level < firstDeck) return out;
    constexpr int cells = Planet::cells;
    Cells cover(size_t(broad) * broad), thick(cover.size());
    const double half = double(tile.count()) * cells / 2; // cells for one step across the face
    const auto middle = [&](double i, double j) { return std::array{(double(tile.x) * cells + i) / half - 1, (double(tile.z) * cells + j) / half - 1}; };
    if (tile.level < 10) air->paint(tile, cover, thick);
    else if (tile.level < Air::firstMean) {
        std::vector<Vec> up;
        for (int j = 0; j < broad; ++j)
            for (int i = 0; i < broad; ++i) {
                const auto [x, z] = middle(i - rim + .5, j - rim + .5);
                up.push_back(towards(tile.face, x, z));
            }
        air->sky(up, tile.cell(), cover.data(), thick.data());
    } else
        for (int j = 0; j < broad; ++j)
            for (int i = 0; i < broad; ++i) {
                const auto [x, z] = middle(i - rim + .5, j - rim + .5);
                const auto m = air->mean(tile.level, tile.face, x, z);
                cover[size_t(j) * broad + i] = m.cover, thick[size_t(j) * broad + i] = m.thick;
            }
    if (*std::max_element(cover.begin(), cover.end()) < clear) return out;
    const Cells depth = depthsOf(cover);
    // How high the bases lie, on a coarser grid. Mountains lift the clouds
    // around them too.
    constexpr int grid = 16, wider = grid + 3;
    std::array<double, wider * wider> ground, base;
    const auto inside = air->planet.surface(tile);
    for (int k = 0; k < wider * wider; ++k) {
        const auto [x, z] = middle((k % wider - 1) * double(cells / grid), (k / wider - 1) * double(cells / grid));
        const Vec up = towards(tile.face, x, z);
        const int i = k % wider - 1, j = k / wider - 1, step = cells / grid;
        ground[k] = i >= 0 && j >= 0 && i <= grid && j <= grid ? inside.height[size_t(j * step) * (cells + 1) + i * step] : air->planet.surface(up, tile.cell());
        base[k] = air->base(up);
    }
    for (int j = 1; j < wider - 1; ++j)
        for (int i = 1; i < wider - 1; ++i) {
            Ridge ridge;
            for (int k = 0; k < 9; ++k) ridge.add(ground[(j + k / 3 - 1) * wider + i + k % 3 - 1]);
            base[j * wider + i] = std::max(base[j * wider + i], ridge.top());
        }
    const Vec origin = tile.origin();
    for (int j = 0; j < cells; ++j)
        for (int i = 0; i < cells; ++i) {
            const size_t k = size_t(j + rim) * broad + i + rim;
            if (cover[k] < clear) continue;
            const auto [x, z] = middle(i + .5, j + .5);
            auto [e, f] = edges(tile.face, x, z);
            e = e * (1 / half), f = f * (1 / half);
            const Vec up = towards(tile.face, x, z), n = cross(e, f);
            const double u = (i + .5) * grid / cells, v = (j + .5) * grid / cells, a = u - int(u), b = v - int(v);
            const double* h = &base[(int(v) + 1) * wider + int(u) + 1];
            const double low = (h[0] * (1 - a) + h[1] * a) * (1 - b) + (h[wider] * (1 - a) + h[wider + 1] * a) * b;
            // A slab of cloud is as thick as a bell curve that is .29 as wide.
            const double tall = thick[k], s = softness * softness;
            Puff p{{}, {}, float(depth[k] * std::sqrt(dot(n, n)))};
            const Small at = small3(up * (Planet::radius + low + tall / 2) - origin);
            for (int q = 0, c = 0; c < 3; ++c) {
                p.at[c] = at[c];
                for (int d = c; d < 3; ++d) p.shape[q++] = float(s * (e[c] * e[d] + f[c] * f[d]) + .29 * .29 * tall * tall * up[c] * up[d]);
            }
            out.push_back(p);
        }
    return out;
}

// ---- Weather

Weather::Weather(int64_t seed, const Planet& planet, const Vec& fair) : air(std::make_shared<const Air>(seed, planet, fair)) {}

double Weather::cover(const Vec& place, double cell) const {
    // A wide cell is the mean of smaller ones.
    const Vec up = unit(place), e = unit(cross(up, std::abs(up[1]) < .9 ? Vec{0, 1, 0} : Vec{1, 0, 0})), f = cross(up, e);
    const int n = int(rules::clip(std::ceil(cell / 10000), 1, 16));
    std::vector<Vec> places;
    for (int k = 0; k < n * n; ++k)
        places.push_back(unit(up + (e * ((k % n + .5) / n - .5) + f * ((k / n + .5) / n - .5)) * (cell / Planet::radius)));
    std::vector<float> all(places.size());
    air->sky(places, cell / n, all.data(), nullptr);
    double sum = 0;
    for (float c : all) sum += c;
    return sum / double(n * n);
}

void Weather::covers(const std::vector<Vec>& up, double cell, float* cover, float* thick) const { air->sky(up, cell, cover, thick); }

} // namespace parametric
