// Which kinds of clouds a place has, and at what height. The flow of
// weather.cpp has carried cold and warm air towards each other. Where they
// meet is a front, and it moves with the air on both sides. How far a place is
// from the front, on which side, and whether warm or cold air is moving in,
// decides most of what its sky looks like. ADR-025 has the reasons.
#include "air.h"

namespace parametric {

const char* Weather::name(Genus g) {
    constexpr const char* names[genera] = {"cirrus", "cirrocumulus", "cirrostratus", "altocumulus", "altostratus", "nimbostratus", "stratocumulus", "stratus", "cumulus", "cumulonimbus"};
    return names[g];
}
const char* Weather::name(State s) {
    constexpr const char* names[states] = {"high", "trades", "tropics", "polar", "warm-front", "warm-sector", "cold-front", "showers", "low", "storm"};
    return names[s];
}

namespace {
using Genus = Weather::Genus;
using State = Weather::State;

// Share of the sky that each kind covers in each kind of weather, as a mean
// over that weather. Those of the warm front come one after the other, see
// ahead(), and those of the storm go in rings, see storm().
constexpr float amounts[Weather::states][Weather::genera] = {
    //            Ci   Cc   Cs   Ac   As   Ns   Sc   St   Cu   Cb
    /* high    */ {.12f, .010f, .03f, .11f, .08f, 0, .11f, .04f, .09f, 0},
    /* trades  */ {.14f, .015f, .03f, .10f, .06f, 0, .08f, 0, .13f, .003f},
    /* tropics */ {.31f, .020f, .18f, .24f, .17f, .03f, .07f, 0, .10f, .05f},
    /* polar   */ {.17f, .010f, .11f, .09f, .19f, .10f, .16f, .10f, .01f, 0},
    /* w front */ {0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    /* sector  */ {.16f, .020f, .08f, .18f, .12f, 0, .17f, .08f, .07f, .012f},
    /* c front */ {.20f, 0, .35f, .10f, .45f, .25f, .25f, 0, .05f, .22f},
    /* showers */ {.08f, .005f, .03f, .13f, .12f, 0, .22f, 0, .17f, .010f},
    /* low     */ {.15f, 0, .40f, .06f, .30f, .58f, .15f, .20f, 0, .012f},
    /* storm   */ {0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
};
// How much more of each kind there is over the sea, from the same satellites
// that the shares over land follow, see tests/kinds.cpp.
//                                       Ci     Cc     Cs     Ac    As    Ns  Sc    St    Cu     Cb
constexpr float overSea[Weather::genera] = {1.04f, 1.04f, 1.04f, .82f, .75f, 1, 2.4f, 2.4f, 1.76f, 1};
// What belongs to the Earth and would differ on another body. The jets and the
// vortices are in weather.cpp and air.h, and the radius is that of the planet.
constexpr struct {
    float pole = 8000, tropics = 18000; // height in meters where weather ends
    float slope = 1 / 150.f;            // of a warm front
    // Optical depths. The limits of ISCCP are 3.6 and 23, and within them these
    // are choices.
    float depths[Weather::genera] = {.8f, 1, 2.5f, 3, 12, 20, 9, 12, 15, 90};
} earth;

// How far out on a bell curve a share of it lies, from a table.
F beyond(F share) {
    static const auto table = [] {
        std::array<float, 258> out{};
        for (int k = 0; k < 258; ++k) {
            const double p = rules::clip(k / 256., .0015, .9985);
            double lo = -4, hi = 4;
            for (int i = 0; i < 50; ++i) (std::erfc(-(lo + hi) / 2 * M_SQRT1_2) / 2 < p ? lo : hi) = (lo + hi) / 2;
            out[size_t(k)] = float(lo);
        }
        return out;
    }();
    F out;
    for (int k = 0; k < lanes; ++k) {
        const float x = std::min(std::max(share[k], 0.f), 1.f) * 256;
        const int i = int(x);
        out[k] = table[size_t(i)] + (x - float(i)) * (table[size_t(i) + 1] - table[size_t(i)]);
    }
    return out;
}
F over(F low, F high, F t) { return low + (high - low) * t; }
} // namespace

struct Weather::Air::Kinds {
    // Thousands of km to the nearest front, positive in cold air. How fast warm
    // air moves in there, from -1 to 1. How near the middle of a low and of a
    // high is.
    static constexpr int side = 192;
    std::vector<Four> fronts;
    // Where drops form in rising air, in meters above the ball, if the weather
    // knows how moist the air is.
    static constexpr int coarse = 96;
    std::vector<Four> drops;
    std::array<Wave, 2> bends;
    struct Band { Wave wave; float tall; };
    std::vector<Band> upper, middle, lower, towers; // tall is how strong each is
    std::array<Wave, 3> which, rags;
    Wave cells;

    explicit Kinds(const Air& air);
    void bend(const Air& air);
    void read(const Air& air, const Vec& up, Four& from, Four& front) const;
};

const Weather::Air::Kinds& Weather::Air::kinds() const {
    std::call_once(once, [&] { made = std::make_shared<const Kinds>(*this); });
    return *made;
}

Weather::Air::Kinds::Kinds(const Air& air) {
    const auto waves = [&](std::vector<Band>& to, double first, double last, double ratio, double fall, int layer) {
        for (double wave = first; wave > last; wave /= ratio) to.push_back({Wave(air.seed, wave, layer), float(std::pow(wave / first, fall))});
    };
    bends = {Wave(air.seed, 1100e3, 20), Wave(air.seed, 320e3, 20)};
    waves(upper, 1300e3, 5e3, 2.4, .3, 21), waves(middle, 900e3, 5e3, 2.4, .3, 22), waves(lower, 600e3, 3e3, 2.2, .22, 23), waves(towers, 420e3, 6e3, 2.2, .2, 24);
    which = {Wave(air.seed, 420e3, 25), Wave(air.seed, 260e3, 26), Wave(air.seed, 180e3, 27)}, cells = Wave(air.seed, 60e3, 28);
    rags = {Wave(air.seed, 50e3, 29), Wave(air.seed, 14e3, 29), Wave(air.seed, 4e3, 29)};

    // How far into cold air each place is, then where that is 0.
    constexpr int row = side + 2 * spare;
    std::vector<float> sides(size_t(6) * row * row);
    const auto place = [](int k) { return (k - spare + .5) / side * 2 - 1; };
    parallel(6 * row, [&](int line) {
        for (int i = 0; i < row; i += lanes) {
            F3 q;
            for (int k = 0; k < lanes; ++k) {
                const Four f = air.from(towards(line / row, place(std::min(i + k, row - 1)), place(line % row)));
                const float r = 1 / std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
                q.x[k] = f[0] * r, q.y[k] = f[1] * r, q.z[k] = f[2] * r;
            }
            const F s = air.cold(q, air.tones[1](q));
            for (int k = 0; k < lanes && i + k < row; ++k) sides[size_t(line) * row + i + k] = s[k];
        }
    });
    struct Foot { Small at; float warm; };
    std::vector<Foot> feet;
    for (int f = 0; f < 6; ++f)
        for (int j = spare; j < side + spare; ++j)
            for (int i = spare; i < side + spare; ++i) {
                const auto at = [&](int x, int z) { return sides[(size_t(f) * row + z) * row + x]; };
                const float a = at(i, j);
                for (int d = 0; d < 2; ++d) {
                    const float b = d ? at(i, j + 1) : at(i + 1, j);
                    if ((a > 0) == (b > 0)) continue;
                    const double t = a / (a - b), x = place(i) + (d ? 0 : t * 2 / side), z = place(j) + (d ? t * 2 / side : 0);
                    // The way into cold air, along the ground.
                    const auto [e, g] = edges(f, x, z);
                    const double ex = dot(e, e), eg = dot(e, g), gg = dot(g, g), u = at(i + 1, j) - at(i - 1, j), v = at(i, j + 1) - at(i, j - 1), det = ex * gg - eg * eg;
                    Vec into = e * ((u * gg - v * eg) / det) + g * ((v * ex - u * eg) / det);
                    into = into * (1 / std::sqrt(dot(into, into) + 1e-60));
                    const Vec up = towards(f, x, z);
                    const F3 w = air.flow({F{} + float(up[0]), F{} + float(up[1]), F{} + float(up[2])}, 0);
                    feet.push_back({small3(up), float(std::tanh((into[0] * w.x[0] + into[1] * w.y[0] + into[2] * w.z[0]) / .09))});
                }
            }
    // A front is of one kind for some hundred km.
    std::vector<float> warm(feet.size());
    parallel(int(feet.size()), [&](int k) {
        float sum = 0, all = 0;
        for (const auto& f : feet) {
            const float x = f.at[0] - feet[size_t(k)].at[0], y = f.at[1] - feet[size_t(k)].at[1], z = f.at[2] - feet[size_t(k)].at[2], far = (x * x + y * y + z * z) * float(1 / (130 * km * 130 * km));
            if (far < 9) sum += f.warm * std::exp(-.5f * far), all += std::exp(-.5f * far);
        }
        warm[size_t(k)] = sum / all;
    });
    // By latitude, or each place would have to look at all of them.
    std::vector<size_t> order(feet.size());
    std::iota(order.begin(), order.end(), size_t(0));
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return feet[a].at[1] < feet[b].at[1]; });
    constexpr float most = 2.6f; // thousand km
    fronts.resize(sides.size());
    parallel(6 * row, [&](int line) {
        for (int i = 0; i < row; ++i) {
            const Vec up = towards(line / row, place(i), place(line % row));
            const float unit = float(Planet::radius / 1e6), reach = most / unit;
            const auto first = std::lower_bound(order.begin(), order.end(), float(up[1]) - reach, [&](size_t a, float y) { return feet[a].at[1] < y; });
            const auto last = std::upper_bound(order.begin(), order.end(), float(up[1]) + reach, [&](float y, size_t a) { return y < feet[a].at[1]; });
            const auto away = [&](size_t k) {
                const float x = feet[k].at[0] - float(up[0]), y = feet[k].at[1] - float(up[1]), z = feet[k].at[2] - float(up[2]);
                return x * x + y * y + z * z;
            };
            float near = reach * reach;
            for (auto k = first; k != last; ++k) near = std::min(near, away(*k));
            near = std::sqrt(near) * unit;
            float sum = 0, all = 1e-9f;
            for (auto k = first; k != last; ++k) {
                const float off = (std::sqrt(away(*k)) * unit - near) / (.05f + .18f * near);
                if (off < 6) sum += std::exp(-off) * warm[*k], all += std::exp(-off);
            }
            float low = 0, high = 0;
            for (const auto& v : air.vortices) {
                const Vec d = up - v.center;
                const double far = std::sqrt(dot(d, d)) / v.core;
                const auto bell = [](double t) { return float(1 / ((1 + t * t) * (1 + t * t))); };
                if (v.kind == Vortex::High) high += bell(far / 1.7);
                else if (v.kind != Vortex::Storm) low += bell(far / 2) * (v.kind == Vortex::Low ? 1.f : .7f);
            }
            const size_t k = size_t(line) * row + i;
            fronts[k] = Four{sides[k] > 0 ? near : -near, sum / all, std::min(low, 1.f), std::min(high, 1.f)};
        }
    });
    bend(air);
    if (!air.look.spread) return;
    constexpr int wide = coarse + 2 * spare;
    drops.resize(size_t(6) * wide * wide);
    parallel(6 * wide, [&](int line) {
        for (int i = 0; i < wide; ++i) {
            const auto at = [](int k) { return (k - spare + .5) / coarse * 2 - 1; };
            // On the ground, which does not turn with the sky.
            const Vec up = towards(line / wide, at(i), at(line % wide));
            drops[size_t(line) * wide + i] = Four{float(air.planet.surface(up, 100e3) + air.look.rise * std::max(0.f, air.look.spread(up)))};
        }
    });
}

// A front changes its kind at some point along it, and the sky behind would
// change on a straight line from there. But the wind has carried that air on
// since then, further in some places than in others. So each place asks what the
// front was where its air has been, at the same distance from the front.
void Weather::Air::Kinds::bend(const Air& air) {
    constexpr int row = side + 2 * spare, steps = 6;
    constexpr float past = .30f / steps; // of the time that weather.cpp follows the air
    std::vector<Four> bent = fronts;
    parallel(6 * row, [&](int line) {
        for (int first = 0; first < row; first += lanes) {
            std::array<Vec, lanes> at;
            bool some = false;
            for (int k = 0; k < lanes; ++k) {
                const int i = std::min(first + k, row - 1);
                at[size_t(k)] = towards(line / row, (i - spare + .5) / side * 2 - 1, (line % row - spare + .5) / side * 2 - 1);
                const float d = fronts[size_t(line) * row + i][0];
                some |= d > 0 && d < 2.2f;
            }
            if (!some) continue;
            for (int s = 0; s < steps; ++s) {
                F3 p;
                for (int k = 0; k < lanes; ++k) p.x[k] = float(at[size_t(k)][0]), p.y[k] = float(at[size_t(k)][1]), p.z[k] = float(at[size_t(k)][2]);
                const F3 w = air.flow(p, 0);
                for (int k = 0; k < lanes; ++k) {
                    Vec& u = at[size_t(k)];
                    const Vec e = unit(cross({0, 1, 0}, u)), n = cross(u, e), v{w.x[k], w.y[k], w.z[k]};
                    const double h = 60 * km;
                    const auto front = [&](const Vec& p) { return double(Air::read(fronts, side, unit(p))[0]); };
                    Vec into = e * (front(u + e * h) - front(u - e * h)) + n * (front(u + n * h) - front(u - n * h));
                    into = into * (1 / std::sqrt(dot(into, into) + 1e-12));
                    // At the front itself, its own wind has just been asked.
                    u = unit(u - (v - into * dot(v, into)) * (past * rules::step(.05, .5, front(u))));
                }
            }
            for (int k = 0; k < lanes && first + k < row; ++k) {
                Four& to = bent[size_t(line) * row + first + k];
                if (to[0] > 0 && to[0] < 2.2f) to[1] = Air::read(fronts, side, at[size_t(k)])[1];
            }
        }
    });
    fronts = std::move(bent);
}

// Both maps at a place. Away from the edges of the cube they share one face and
// its two angles, which cost more than the rest.
void Weather::Air::Kinds::read(const Air& air, const Vec& up, Four& from, Four& front) const {
    for (int f = 0; f < 6; ++f) {
        const Face& g = faces[f];
        const double n = g.sn * up[g.n];
        if (n < .7) continue;
        const float x = float(std::atan(g.sx * up[g.x] / n) * (4 / M_PI)), z = float(std::atan(g.sz * up[g.z] / n) * (4 / M_PI));
        if (std::max(std::abs(x), std::abs(z)) > 1 - 4.f / side) continue;
        const auto look = [&](const std::vector<Four>& map, int side) {
            const float u = (x + 1) / 2 * float(side) + spare - .5f, v = (z + 1) / 2 * float(side) + spare - .5f;
            const int i = int(u), j = int(v), row = side + 2 * spare;
            const auto spline = [](float t, float* w) {
                const float r = 1 - t;
                w[0] = r * r * r / 6, w[1] = (3 * t * t * t - 6 * t * t + 4) / 6, w[3] = t * t * t / 6, w[2] = 1 - w[0] - w[1] - w[3];
            };
            float a[4], b[4];
            spline(u - float(i), a), spline(v - float(j), b);
            Four out{};
            for (int k = 0; k < 4; ++k) {
                const Four* m = &map[(size_t(f) * row + j - 1 + k) * row + i - 1];
                out += b[k] * (a[0] * m[0] + a[1] * m[1] + a[2] * m[2] + a[3] * m[3]);
            }
            return out;
        };
        from = look(air.map, Air::side), front = look(fronts, side);
        return;
    }
    from = air.from(up), front = Air::read(fronts, side, up);
}

void Weather::Air::columns(const std::vector<Vec>& up, double cell, Column* out, unsigned wanted) const {
    const Air& a = *this;
    const auto& kinds = a.kinds();
    const float ground = float(cell / Planet::radius);
    // The mean over the planet comes out near .6 without this.
    const F shift = look.kinds() ? beyond(F{} + float(look.cover)) - beyond(F{} + .6f) : F{};
    const bool stays = !look.kinds() || look.name == "fair"; // no other weather has come to the start
    for (size_t first = 0; first < up.size(); first += lanes) {
        const size_t n = std::min(size_t(lanes), up.size() - first);
        F3 p, q;
        F narrow, front, warm, low, high, away;
        for (size_t k = 0; k < lanes; ++k) {
            const Vec& at = up[first + std::min(k, n - 1)], u = a.turned(at), far = at - home;
            away[k] = float(std::sqrt(dot(far, far)));
            Air::Four f, g;
            kinds.read(a, u, f, g);
            p.x[k] = float(u[0]), p.y[k] = float(u[1]), p.z[k] = float(u[2]);
            q.x[k] = f[0], q.y[k] = f[1], q.z[k] = f[2], narrow[k] = f[3];
            front[k] = g[0], warm[k] = g[1], low[k] = g[2], high[k] = g[3];
        }

        // ---- The state. Each kind of weather covers those before it.
        const F t0 = a.tones[0](p), b0 = kinds.bends[0](q), b1 = kinds.bends[1](q);
        const F y = size(p.y) + .035f * b0 + .012f * b1; // no border follows a circle of latitude
        const F fair = stays ? 1 - airy::step(float(120 * km), float(700 * km), away) : F{};
        const F d = front + .07f * b0 + .035f * b1;
        warm += (.24f * b0 + .14f * b1) * airy::step(.05f, .40f, d);
        const F mild = airy::step(.36f, .56f, y), cold = airy::step(-.05f, .05f, d), comes = airy::step(-.35f, .35f, warm);
        F w[states]{};
        const auto put = [&](State s, F much) {
            for (F& x : w) x *= 1 - much;
            w[s] += much;
        };
        put(High, F{} + 1);
        put(Trades, 1 - airy::step(.36f, .46f, y));
        // The rain belt lies some degrees north of the equator, as on Earth.
        put(Tropics, clip(1.25f * bump((p.y - .10f - .05f * t0) / .14f), 0, 1));
        put(High, (1 - mild) * airy::step(.45f, .75f, high));
        put(Polar, airy::step(.84f, .93f, y));
        put(Showers, mild * (1 - comes) * cold * (1 - airy::step(1.3f, 1.9f, d)));
        put(WarmSector, mild * (1 - cold) * (1 - airy::step(.6f, 1.1f, -d)));
        put(WarmFront, mild * comes * cold * (1 - airy::step(1.35f, 1.5f, d)));
        // Its sheets begin where the front is at the ground. The storms ahead of it
        // stand in the sky of the warm sector.
        put(ColdFront, mild * (1 - comes) * airy::step(-.04f, 0, d) * (1 - airy::step(.10f, .20f, d)));
        put(Low, mild * airy::step(.45f, .8f, low));
        put(High, fair);

        // ---- What each state wants of each kind
        F want[genera]{};
        for (int s = 0; s < states; ++s)
            for (int g = 0; g < genera; ++g)
                if (amounts[s][g] > 0) want[g] += w[s] * amounts[s][g];
        // Warm air climbs over the cold air before it. The higher it is, the
        // thinner the cloud it leaves.
        if (any(w[WarmFront])) {
            const F f = w[WarmFront];
            const auto from = [&](float x, float y) { return airy::step(x, y, d); };
            const auto until = [&](float x, float y) { return 1 - airy::step(x, y, d); };
            want[Nimbostratus] += f * .93f * until(.30f, .40f);
            want[Altostratus] += f * .93f * from(.30f, .40f) * until(.55f, .68f);
            want[Cirrostratus] += f * .93f * from(.52f, .66f) * until(.84f, .97f);
            want[Cirrus] += f * .55f * from(.84f, .97f) * until(1.2f, 1.45f);
            want[Cirrocumulus] += f * .05f * from(.8f, .9f) * until(1.1f, 1.3f);
            want[Altocumulus] += f * .12f * from(.6f, .7f) * until(.9f, 1.1f);
            want[Stratus] += f * .40f * until(.25f, .37f);
            // A flat deck lies below the thick veil. Under the thin one the air
            // near the ground is still, and heaps begin only further out.
            want[Stratocumulus] += f * .60f * from(.35f, .45f) * until(.60f, .76f);
            want[Cumulus] += f * .07f * from(.95f, 1.2f);
        }
        F arms{}, eye{};
        for (const auto& v : a.vortices) {
            if (v.kind != Vortex::Storm) continue;
            const F x = p.x - float(v.center[0]), y = p.y - float(v.center[1]), z = p.z - float(v.center[2]), straight = root(x * x + y * y + z * z) / float(km);
            // Its shield is no perfect disk.
            const F far = straight * (1 + (.10f * b0 + .10f * b1) * airy::step(60, 300, straight));
            const F here = 1 - airy::step(850, 1100, far);
            if (!any(here)) continue;
            for (F& x : want) x *= 1 - here;
            put(Storm, here);
            const auto until = [&](float a, float b) { return here * (1 - airy::step(a, b, far)); };
            const F open = airy::step(18, 32, far);
            want[Cirrus] += until(700, 1000) * airy::step(420, 560, far) * .7f + .1f * until(900, 1050);
            want[Cirrostratus] += until(420, 600) * .93f * open;
            want[Altostratus] += until(260, 420) * airy::step(120, 180, far) * .6f;
            want[Nimbostratus] += until(130, 200) * .5f * open;
            want[Cumulus] += .2f * airy::step(200, 350, far) * here;
            want[Cumulonimbus] += open * (.9f * until(70, 110) + .10f * until(500, 800));
            eye += here * (1 - open);
            const Vec e = unit(cross({0, 1, 0}, v.center)), f = cross(v.center, e);
            for (int k = 0; k < lanes; ++k) {
                if (far[k] > 1100) continue;
                const Vec at{x[k], y[k], z[k]};
                arms[k] = float(1.3 * std::sin(2 * std::atan2(dot(at, f), dot(at, e)) + (v.center[1] > 0 ? 5.2 : -5.2) * std::log(far[k] + 40.)) * rules::step(60, 200, far[k]) * (1 - rules::step(600, 1000, far[k])));
            }
        }
        if (look.sea) {
            F sea;
            for (size_t k = 0; k < lanes; ++k) sea[k] = k < n ? look.sea(up[first + k]) : 0;
            for (int g = 0; g < genera; ++g) want[g] *= 1 + (overSea[g] - 1) * sea;
        }

        // ---- The sheets
        const auto thin = 1 - airy::step(.30f, .95f, y);
        const F tropopause = earth.pole + (earth.tropics - earth.pole) * thin, climb = most(d, F{}) * (1e6f * earth.slope), slant = w[WarmFront] / (w[WarmFront] + w[ColdFront] + w[Low] + .05f);
        // Storms rise until the air above is warmer than they are. That level lies
        // higher in the warm air before a front than behind it.
        const F ceiling = .97f * tropopause + 1500 * mild * airy::step(0, .06f, -d) * (1 - airy::step(.4f, .9f, -d));
        // Heaps start at one level, as in Air::base(), and end below one lid.
        F level = 1450 + airy::step(float(100 * km), float(1000 * km), away) * clip(250 + 330 * a.bases(p), -250, 750);
        if (!kinds.drops.empty())
            for (size_t k = 0; k < lanes; ++k) level[k] = std::max(300.f, Air::read(kinds.drops, Air::Kinds::coarse, up[first + std::min(k, n - 1)])[0] + .12f * (level[k] - 1450));
        const F lid = 900 * w[High] + 1300 * w[Trades] + 2400 * w[Tropics] + 700 * w[Polar] + 900 * w[WarmFront] + 1600 * w[WarmSector] + 2000 * w[ColdFront] + 2100 * w[Showers] + 1200 * w[Low] + 2200 * w[Storm];

        struct Sum { F known{}, all{}, hidden{}; };
        const auto add = [&](Sum& s, const Wave& wave, const F3& at, F tall, F length, bool cells) {
            const F seen = airy::step(2, 4.5, length / ground);
            s.all += tall * tall, s.hidden += tall * tall * (1 - seen * seen);
            if (any(tall * seen)) s.known += tall * seen * (cells ? wave.cells(at) : wave(at));
        };
        const auto fixed = [](const Wave& wave) { return F{} + float(wave.wave / Planet::radius); };
        const auto cover = [&](Sum& s, F wanted, F soft, F push) {
            s.hidden += soft * soft, s.all += soft * soft;
            const F c = share(((beyond(wanted) + shift) * root(s.all) + s.known + push) / root(s.hidden));
            return wanted < .004f ? F{} : c;
        };
        F covers[sheets]{};
        const auto part = [](F a, F all) { return a / (all + 1e-6f); };
        const F upper = clip(want[Cirrus] + want[Cirrocumulus] + want[Cirrostratus], 0, .985f);
        if (wanted >> Upper & 1 && any(upper > .004f)) {
            // Ice falls slowly and is drawn out along the wind for hours.
            const F veil = part(want[Cirrostratus], upper);
            Sum s;
            for (const auto& [wave, tall] : kinds.upper) {
                add(s, wave, q, tall * (wave.wave > 1e5 ? F{} + .6f : over(F{} + .6f, F{} + .15f, veil)), fixed(wave) / narrow, false);
            }
            covers[Upper] = cover(s, upper, over(F{} + .5f, F{} + .8f, veil), F{});
        }
        const F middle = clip(want[Altocumulus] + want[Altostratus] + want[Nimbostratus], 0, .985f);
        if (wanted >> Middle & 1 && any(middle > .004f)) {
            const F sheet = part(want[Altostratus] + want[Nimbostratus], middle);
            Sum s;
            for (const auto& [wave, tall] : kinds.middle) {
                const bool broad = wave.wave > 1e5;
                add(s, wave, broad ? q : p, tall * (broad ? F{} + .6f : over(F{} + .7f, F{} + .15f, sheet)), broad ? fixed(wave) / narrow : fixed(wave), false);
            }
            covers[Middle] = cover(s, middle, over(F{} + .3f, F{} + .7f, sheet), F{});
        }
        const F lower = clip(want[Stratocumulus] + want[Stratus] + want[Cumulus], 0, .985f);
        if (wanted >> Lower & 1 && any(lower > .004f)) {
            const F heaps = part(want[Cumulus], lower), sheet = part(want[Stratus], lower);
            Sum s;
            for (const auto& [wave, tall] : kinds.lower) add(s, wave, p, tall * (wave.wave > 1e5 ? .35f + .25f * sheet : over(.25f + .45f * heaps, F{} + .1f, sheet)), fixed(wave), false);
            // Cold air over warmer ground turns over in cells: rings of cloud
            // around clear air behind the front, and patches with clear rims
            // where a lid holds them down.
            add(s, kinds.cells, p, (.9f * w[Showers] - .5f * (w[Trades] + w[Polar] + w[High]) * (1 - fair)) * (1 - sheet), .6f * fixed(kinds.cells), true);
            covers[Lower] = cover(s, lower, over(F{} + .3f, F{} + .8f, sheet), -4 * eye);
        }
        const F tower = clip(want[Cumulonimbus], 0, .985f);
        if (wanted >> Towers & 1 && any(tower > .004f)) {
            Sum s;
            for (const auto& [wave, tall] : kinds.towers) add(s, wave, p, tall * (F{} + .6f), fixed(wave), false);
            covers[Towers] = cover(s, tower, F{} + .15f, arms);
        }

        // ---- One kind for each sheet at a place
        // The borders between kinds are ragged, or they would show as lines.
        const F rag = .30f * kinds.rags[0](p) + .16f * kinds.rags[1](p) + .08f * kinds.rags[2](p);
        F patch[Towers];
        for (int i = 0; i < Towers; ++i) patch[i] = share((kinds.which[size_t(i)](i == Lower ? p : q) + rag) * .944f);
        for (size_t k = 0; k < n; ++k) {
            Column& c = out[first + k];
            int s = 0;
            for (int i = 1; i < states; ++i) if (w[i][k] > w[s][k]) s = i;
            c.state = State(s), c.weight = w[s][k];
            c.front = 1000 * d[k], c.warm = warm[k], c.pressure = high[k] - low[k];
            // Each kind gets its part of the sheet, in patches.
            const auto pick = [&](Sheet at, std::initializer_list<Genus> of) {
                float all = 0;
                for (Genus g : of) all += want[g][k];
                float left = patch[at][k] * all;
                for (Genus g : of) if ((left -= want[g][k]) <= 0 && want[g][k] > 0) return g;
                return *(of.end() - 1);
            };
            const float top = tropopause[k], base = level[k], part = slant[k];
            auto& l = c.layers;
            const auto set = [&](Sheet at, Genus g, float from, float to) { l[at] = {g, covers[at][k], from, to, earth.depths[g], uint8_t(!look.of.empty() ? 2 : g <= Cirrostratus)}; };
            const Genus high = pick(Upper, {Cirrus, Cirrocumulus, Cirrostratus}), mid = pick(Middle, {Altocumulus, Altostratus, Nimbostratus}), deep = pick(Lower, {Stratocumulus, Stratus, Cumulus});
            // The sun shines through the thin end of a veil.
            const float thinner = 1 - .68f * part * rules::step(.62, .92, d[k]);
            const float veil = std::max(.56f * top, climb[k]) * part + .62f * top * (1 - part);
            if (high == Cirrus) {
                // Let banks rise and fall with the same broad bends as the
                // weather fronts. The layer follows the wind across tiles,
                // even where the tropical tropopause is nearly level.
                const float bend = .7f * b1[k] + .3f * b0[k];
                const float ice = top * (.78f - .16f * rules::step(-1.65, 1.65, bend));
                set(Upper, high, ice, ice + 1500);
            } else if (high == Cirrocumulus) set(Upper, high, .70f * top, .70f * top + 300);
            else set(Upper, high, veil, std::max(veil + 1200, .72f * top));
            if (high == Cirrostratus) l[Upper].depth *= thinner;
            const float slab = std::clamp(climb[k], 2100.f, .42f * top) * part + .27f * top * (1 - part);
            if (mid == Altocumulus) set(Middle, mid, .30f * top, .30f * top + 450);
            else if (mid == Altostratus) set(Middle, mid, slab, slab + 1800 + 800 * part);
            else set(Middle, mid, 900 + std::min(.5f * climb[k] * part, 900.f), .55f * top);
            if (deep == Stratus) set(Lower, deep, 450, 850);
            else if (deep == Stratocumulus) set(Lower, deep, base, base + 450);
            else set(Lower, deep, base, base + lid[k]);
            set(Towers, Cumulonimbus, base, ceiling[k]);
            // Rain clouds fill the air from near the ground up, and leave room
            // for nothing but shreds of stratus. Towers leave none at all.
            const float rain = mid == Nimbostratus ? 1 - l[Middle].cover : 1, dry = 1 - l[Towers].cover;
            l[Upper].cover *= high == Cirrocumulus ? rain * dry : 1;
            l[Middle].cover *= dry;
            l[Lower].cover *= dry * (deep == Stratus ? 1 : rain);
        }
    }
}

Vec Weather::Air::example(State state, float front) const {
    constexpr int count = 60000;
    std::vector<Vec> up;
    for (int k = 0; k < count; ++k) {
        const double y = 1 - (2 * k + 1.) / count, r = std::sqrt(1 - y * y), a = k * M_PI * (3 - std::sqrt(5.));
        up.push_back({r * std::cos(a), y, r * std::sin(a)});
    }
    std::vector<Column> all(up.size());
    parallel(count / 1000, [&](int part) {
        const std::vector<Vec> some(up.begin() + part * 1000, up.begin() + (part + 1) * 1000);
        columns(some, 30000, &all[size_t(part) * 1000], 0);
    });
    size_t best = 0;
    double most = -1;
    for (size_t k = 0; k < up.size(); ++k) {
        const Column& c = all[k];
        if (c.state != state) continue;
        double good = c.weight;
        // Ahead of a warm front all of its clouds are in sight, and the longer
        // fronts are those next to a low.
        if (state == WarmFront) good *= std::max(0.f, c.warm) * std::exp(-std::pow((c.front - (front ? front : 550)) / 80, 2)) * (.3 + std::min(.3f, std::max(0.f, -c.pressure)));
        if (state == ColdFront) good *= std::max(0.f, -c.warm) * std::exp(-std::pow((c.pressure + .15) / .1, 2)) * std::exp(-std::pow((c.front + 20) / 30, 2));
        if (state == Low) good *= -c.pressure;
        if (state == High) good *= std::max(0.f, c.pressure);
        if (state == WarmSector) good *= std::exp(-std::pow((c.front + 350) / 150, 2));
        if (state == Showers) good *= std::exp(-std::pow((c.front - 600) / 200, 2)) * std::max(0.f, -c.warm);
        if (state == Trades || state == Tropics || state == Polar) good *= std::exp(-std::pow((std::abs(up[k][1] - (state == Tropics ? .10 : 0)) - (state == Trades ? .3 : state == Polar ? .96 : 0)) / .03, 2));
        if (state == Storm)
            for (const auto& v : vortices)
                if (v.kind == Vortex::Storm) good = std::max(good, 2 * std::exp(-std::pow((std::sqrt(dot(up[k] - v.center, up[k] - v.center)) / km - 160) / 40, 2)));
        if (good > most) most = good, best = k;
    }
    return up[best];
}

double Weather::Air::towers(const Vec& up) const {
    // The mean around a place, since single towers are smaller than its cells.
    const Vec e = unit(cross(up, std::abs(up[1]) < .999 ? Vec{0, 1, 0} : Vec{1, 0, 0})), f = cross(up, e);
    std::vector<Vec> near;
    for (int k = 0; k < lanes; ++k) near.push_back(unit(up + (e * (k % 4 - 1.5) + f * (k / 4 - 1.5)) * (35 * km)));
    Column c[lanes];
    columns(near, 60000, c, 1 << Towers);
    double sum = 0;
    for (const Column& x : c) sum += x.layers[Towers].cover / lanes;
    return sum;
}

// ---- Weather by name

namespace {
// A name, the weather it means, and how far into the cold air.
struct Named { const char* name; State state; float front; };
constexpr Named named[] = {
    {"high", Weather::High, 0}, {"trades", Weather::Trades, 0}, {"tropics", Weather::Tropics, 0}, {"polar", Weather::Polar, 0},
    {"warm-front", Weather::WarmFront, 780}, {"warm-sector", Weather::WarmSector, 0}, {"cold-front", Weather::ColdFront, 0},
    {"showers", Weather::Showers, 0}, {"low", Weather::Low, 0}, {"storm", Weather::Storm, 0},
    {"overcast", Weather::WarmFront, 180}, {"wisps", Weather::WarmFront, 1080}, {"thunderstorm", Weather::WarmSector, 0}};
} // namespace

bool Weather::knows(const std::string& name) {
    if (name == "today" || name == "fair") return true;
    for (const auto& n : named) if (name == n.name) return true;
    return false;
}

// Turns the sky until weather of that name is above the start, north staying
// north.
void Weather::Air::face(const std::string& name) {
    for (const auto& n : named) {
        if (name != n.name) continue;
        const auto compass = [](const Vec& up) {
            const Vec e = unit(cross(up, {0, 1, 0}));
            return std::array<Vec, 3>{e, cross(e, up), up};
        };
        const auto to = compass(name == "thunderstorm" ? beforeStorms() : example(n.state, n.front)), at = compass(home);
        for (int i = 0; i < 3; ++i) turn[size_t(i)] = at[0] * to[0][size_t(i)] + at[1] * to[1][size_t(i)] + at[2] * to[2][size_t(i)];
    }
}

} // namespace parametric
