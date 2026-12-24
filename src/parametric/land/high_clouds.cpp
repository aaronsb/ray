#include "high_clouds.h"
#include "air.h"

namespace parametric {
namespace {
using Puff = HighClouds::Puff;
using Column = Weather::Column;
using Layer = Weather::Layer;

// The share of its cell that a layer hides.
float hidden(const Layer& l) { return std::min(.999f, l.cover * (1 - std::exp(-l.depth))); }
// The depth of a cell that hides as much. Where a layer is closed it has its
// true depth, which tells how dark it is below.
float depthOf(float hides, float cover, float depth) {
    const float even = -std::log(1 - hides), closed = std::clamp((cover - .85f) / .13f, 0.f, 1.f);
    return even + (std::max(even, depth) - even) * closed * closed;
}
// Of what a layer hides, the part that is a smooth veil close by. Streaks and
// rolls leave gaps between them, and only where they are dense does a veil fill
// these. As an optical depth.
float veilOf(const Layer& l) {
    const float all = -std::log(1 - hidden(l));
    if (l.genus == Weather::Cirrus) return .55f * l.cover * all;
    if (l.genus == Weather::Cirrocumulus || l.genus == Weather::Altocumulus) return .45f * l.cover * l.cover * all;
    return all;
}

// The ways along the wind, across it and up.
struct Spot { Vec along, across, up; };

void put(std::vector<Puff>& out, const Vec& at, const std::array<Vec, 3>& axes, float a, float b, float c, float depth, uint8_t substance) {
    Puff p{};
    for (int i = 0, k = 0; i < 3; ++i) {
        p.at[i] = float(at[size_t(i)]);
        for (int j = i; j < 3; ++j)
            p.shape[k++] = float(a * a * axes[0][size_t(i)] * axes[0][size_t(j)] + b * b * axes[1][size_t(i)] * axes[1][size_t(j)] + c * c * axes[2][size_t(i)] * axes[2][size_t(j)]);
    }
    p.area = depth * 6.2831853f * a * b; // seen from above
    p.substance = substance, p.heap = false;
    out.push_back(p);
}
} // namespace

namespace {
Vec aside(const Vec& up, const Vec& way, double far) { return unit(up + way * (far / Planet::radius)); }
}

// The low, dark and uneven cloud on which a family stands, from one storm to
// the next.
void HighClouds::bank(const Tile& t, const Weather::Thunderstorm& s, std::vector<Puff>& out) const {
    const Vec origin = t.origin(), way = s.next - s.up, up = s.up;
    const double length = std::sqrt(dot(way, way)) * Planet::radius;
    const Vec along = length > 1 ? unit(way - up * dot(way, up)) : source.wind(up), across = cross(up, along);
    Random random{tupleHash({int64_t(s.up[0] * 1e9), int64_t(s.up[2] * 1e9), 64})};
    // Heaps of little energy, close together, in the gap that the bodies leave.
    const double body = .8 * (s.top - s.base), from = body, to = length - body, apart = t.level == finest ? 1100 : t.level < lastStorm ? 2200 : 6500;
    const auto& heaps = Weather::models();
    const int rows = t.level < lastStorm ? 3 : 1;
    for (double x = from; x < to; x += apart)
        for (int row = 0; row < rows; ++row) {
            const double end = std::min({1., (x - from) / 4000 + .25, (to - x) / 4000 + .25});
            // Most of them are low, and one here and there tries to rise.
            const double energy = random.uniform(), size = random.uniform(.8, 1.15) * apart / 1100 * end;
            const auto& m = heaps[size_t(energy < .72 ? 12 + int(3 * random.uniform()) : energy < .93 ? 15 : 16)];
            const double z = (row - (rows - 1) / 2.) * 2300 + random.normal(650) + 1300 * std::sin(x / 8000.);
            const Vec at = aside(aside(up, along, x + random.normal(.2 * apart)), across, z);
            const Vec e = source.wind(at);
            stamp(out, m, at * (Planet::radius + s.base) - origin, at, e, random.uniform(-25, 25) + (random.uniform() < .5 ? 180 : 0), std::min(size, 2.2), t.level == finest ? 420 : t.level < lastStorm ? 40 : 6, s.substance);
        }
}

// Puts one heap of the weather into a tile, from its largest puffs alone where it
// is far away. These then stand for all, so they are denser.
void HighClouds::stamp(std::vector<Puff>& out, const Weather::Model& m, const Vec& foot, const Vec& up, const Vec& wind, double turn, double scale, size_t most, uint8_t substance) const {
    const Vec side = cross(up, wind), a = wind * std::cos(turn * M_PI / 180) + side * std::sin(turn * M_PI / 180);
    const std::array<Vec, 3> axes{a, up, cross(a, up)};
    const size_t step = std::max<size_t>(1, m.puffs.size() / most);
    for (size_t k = 0; k < std::min(most, m.puffs.size()); ++k) {
        // The bodies come first in a model, and then their buds.
        const auto& p = m.puffs[k < most / 3 ? k : k * step];
        Puff q{};
        const Vec at = foot + (axes[0] * p.at[0] + axes[1] * p.at[1] + axes[2] * p.at[2]) * scale;
        for (int i = 0, c = 0; i < 3; ++i) {
            q.at[i] = float(at[size_t(i)]);
            for (int j = i; j < 3; ++j, ++c) {
                double sum = 0;
                for (int u = 0, n = 0; u < 3; ++u)
                    for (int v = u; v < 3; ++v, ++n) sum += p.shape[n] * (axes[size_t(u)][size_t(i)] * axes[size_t(v)][size_t(j)] + (u == v ? 0 : axes[size_t(v)][size_t(i)] * axes[size_t(u)][size_t(j)]));
                q.shape[c] = float(sum * scale * scale);
            }
        }
        q.area = float(p.area * scale * scale), q.substance = substance, q.heap = true;
        out.push_back(q);
    }
}

namespace {
// One tower of a storm: where it stands along the row and beside it, how high
// it is as a share of the storm, how wide, its age, and its model.
struct Cell {
    double x, z, high, wide, age, turn;
    const Weather::Model* model;
    // Well inside it, where nothing of a neighbor would show.
    bool hides(double px, double pz, double y) const {
        const double c = std::cos(turn), s = std::sin(turn), u = (px - x) * c + (pz - z) * s, v = (pz - z) * c - (px - x) * s;
        return y < .6 * high && std::pow(u / (.42 * wide), 2) + std::pow(v / (.28 * wide), 2) < 1;
    }
};
constexpr double towerWide = 4300; // the reach of the models of towers

// A storm is a row of cells on one base. New ones form at one end, and they are
// low. The row rises from there to the highest, which alone gets through the
// anvil, and behind it the old ones sink. Low young towers stand before the row,
// where the warm air goes in, and two high ones behind it. Highest first.
std::vector<Cell> cellsOf(const Weather::Thunderstorm& s) {
    Random random{tupleHash({int64_t(s.up[0] * 1e9), int64_t(s.up[2] * 1e9), 68})};
    const double tall = s.top - s.base;
    const int count = std::max(3, (s.line ? 5 : 4) + int(1.999 * random.uniform()) - (s.age < .3 ? 1 : 0)), peak = int(.6 * (count - 1) + .5);
    std::vector<Cell> out;
    const auto add = [&](double x, double z, double high, double t) {
        const auto& model = Weather::towers()[(s.model + out.size()) % 3];
        out.push_back({(x + random.normal(.03)) * tall, (z + random.normal(.05)) * tall, high, towerWide * tall / model.tall * (.62 + .52 * std::min(high, 1.)), std::clamp(s.age * (.45 + .85 * t), 0., 1.), random.normal(.35) + (out.size() % 2 ? M_PI : 0), &model});
    };
    const double apart = .43;
    for (int k = 0; k < count; ++k) {
        const double up = double(k) / peak, down = double(k - peak) / std::max(1, count - 1 - peak);
        add((k - (count - 1) / 2.) * apart, 0, k == peak ? 1 + 1300 / std::max(tall, 6000.) : (k < peak ? .52 + .40 * std::pow(up, 1.3) : .92 - .22 * down) * random.uniform(.92, 1.05), double(k) / (count - 1));
    }
    for (int k = 0; k < count - 1; ++k) add((k + .5 - (count - 1) / 2.) * apart, .40, random.uniform(.32, .56), .1);
    for (int k = 0; k < 2; ++k) add((peak - (count - 1) / 2. + k - .5) * apart, -.40, random.uniform(.70, .88), .8);
    std::sort(out.begin(), out.end(), [](const Cell& a, const Cell& b) { return a.high > b.high; });
    return out;
}
} // namespace

void HighClouds::raise(const Tile& t, const Weather::Thunderstorm& s, std::vector<Puff>& out) const {
    const Vec wind = source.wind(s.up), origin = t.origin(), foot = s.up * (Planet::radius + s.base) - origin, beside = s.ahead;
    const double tall = s.top - s.base, lean = .22; // downwind, for each meter up
    const auto cells = cellsOf(s);
    // Drops have a hard edge and ice a soft one. A cloud freezes from its top,
    // and as it ages. What is ice loses its small bulges and swells.
    Random frost{tupleHash({int64_t(s.up[0] * 1e9), int64_t(s.up[2] * 1e9), 65})};
    const uint8_t frozen = s.substance == 0 ? 1 : s.substance; // drops become ice, and dust stays dust
    // From afar the largest puffs stand for all.
    const size_t most = t.level == finest ? 9000 : t.level < lastStorm ? 240 : 26;
    for (size_t n = 0; n < cells.size(); ++n) {
        const Cell& cell = cells[n];
        const auto& model = *cell.model;
        const double broad = cell.wide / towerWide, high = cell.high * tall / model.tall, fades = rules::step(.7, 1.05, cell.age), size = std::sqrt(broad * high);
        const Vec along = s.axis * std::cos(cell.turn) + beside * std::sin(cell.turn), across = beside * std::cos(cell.turn) - s.axis * std::sin(cell.turn);
        const std::array<Vec, 3> axes{along, s.up, across};
        const Vec stands = foot + s.axis * cell.x + beside * cell.z;
        for (size_t k = 0; k < std::min(most, model.puffs.size()); ++k) {
            auto p = model.puffs[k];
            const double chance = frost.uniform(), rare = frost.uniform(), up = p.at[1] / model.tall;
            // The models lean, and here all lean the same way. No skirt around
            // the foot, and no arm that sticks out further up.
            p.at[0] -= .22f * (p.at[1] - .4f * model.tall);
            if (std::hypot(p.at[0] / 1.35, p.at[2] / .8) > (.58 + .2 * std::min(up, .5) - .5 * std::max(0., up - .7)) * towerWide) continue;
            const Vec from = axes[0] * (broad * p.at[0]) + axes[1] * (high * p.at[1]) + axes[2] * (broad * p.at[2]);
            const double x = cell.x + dot(from, s.axis), z = cell.z + dot(from, beside), y = up * cell.high;
            bool buried = false;
            for (size_t o = 0; o < n && !buried; ++o) buried = cells[o].hides(x, z, y);
            if (buried) continue;
            const double soft = rules::step(.55, 1.15, y + 1.1 * (cell.age - .45));
            const bool ice = chance < soft;
            if (ice) {
                const double wide = std::cbrt(double(p.shape[0]) * p.shape[3] * p.shape[5]);
                if (wide < 180. * 180 && t.level == finest && rare < .75) continue;
                for (float& c : p.shape) c *= float(1 + 1.4 * soft);
                p.area *= float((1 - .75 * fades) * (1 + .4 * soft));
            } else p.area *= float(1 - .5 * fades);
            Puff q{};
            const Vec at = stands + from + wind * (lean * y * tall);
            for (int i = 0, c = 0; i < 3; ++i) {
                q.at[i] = float(at[size_t(i)]);
                for (int j = i; j < 3; ++j, ++c) {
                    double sum = 0;
                    for (int u = 0, m = 0; u < 3; ++u)
                        for (int v = u; v < 3; ++v, ++m) sum += p.shape[m] * (axes[size_t(u)][size_t(i)] * axes[size_t(v)][size_t(j)] + (u == v ? 0 : axes[size_t(v)][size_t(i)] * axes[size_t(u)][size_t(j)]));
                    q.shape[c] = float(sum * size * size); // round, however low the cell is
                }
            }
            q.area = float(p.area * size * size), q.substance = ice ? frozen : s.substance, q.heap = true;
            out.push_back(q);
        }
    }
    // One flat base for all of them, which reaches out as a shelf where the warm
    // air goes in.
    const auto puff = [&](const Vec& at, double wide, double deep, double thick, double depth) {
        put(out, at, {s.axis, beside, s.up}, float(wide), float(deep), float(thick), float(depth), s.substance), out.back().heap = true;
    };
    Random random{tupleHash({int64_t(s.up[0] * 1e9), int64_t(s.up[2] * 1e9), 63})};
    const int shelf = t.level == finest ? 4 : 1;
    double row = 0;
    for (const Cell& cell : cells) {
        row = std::max(row, std::abs(cell.x));
        for (int k = 0; k < shelf; ++k) {
            const double part = shelf > 1 ? (k - 1.5) * .28 : 0;
            puff(foot + s.axis * (cell.x + part * cell.wide) + beside * (cell.z + random.normal(.10) * cell.wide) + s.up * (.035 * tall), (shelf > 1 ? .15 : .30) * cell.wide, .17 * cell.wide, .010 * tall, 5);
        }
    }
    for (int k = 0; k < (t.level == finest ? 44 : 6); ++k)
        puff(foot + s.axis * (row * (2 * std::fmod(k * .61803398875, 1.) - 1)) + beside * (tall * (.55 + random.normal(.06))) + s.up * (tall * (.03 + random.normal(.012))), (t.level == finest ? .055 : .16) * tall, .045 * tall, .016 * tall, 3);
    // Behind them a layer trails off, half as high, with light rain below it.
    const double old = rules::step(.25, .6, s.age);
    const int sheets = t.level == finest ? 40 : t.level < lastStorm ? 14 : 5;
    for (int k = 0; k < sheets && old > 0; ++k) {
        const double u = (k + .5) / sheets, slot = 2 * std::fmod(k * .61803398875 + .5, 1.) - 1, wide = tall * .24 * std::sqrt(40. / sheets);
        const Vec below = foot - beside * (tall * (.35 + 1.9 * std::pow(u, 1.2))) + s.axis * (row * slot * (1 - .3 * u)), at = below + s.up * (tall * (.36 + .06 * u + random.normal(.035)));
        put(out, at, {s.axis, beside, s.up}, float(1.3 * wide), float(wide), float(tall * (.085 - .055 * u)), float(old * (1.7 * std::pow(1 - u, 1.3) + .12) * std::exp(random.normal(.55))), frozen);
        if (k % 3 == 0 && u < .75) put(out, below - s.up * (.45 * s.base), {s.axis, beside, s.up}, float(1.3 * wide), float(wide), float(.35 * s.base), float(.10 * old * (1 - u)), s.substance);
    }
    // At the top the air can rise no further and spreads into a sheet. It is flat
    // above, and leaves the tower downwind as a fan of streaks, each of its own
    // length, that end 40 to 80 km away in fibers of ice.
    const Cell& peak = cells[0];
    const Vec crown = foot + s.axis * peak.x + beside * peak.z + wind * (lean * tall), side = cross(s.up, wind);
    const double spread = rules::step(.30, .85, s.age), fades = rules::step(.7, 1.05, s.age); // none while it still grows
    if (spread > 0) {
        const double reach = tall * (1.2 + 7.5 * spread * random.uniform(.65, 1) * s.anvil);
        const int streaks = t.level == finest ? 15 : t.level < lastStorm ? 7 : 4, parts = t.level == finest ? 16 : t.level < lastStorm ? 10 : 6;
        for (int n = 0; n < streaks; ++n) {
            const double q = streaks > 1 ? 2. * n / (streaks - 1) - 1 : 0, turn = .27 * q + random.normal(.03), length = reach * random.uniform(.5, 1) * (1 - .35 * q * q), strong = std::exp(random.normal(.35)) * (1 - .45 * q * q);
            const Vec way = wind * std::cos(turn) + side * std::sin(turn), across = side * std::cos(turn) - wind * std::sin(turn);
            for (int k = 0; k < parts; ++k) {
                const double u = (k + random.uniform(.2, .8)) / parts, x = length * std::pow(u, 1.45), far = x / reach;
                const double thick = tall * (.022 * std::exp(-5 * far) + .006), wide = tall * (.050 + .11 * far) * std::sqrt(15. / streaks), long_ = std::max(wide, .8 * length * std::pow(u, .45) / parts * 1.45);
                const double depth = (2.6 * std::exp(-7 * far) + .95 * std::pow(1 - .93 * x / length, 1.3)) * strong * s.anvil * spread * (1 - .45 * fades) * std::exp(random.normal(.12));
                put(out, crown + way * (x - .05 * tall) + side * (.24 * tall * q) + s.up * (tall * (1 + .003 * random.normal(1)) - 1.6 * thick), {way, across, s.up}, float(long_), float(wide), float(thick), float(depth), frozen);
            }
        }
    }
    // Rain hangs from the base of the higher cells and fades on its way down.
    const int curtains = t.level == finest ? 14 : t.level < lastStorm ? 4 : 1;
    for (const Cell& cell : cells) {
        if (cell.high < .8 || cell.age > .95) continue; // not yet, or rained out
        for (int k = 0; k < curtains; ++k) {
            const double r = std::sqrt((k + .5) / curtains), a = 2.399963 * k, x = cell.x + cell.wide * .5 * r * std::cos(a), z = cell.z + cell.wide * .34 * r * std::sin(a), strong = std::exp(random.normal(.5)) * (1.15 - .7 * r);
            for (int part = 0; part < 3; ++part) {
                const double down = s.base * (.12 + .27 * part);
                const float wide = float(cell.wide * .15 * std::sqrt(14. / curtains));
                put(out, foot + s.axis * x + beside * z - wind * (.12 * down) - s.up * down, {s.axis, beside, s.up}, wide, wide, float(.17 * s.base), float(strong * (part == 0 ? .30 : part == 1 ? .19 : .08)), s.substance);
            }
        }
    }
}

std::vector<Puff> HighClouds::tile(const Tile& t) const {
    std::vector<Puff> out;
    if (t.level < finest) return out;
    const Vec origin = t.origin();
    const double half = double(t.count()) * Planet::cells / 2; // cells of the tile for one step across the face
    const auto up = [&](double i, double j) { return towards(t.face, (double(t.x) * Planet::cells + i) / half - 1, (double(t.z) * Planet::cells + j) / half - 1); };
    // Cells of the finest tiles are as wide as those one level up, since the
    // noise of high layers ends at some kilometers.
    const int step = t.level == finest ? 2 : 1, n = Planet::cells / step;
    const double cell = t.cell() * step;

    // A wide cell is the mean of several places, or a front would fall between.
    const int each = std::clamp(int(std::ceil(cell / 20e3)), 1, 8);
    std::vector<Vec> places;
    for (int j = 0; j < n * each; ++j)
        for (int i = 0; i < n * each; ++i) places.push_back(up((i + .5) / each * step, (j + .5) / each * step));
    std::vector<Column> all(places.size());
    source.layers(places, cell / each, all.data());

    const bool near = t.level == finest;
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const Vec u = up((i + .5) * step, (j + .5) * step);
            auto [e, f] = edges(t.face, (double(t.x) * Planet::cells + (i + .5) * step) / half - 1, (double(t.z) * Planet::cells + (j + .5) * step) / half - 1);
            const float wide = float(std::sqrt(std::sqrt(dot(e, e) * dot(f, f))) * step / half);
            e = unit(e), f = unit(f - e * dot(e, f));
            for (int s = 0; s < Weather::sheets; ++s) {
                if (s == Weather::Towers && source.storms) continue; // they stand on their own
                float depth = 0, base = 0, top = 0, cover = 0, deep = 0, best = 0;
                uint8_t substance = 0;
                for (int b = 0; b < each; ++b)
                    for (int a = 0; a < each; ++a) {
                        const Layer& l = all[size_t(j * each + b) * n * each + i * each + a].layers[s];
                        if (l.cover < .01f || (s == Weather::Lower && l.genus != Weather::Stratus)) continue;
                        const float hides = near ? 1 - std::exp(-veilOf(l)) : hidden(l);
                        depth += hides, base += hides * l.base, top += hides * l.top, deep += hides * (hides < hidden(l) ? 0 : l.depth), cover += l.cover;
                        if (hides > best) best = hides, substance = l.substance;
                    }
                if (depth < .015f * float(each * each)) continue;
                base /= depth, top /= depth, deep /= depth, depth = depthOf(depth / float(each * each), cover / float(each * each), deep);
                // A shift and a turn of its own, or the grid would show.
                Random own{tupleHash({source.seed, t.face, (t.x * n + i), (t.z * n + j), t.level * 8 + s, 66})};
                const double turn = own.uniform(0, M_PI);
                const Vec x = e * std::cos(turn) + f * std::sin(turn), z = f * std::cos(turn) - e * std::sin(turn);
                const Vec at = u * (Planet::radius + (base + top) / 2 + .10 * (top - base) * own.normal(1)) - origin + e * (own.uniform(-.22, .22) * wide) + f * (own.uniform(-.22, .22) * wide);
                // The soft lower side of a deep sheet must not reach the ground as fog.
                put(out, at, {x, z, u}, .66f * wide, .475f * wide, (top - base > 2500 ? .20f : .29f) * (top - base), depth / (6.2831853f * .66f * .475f), substance);
            }
        }
    if (source.storms)
        for (const auto& s : source.storms(t)) {
            if (t.level <= lastStorm) {
                bank(t, s, out), raise(t, s, out);
                continue;
            }
            const Vec wind = source.wind(s.up), across = cross(s.up, wind), foot = s.up * (Planet::radius + s.base) - origin;
            const double tall = s.top - s.base, spread = rules::step(.30, .85, s.age) * s.anvil;
            put(out, foot + s.up * (.35 * tall), {s.axis, cross(s.up, s.axis), s.up}, float(.75 * tall), float(.35 * tall), float(.25 * tall), 4, s.substance);
            if (spread > .05) put(out, foot + wind * (3 * tall) + s.up * (.95 * tall), {wind, across, s.up}, float(2.6 * tall * spread + 4000), float(1.1 * tall), float(.03 * tall), float(1.6 * spread), s.substance == 0 ? uint8_t(1) : s.substance);
        }
    if (!near) return out;

    // ---- Streaks and rolls
    const auto layerAt = [&](double i, double j, int s) -> const Layer& {
        const int a = std::clamp(int(i / step), 0, n - 1), b = std::clamp(int(j / step), 0, n - 1);
        return all[size_t(b) * n + a].layers[s];
    };
    Random random{tupleHash({source.seed, t.face, t.x, t.z, 61})};
    const auto turned = [&](const Vec& at) {
        const Vec along = source.wind(at);
        return Spot{along, cross(at, along), at};
    };
    constexpr int tufts = 16; // along a side
    for (int k = 0; k < tufts * tufts; ++k) {
        const double i = (k % tufts + random.uniform()) * Planet::cells / tufts, j = (k / tufts + random.uniform()) * Planet::cells / tufts;
        const double live = random.uniform(), long_ = random.uniform(), many = random.uniform();
        const uint64_t own = random.state;
        const Layer& l = layerAt(i, j, Weather::Upper);
        if (l.genus != Weather::Cirrus || l.cover < .03f) continue;
        // Where there is little cirrus there are fewer tufts, not thinner ones.
        const double share = std::min(1., 1.6 * l.cover);
        if (live > share) continue;
        Random grow{own ^ 0x9E3779B97F4A7C15u};
        const Spot s = turned(up(i, j));
        // Ice falls out of a small head and lags behind in slower air below, so
        // the trail is steep at first and then lies down.
        const double length = 5000 * std::exp(1.1 * (long_ - .4)), fall = std::min(.8 * (l.top - l.base), 1300.);
        const int fibers = 9 + int(8 * many);
        constexpr int parts = 6;
        const double rest = 1 - (1 - hidden(l)) * std::exp(veilOf(l)); // what the veil does not hide
        const double area = 2.1 * -std::log(1 - rest) * std::pow(t.size() / tufts, 2) / share;
        std::vector<Puff> tuft;
        double sum = 0;
        for (int q = 0; q < fibers; ++q) {
            const double side = grow.normal(260), ahead = grow.normal(500), lean = grow.normal(.045), reach = length * grow.uniform(.45, 1.15), strong = std::exp(grow.normal(.7)), wave = grow.normal(120), low = grow.uniform(.6, 1.1);
            Vec last{};
            for (int p = 0; p <= parts; ++p) {
                const double x = double(p) / parts, back = reach * std::pow(x, 1.5);
                const Vec at = s.along * (ahead - back) + s.across * (side + lean * back + wave * std::sin(3.5 * x)) + s.up * (-fall * low * std::pow(x, .75));
                if (p) {
                    const Vec d = at - last, way = unit(d), across = unit(cross(s.up, way)), middle = (at + last) * .5;
                    const float wide = float(28 + 110 * (x - .5 / parts)), long2 = float(.42 * std::sqrt(dot(d, d)));
                    const float depth = float(strong * (1.1 - x) * 40 / wide);
                    put(tuft, s.up * (Planet::radius + l.top) + middle - origin, {way, across, cross(way, across)}, long2, wide, .8f * wide, depth, l.substance);
                    sum += tuft.back().area;
                }
                last = at;
            }
        }
        for (auto& p : tuft) p.area *= float(area / sum), out.push_back(p);
    }
    // Rolls and grains lie side by side, a little out of line.
    for (int s : {Weather::Upper, Weather::Middle}) {
        const double apart = s == Weather::Upper ? 180 : 260;
        const int count = int(t.size() / apart);
        for (int k = 0; k < count * count; ++k) {
            const double a = random.uniform(-.3, .3), b = random.uniform(-.3, .3), live = random.uniform(), size = random.uniform(.75, 1.2);
            const double i = (k % count + .5 + a) * Planet::cells / count, j = (k / count + .5 + b) * Planet::cells / count;
            const Layer& l = layerAt(i, j, s);
            if ((l.genus != Weather::Cirrocumulus && l.genus != Weather::Altocumulus) || live > 1.1 * l.cover * rules::step(.05, .16, l.cover)) continue; // none alone
            const Vec u = up(i, j);
            const Spot at = turned(u);
            const float r = float(apart * .30 * size);
            // No two alike: each a little turned, longer or rounder, and soft.
            const double turn = random.normal(.35), longer = std::exp(random.normal(.22));
            const Vec a1 = at.along * std::cos(turn) + at.across * std::sin(turn), b1 = at.across * std::cos(turn) - at.along * std::sin(turn);
            put(out, u * (Planet::radius + (l.base + l.top) / 2 + random.normal(.12 * (l.top - l.base))) - origin, {a1, b1, at.up}, float(.92 * r / longer), float(1.6 * r * longer), .6f * r, std::min(1.1f, .6f * l.depth), l.substance);
        }
    }
    return out;
}

} // namespace parametric
