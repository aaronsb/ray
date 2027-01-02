#include "high_clouds.h"
#include "../scene/compose.h"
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
Vec aside(const Vec& up, const Vec& way, double far, double radius) { return unit(up + way * (far / radius)); }
}

static constexpr size_t fullBank = 420;

// The low, dark and uneven cloud on which a family stands, from one storm to
// the next.
void HighClouds::bank(const Tile& t, const Weather::Thunderstorm& s, size_t room, std::vector<Puff>& out) const {
    const Vec origin = t.origin(source.radius), way = s.next - s.up, up = s.up;
    const double length = std::sqrt(dot(way, way)) * source.radius;
    const Vec along = length > 1 ? unit(way - up * dot(way, up)) : source.wind(up), across = cross(up, along);
    Random random{tupleHash({int64_t(s.up[0] * 1e9), int64_t(s.up[2] * 1e9), 64})};
    // Heaps of little energy, close together, in the gap that the bodies leave.
    const double body = .8 * (s.top - s.base), from = body, to = length - body, apart = t.level <= finest ? 1100 : t.level < lastStorm ? 2200 : 6500;
    // Three broad low heaps, one that rises and a high one, by their reach and
    // their top in meters, whatever else the table of models holds.
    static const auto heaps = [] {
        constexpr double shapes[5][2] = {{1080, 960}, {1150, 1210}, {1250, 1050}, {1120, 1640}, {1510, 2070}};
        std::array<const Weather::Model*, 5> out{};
        for (size_t k = 0; k < 5; ++k) {
            double best = 1e9;
            for (const auto& m : Weather::models()) {
                const double off = std::hypot(m.wide - shapes[k][0], m.tall - shapes[k][1]);
                if (!m.flat && off < best) best = off, out[k] = &m;
            }
        }
        return out;
    }();
    const int rows = t.level < lastStorm ? 3 : 1;
    const size_t count = size_t(rows * std::max(1., std::ceil((to - from) / apart)));
    const size_t most = std::min<size_t>(t.level <= finest ? fullBank : t.level < lastStorm ? 40 : 6, std::max<size_t>(6, room / count));
    for (double x = from; x < to; x += apart)
        for (int row = 0; row < rows; ++row) {
            const double end = std::min({1., (x - from) / 4000 + .25, (to - x) / 4000 + .25});
            // Most of them are low, and one here and there tries to rise.
            const double energy = random.uniform(), size = random.uniform(.8, 1.15) * apart / 1100 * end;
            const auto& m = *heaps[size_t(energy < .72 ? int(3 * random.uniform()) : energy < .93 ? 3 : 4)];
            const double z = (row - (rows - 1) / 2.) * 2300 + random.normal(650) + 1300 * std::sin(x / 8000.);
            const Vec at = aside(aside(up, along, x + random.normal(.2 * apart), source.radius), across, z, source.radius);
            const Vec e = source.wind(at);
            const double askew = random.uniform(-25, 25), turn = askew + (random.uniform() < .5 ? 180 : 0);
            stamp(out, m, at * (source.radius + s.base) - origin, at, e, turn, std::min(size, 2.2), most, t.level <= finest, s.substance);
        }
}

// Puts one heap of the weather into a tile, from its largest puffs alone where it
// is far away. These then stand for all, so they are denser.
void HighClouds::stamp(std::vector<Puff>& out, const Weather::Model& m, const Vec& foot, const Vec& up, const Vec& wind, double turn, double scale, size_t most, bool near, uint8_t substance) const {
    const Vec side = cross(up, wind), a = wind * std::cos(turn * M_PI / 180) + side * std::sin(turn * M_PI / 180);
    const std::array<Vec, 3> axes{a, up, cross(a, up)};
    const size_t step = std::max<size_t>(1, m.puffs.size() / most);
    // When multiple banks share a tile, let each retained bud cover the
    // area of its missing neighbours. Limit growth to preserve gaps.
    const double budWidth = 2.6 * std::min(2., std::sqrt(double(fullBank) / double(most)));
    for (size_t k = 0; k < std::min(most, m.puffs.size()); ++k) {
        // The bodies come first in a model, and then their buds. Close by, a few
        // buds stand for many and are wide enough to cover the bodies, which
        // would lie bare between them as smooth balls. The bodies are a little
        // narrower, so that the heap hides as much as before.
        const bool body = k < most / 3;
        const auto& p = m.puffs[body ? k : k * step];
        const double wide = !near ? 1 : body ? .9 : budWidth;
        Puff q{};
        const Vec at = foot + (axes[0] * p.at[0] + axes[1] * p.at[1] + axes[2] * p.at[2]) * scale;
        for (int i = 0, c = 0; i < 3; ++i) {
            q.at[i] = float(at[size_t(i)]);
            for (int j = i; j < 3; ++j, ++c) {
                double sum = 0;
                for (int u = 0, n = 0; u < 3; ++u)
                    for (int v = u; v < 3; ++v, ++n) sum += p.shape[n] * (axes[size_t(u)][size_t(i)] * axes[size_t(v)][size_t(j)] + (u == v ? 0 : axes[size_t(v)][size_t(i)] * axes[size_t(u)][size_t(j)]));
                q.shape[c] = float(sum * scale * scale * wide * wide);
            }
        }
        q.area = float(p.area * scale * scale * wide * wide), q.substance = substance, q.heap = true;
        out.push_back(q);
    }
}

namespace {
// The numbers of a storm. All lengths are shares of its height, x runs along its
// row from the young cells to the old, y up from the base, and z to the side
// where the warm air goes in.
struct Cell { double x, z, high, wide, age, turn; };

// New cells form at one end, and they are low. The row rises from there to the
// highest, which alone gets through the anvil, and behind it the old ones sink.
// Low young towers stand before the row and high ones behind it. The highest is
// the first.
std::vector<Cell> cellsOf(const Weather::Thunderstorm& s) {
    Random random{tupleHash({int64_t(s.up[0] * 1e9), int64_t(s.up[2] * 1e9), 68})};
    const double tall = s.top - s.base;
    const int count = std::max(3, (s.line ? 5 : 4) + int(1.999 * random.uniform()) - (s.age < .3 ? 1 : 0)), peak = int(.6 * (count - 1) + .5);
    std::vector<Cell> out;
    const auto add = [&](double x, double z, double high, double t) {
        out.push_back({x + random.normal(.03), z + random.normal(.04), high, .19 + .17 * std::min(high, 1.), std::clamp(s.age * (.45 + .85 * t), 0., 1.), random.normal(.4) + (out.size() % 2 ? M_PI : 0)});
    };
    const double apart = .44, middle = (count - 1) / 2.;
    for (int k = 0; k < count; ++k) {
        const double up = double(k) / peak, down = double(k - peak) / std::max(1, count - 1 - peak);
        add((k - middle) * apart, 0, k == peak ? 1 + 1300 / std::max(tall, 6000.) : (k < peak ? .52 + .40 * std::pow(up, 1.3) : .92 - .22 * down) * random.uniform(.92, 1.05), double(k) / (count - 1));
    }
    // Between two towers another fills the gap, so that the lower two thirds are
    // one body and only the heads stand apart.
    for (int k = 0; k + 1 < count; ++k) add((k + .5 - middle) * apart, .06, .30 + .42 * std::min({1., out[size_t(k)].high, out[size_t(k) + 1].high}), (k + .5) / (count - 1));
    for (int k = 0; k < count - 1; ++k) add((k + .5 - middle) * apart, .40, random.uniform(.32, .56), .1);
    for (int k = 0; k < 2; ++k) add((peak - middle + k - .5) * apart, -.40, random.uniform(.70, .88), .8);
    // Two that fill gaps beside one low tower may be equally high. They keep their order.
    std::stable_sort(out.begin(), out.end(), [](const Cell& a, const Cell& b) { return a.high > b.high; });
    return out;
}

constexpr double lean = .22; // downwind, for each meter up
} // namespace

void HighClouds::raise(const Tile& t, const Weather::Thunderstorm& s, size_t room, std::vector<Puff>& out) const {
    using namespace compose;
    const Vec wind = source.wind(s.up), foot = s.up * (source.radius + s.base) - t.origin(source.radius);
    const double tall = s.top - s.base;
    // From the lengths of the storm to the tile.
    const Map world{s.axis * tall, s.up * tall, s.ahead * tall};
    const double wx = dot(wind, s.axis), wz = dot(wind, s.ahead);
    const auto place = [&](const Vec& p) { return foot + times(world, p); };
    const uint8_t frozen = s.upper;
    Random random{tupleHash({int64_t(s.up[0] * 1e9), int64_t(s.up[2] * 1e9), 63})};
    const bool near = t.level <= finest;

    // ---- The outline: towers on one base, and a shelf before them
    const auto cells = cellsOf(s);
    Outline outline(.05);
    std::vector<Map> balls;
    std::vector<Vec> middles;
    double row = 0;
    const auto part = [&](const Vec& at, const Map& ball) { outline.add(at, ball), balls.push_back(ball), middles.push_back(at); };
    for (const Cell& c : cells) {
        const double a = std::cos(c.turn), b = std::sin(c.turn), up = .65 * c.high - .05; // the bubbles stand out from it
        part({c.x + lean * wx * .35 * c.high, .35 * c.high, c.z + lean * wz * .35 * c.high}, {Vec{a * c.wide, 0, b * c.wide}, Vec{lean * wx * up, up, lean * wz * up}, Vec{-b * .82 * c.wide, 0, a * .82 * c.wide}});
        row = std::max(row, std::abs(c.x));
    }
    // Each low tower in front has its own piece of the shelf, a wedge that is thick
    // at the tower and thin at its edge.
    if (s.line)
        for (const Cell& c : cells)
            if (c.z > .25) part({c.x, .045, c.z + .16 + .10 * (c.high - .44)}, {Vec{c.wide * .85, 0, 0}, Vec{0, .085, 0}, Vec{0, -.03, .22}});

    const auto put3 = [&](const Vec& at, const Map& shape, double depth, uint8_t substance, bool heap) {
        put(out, place(at), {s.axis, s.up, s.ahead}, 1, 1, 1, 0, substance); // the shape follows
        const Map all = chain(world, shape);
        for (int i = 0, n = 0; i < 3; ++i)
            for (int j = i; j < 3; ++j) out.back().shape[n++] = float(all[0][i] * all[0][j] + all[1][i] * all[1][j] + all[2][i] * all[2][j]);
        out.back().heap = heap, out.back().area = float(depth);
    };
    if (t.level == lastStorm) {
        // From far away the parts themselves are the pieces. A ball that is full to
        // its edge has the variance 1/5.
        for (size_t k = 0; k < balls.size(); ++k) {
            Map shape = balls[k];
            for (Vec& v : shape) v = v * std::sqrt(.2);
            const double over = std::sqrt(std::abs(shape[0][0] * shape[2][2] - shape[0][2] * shape[2][0])) * tall;
            put3(middles[k], shape, 5 * 2 * M_PI * over * over, k < cells.size() && cells[k].age > .8 ? frozen : s.substance, true);
        }
    } else {
        // Bubbles on bubbles cover the outline, from some 800 m down to 150 m, and
        // to 60 m in the storms close by. Drops have a hard edge and ice a soft
        // one. A cloud freezes from its top, and as it ages. What is ice loses its
        // small bulges and swells.
        Random own{tupleHash({int64_t(s.up[0] * 1e9), int64_t(s.up[2] * 1e9), 65})};
        int levels = t.level < finest ? 4 : near ? 3 : t.level == finest + 1 ? 2 : 1;
        const auto bubbles = cover(outline, middles, balls, .42, .10, levels, own);
        // Where there is no room for all, some of the smallest go, and the others
        // widen to hide as much. If most would have to go, none stays.
        std::array<size_t, 4> many{};
        for (const Bubble& b : bubbles) ++many[size_t(b.level)];
        size_t larger = bubbles.size() - many[size_t(levels - 1)];
        const auto share = [&] { return std::min(1., (double(room) - double(larger)) / double(std::max<size_t>(1, many[size_t(levels - 1)]))); };
        while (levels > 1 && share() < .25) --levels, larger -= many[size_t(levels - 1)];
        const double kept = std::max(share(), .25);
        Random thinned{tupleHash({int64_t(s.up[0] * 1e9), int64_t(s.up[2] * 1e9), 69})};
        // A core for each part, so that nobody sees through.
        for (size_t k = 0; k < balls.size(); ++k) {
            Map shape = balls[k];
            for (Vec& v : shape) v = v * .30;
            const double over = std::sqrt(std::abs(shape[0][0] * shape[2][2] - shape[0][2] * shape[2][0])) * tall;
            const Vec at = middles[k] + Vec{0, k < cells.size() ? .06 * cells[k].high : 0, 0};
            put3(at, shape, 7 * 2 * M_PI * over * over, k < cells.size() && cells[k].age > .8 ? frozen : s.substance, true);
        }
        for (const Bubble& b : bubbles) {
            const double chance = own.uniform(), rare = own.uniform(), age = b.part < cells.size() ? cells[b.part].age : .2, fades = rules::step(.7, 1.05, age);
            if (b.level >= levels || (b.level + 1 == levels && thinned.uniform() >= kept)) continue;
            if (b.at[1] < .3 * b.reach) continue; // the base is flat
            // The dome is fresh and hard as long as the storm is strong.
            const double soft = rules::step(.55, 1.15, b.at[1] + 1.1 * (age - .45)) * (b.part ? 1 : rules::step(.7, .95, age));
            const bool ice = chance < soft;
            if (ice && b.level > 1 && rare < .2) continue;
            // The soft rim of a large one ends below the small ones that cover it, or
            // everything would look out of focus.
            const double wide = (b.level + 1 == levels ? .5 / std::sqrt(kept) : .32) * b.reach * (ice ? 1 + .25 * soft : 1), meters = wide * tall;
            // As deep as a heap of that size, but a large one no deeper than seven,
            // or it would swallow the small ones on it.
            const double depth = std::min(7. - 4 * fades, .16 * meters) * (ice ? 1 - .5 * fades : 1);
            put3(b.at, {Vec{wide, 0, 0}, Vec{0, wide * std::clamp(b.at[1] / b.reach, .5, 1.), 0}, Vec{0, 0, wide}}, 2 * M_PI * meters * meters * depth, ice ? frozen : s.substance, true);
        }
    }

    // ---- Layers. Of pieces side by side each covers the gap to the next, so
    // that one layer of them is enough: at .6 of their distance as the width, the
    // sum is even, and 2.26 times as deep as one of them.
    constexpr double wideOf = .6, sum = 2.26;
    // Behind the towers one trails off, a quarter as high and ragged, with light
    // rain below it.
    const double old = rules::step(.25, .6, s.age);
    const int across = near ? 8 : 3, back = near ? 10 : t.level < lastStorm ? 4 : 2;
    for (int k = 0; k < across * back && old > 0; ++k) {
        const double u = (k / across + random.uniform(.2, .8)) / back, x = (row + .1) * (1 - .25 * u) * ((k % across + .5 + random.normal(.15)) / across * 2 - 1), z = -(.30 + 1.9 * u) + random.normal(.06), large = random.uniform(.55, 1);
        const bool gone = random.uniform() < .15 + .5 * u;
        const Vec at{x, .22 + .05 * u + random.normal(.035), z};
        if (gone || outline.at(at).joined < -.05) continue;
        const Map shape{Vec{large * wideOf * 2 * (row + .1) / across, 0, 0}, Vec{0, .055 - .035 * u, 0}, Vec{0, 0, large * wideOf * 1.9 / back}};
        const double over = 2 * M_PI * shape[0][0] * shape[2][2] * tall * tall;
        put3(at, shape, over / sum * old * (4 * std::pow(1 - u, 1.4) + .15) * std::exp(random.normal(.45)), frozen, false);
        if (k % 2 == 0 && u < .75) put3({x, -.45 * s.base / tall, z}, {shape[0], Vec{0, .30 * s.base / tall, 0}, shape[2]}, over * .12 * old * (1 - u), s.substance, false);
    }
    // At the top the air can rise no further and spreads into a sheet. It is flat
    // above, and leaves the tower downwind as a fan of streaks, each of its own
    // length, that end 40 to 80 km away in fibers of ice. In a line the anvils
    // share the room between them.
    const Cell& peak = cells[0];
    const double spread = rules::step(.30, .85, s.age), fades = rules::step(.7, 1.05, s.age); // none while it still grows
    if (spread > 0) {
        const Vec crown{peak.x + lean * wx, 1, peak.z + lean * wz}, down{wx, 0, wz}, side{-wz, 0, wx};
        const double reach = (1.2 + 7.5 * spread * random.uniform(.65, 1)) * (.4 + .6 * s.anvil), room = s.room / tall, opens = room > 0 ? .06 : .27, half = room > 0 ? std::clamp(.55 * room, .30, .9) : .30;
        const int streaks = near ? (room > 0 ? 9 : 12) : t.level < lastStorm ? 5 : 3, parts = near ? 14 : t.level < lastStorm ? 8 : 4;
        for (int n = 0; n < streaks; ++n) {
            const double q = 2. * n / (streaks - 1) - 1, turn = opens * q + random.normal(.03), length = reach * random.uniform(.35, 1) * (1 - .3 * q * q), strong = std::exp(random.normal(.6)) * (1 - .4 * q * q);
            const Vec way = down * std::cos(turn) + side * std::sin(turn), beside = side * std::cos(turn) - down * std::sin(turn);
            for (int k = 0; k < parts; ++k) {
                // From k to k + 1 along the streak, longer further out.
                const auto far = [&](double k) { return length * std::pow(k / parts, 1.4); };
                const double x = far(k + .5), step = far(k + 1) - far(k), gap = 2 * (half * std::min(1., .30 + .8 * x) + x * std::sin(opens)) / (streaks - 1), thick = .020 * std::exp(-5 * x / reach) + .006;
                const Vec at = crown + way * (x - .10) + side * (half * std::min(1., .30 + .8 * x) * q) + Vec{0, .003 * random.normal(1) - 1.6 * thick, 0};
                if (outline.at(at).joined < -.06) continue;
                const Map shape{way * std::max(wideOf * step, .5 * gap), Vec{0, thick, 0}, beside * (.48 * gap)};
                const double over = 2 * M_PI * wideOf * .48 * std::max(step, gap * .5 / wideOf) * gap * tall * tall;
                put3(at, shape, over / 1.81 * (3.5 * std::exp(-7 * x / reach) + 2.2 * std::pow(1 - .95 * x / length, 1.3)) * strong * s.anvil * spread * (1 - .45 * fades), frozen, false);
            }
        }
    }
    // Rain hangs from the base of the higher cells and fades on its way down.
    const int curtains = near ? 10 : t.level < lastStorm ? 3 : 1;
    for (const Cell& cell : cells) {
        if (cell.high < .8 || cell.age > .95) continue; // not yet, or rained out
        for (int k = 0; k < curtains; ++k) {
            const double r = std::sqrt((k + .5) / curtains), a = 2.399963 * k, wide = cell.wide * .40 / std::sqrt(curtains / 3.), strong = std::exp(random.normal(.5)) * (1.15 - .7 * r);
            for (int part = 0; part < 3; ++part) {
                const double y = -s.base / tall * (.12 + .27 * part);
                put3({cell.x + cell.wide * .8 * r * std::cos(a) + lean * wx * y, y, cell.z + cell.wide * .65 * r * std::sin(a) + lean * wz * y}, {Vec{wide, 0, 0}, Vec{0, .17 * s.base / tall, 0}, Vec{0, 0, wide}}, 2 * M_PI * wide * wide * tall * tall * strong * (part == 0 ? .30 : part == 1 ? .19 : .08), s.substance, false);
            }
        }
    }
}

std::vector<Puff> HighClouds::tile(const Tile& t) const {
    std::vector<Puff> out;
    if (t.level < closest) return out;
    const Vec origin = t.origin(source.radius);
    if (t.level == closest) {
        // The sheets are those of the tile around it, so only storms change when
        // the camera comes close.
        const Tile around{t.face, finest, t.x >> 1, t.z >> 1};
        const Vec from = around.origin(source.radius), shift = from - origin;
        for (Puff p : sheets(around)) {
            // Fibers trail out of the tile around. Those belong to the child at
            // that side, or nobody would draw them.
            const auto in = Planet::within({p.at[0] + from[0], p.at[1] + from[1], p.at[2] + from[2]}, around);
            if ((in[0] >= t.size()) != (t.x & 1) || (in[1] >= t.size()) != (t.z & 1)) continue;
            for (int k = 0; k < 3; ++k) p.at[k] += float(shift[size_t(k)]);
            out.push_back(p);
        }
    } else out = sheets(t);
    if (source.storms) {
        const auto storms = source.storms(t);
        for (size_t k = 0; k < storms.size(); ++k) {
            const auto& s = storms[k];
            const size_t before = out.size();
            if (t.level <= lastStorm) {
                // What one storm leaves of its room goes to those after it.
                const size_t room = (mostPuffs - std::min(out.size(), mostPuffs)) / (storms.size() - k);
                bank(t, s, room / 3, out);
                constexpr size_t layers = 600; // cores, anvil, trailing layer and rain
                const size_t used = out.size() - before + layers;
                raise(t, s, room > used ? room - used : 0, out);
            } else {
                const Vec wind = source.wind(s.up), across = cross(s.up, wind), foot = s.up * (source.radius + s.base) - origin;
                const double tall = s.top - s.base, spread = rules::step(.30, .85, s.age) * s.anvil;
                put(out, foot + s.up * (.35 * tall), {s.axis, cross(s.up, s.axis), s.up}, float(.75 * tall), float(.35 * tall), float(.25 * tall), 4, s.substance);
                if (spread > .05) put(out, foot + wind * (3 * tall) + s.up * (.95 * tall), {wind, across, s.up}, float(2.6 * tall * spread + 4000), float(1.1 * tall), float(.03 * tall), float(1.6 * spread), s.upper);
            }
            if (s.opacity < 1)
                for (size_t i=before; i<out.size(); ++i) out[i].area *= s.opacity;
        }
    }
    return out;
}

// All but the storms.
std::vector<Puff> HighClouds::sheets(const Tile& t) const {
    std::vector<Puff> out;
    const Vec origin = t.origin(source.radius);
    const double half = double(t.count()) * Planet::cells / 2; // cells of the tile for one step across the face
    const auto up = [&](double i, double j) { return towards(t.face, (double(t.x) * Planet::cells + i) / half - 1, (double(t.z) * Planet::cells + j) / half - 1); };
    // The noise of high layers ends at some kilometers, so the two finest levels
    // have cells of 500 m and of 1 km, twice as wide as those of other tiles.
    const int step = t.level <= finest + 1 ? 2 : 1, n = Planet::cells / step;
    const double metres = source.radius / Planet::radius;
    const double cell = t.cell() * step * metres;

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
            auto [e, f] = edges(t.face, (double(t.x) * Planet::cells + (i + .5) * step) / half - 1, (double(t.z) * Planet::cells + (j + .5) * step) / half - 1, source.radius);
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
                // Thin lower sheets carry fractions of one percent over
                // many cells. Keep their attenuation on either side of LOD.
                const float minimum = s == Weather::Lower ? .001f : .015f;
                if (depth < minimum * float(each * each)) continue;
                base /= depth, top /= depth, deep /= depth, depth = depthOf(depth / float(each * each), cover / float(each * each), deep);
                // A shift and a turn of its own, or the grid would show.
                Random own{tupleHash({source.seed, t.face, (t.x * n + i), (t.z * n + j), t.level * 8 + s, 66})};
                const double turn = own.uniform(0, M_PI);
                const Vec x = e * std::cos(turn) + f * std::sin(turn), z = f * std::cos(turn) - e * std::sin(turn);
                const double onF = own.uniform(-.22, .22) * wide, onE = own.uniform(-.22, .22) * wide, high = .10 * (top - base) * own.normal(1);
                const Vec at = u * (source.radius + (base + top) / 2 + high) - origin + e * onE + f * onF;
                // The soft lower side of a deep sheet must not reach the ground as fog.
                put(out, at, {x, z, u}, .66f * wide, .475f * wide, (top - base > 2500 ? .20f : .29f) * (top - base), depth / (6.2831853f * .66f * .475f), substance);
            }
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
        // Some trails fall steeply from a hook. Most spread out in a
        // ribbon or fan. Fibers share the bend of the wind in each tuft.
        const double form = grow.uniform();
        const bool hook = form < .16, fan = form > .68;
        const double length = (hook ? 5000 : 7600) * std::exp(1.1 * (long_ - .4));
        const double fall = std::min(.8 * (l.top - l.base), 1300.) * (hook ? 1. : grow.uniform(.12, .52));
        const double bend = grow.normal(hook ? .025 : .08), turn = grow.normal(.075);
        const int fibers = 9 + int(8 * many);
        constexpr int parts = 6;
        // A dense hook hides part of itself. Fade the overlap correction
        // to zero in the optically thin limit where depth is additive.
        const double rest = -std::log1p(-hidden(l)) - veilOf(l);
        const double overlap = (hook ? 1.1 : .25) * -std::expm1(-l.depth);
        const double area = (1 + overlap) * rest * std::pow(t.size() * metres / tufts, 2) / share;
        std::vector<Puff> tuft;
        double sum = 0;
        for (int q = 0; q < fibers; ++q) {
            const double side = grow.normal(fan ? 160 : hook ? 260 : 510), ahead = grow.normal(hook ? 500 : 1100);
            const double lean = turn + grow.normal(fan ? .14 : .045), reach = length * grow.uniform(.45, 1.15);
            const double strong = std::exp(grow.normal(.7)), wave = grow.normal(120), low = grow.uniform(.6, 1.1);
            const double width = grow.uniform(.65, 1.35), lag = hook ? 0 : grow.uniform(.04, .32) * (l.top - l.base);
            Vec last{};
            for (int p = 0; p <= parts; ++p) {
                const double x = double(p) / parts, back = reach * (hook ? std::pow(x, 1.5) : x);
                const double offset = side + (lean + bend * (1 - x)) * back + wave * std::sin(3.5 * x);
                const double down = lag + fall * low * (hook ? std::pow(x, .75) : x);
                const Vec at = s.along * (ahead - back) + s.across * offset - s.up * down;
                if (p) {
                    const Vec d = at - last, way = unit(d), across = unit(cross(s.up, way)), middle = (at + last) * .5;
                    const double along = x - .5 / parts;
                    const float wide = float(width * (hook ? 28 + 110 * along : fan ? 80 + 220 * along : 160 + 105 * along));
                    const float long2 = float((hook ? .42 : .62) * std::sqrt(dot(d, d)));
                    const double weight = hook ? 1.1 - x : .12 + std::sin(M_PI * along);
                    const float depth = float(strong * weight * 40 / wide);
                    put(tuft, s.up * (source.radius + l.top) + middle - origin, {way, across, cross(way, across)}, long2, wide, .8f * wide, depth, l.substance);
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
        const int count = int(t.size() * metres / apart);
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
            put(out, u * (source.radius + (l.base + l.top) / 2 + random.normal(.12 * (l.top - l.base))) - origin, {a1, b1, at.up}, float(.92 * r / longer), float(1.6 * r * longer), .6f * r, std::min(1.1f, .6f * l.depth), l.substance);
        }
    }
    return out;
}

} // namespace parametric
