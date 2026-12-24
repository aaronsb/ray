#include "high_clouds.h"
#include "air.h"
#include <tuple>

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
constexpr int homeLevel = 10, familiesEach = 3; // tiles of 131 km in which families begin
constexpr double longest = 85e3;                // from the middle of a family to its last storm
Vec aside(const Vec& up, const Vec& way, double far) { return unit(up + way * (far / Planet::radius)); }
}

// The storms of one family, or none if the weather has no towers there.
std::vector<HighClouds::Storm> HighClouds::family(const Tile& home, int which) const {
    Random random{tupleHash({source.seed, home.face, home.x, home.z, which, 62})};
    const double n = double(home.count()) / 2, live = random.uniform();
    const Vec middle = towards(home.face, (double(home.x) + random.uniform()) / n - 1, (double(home.z) + random.uniform()) / n - 1);
    std::vector<Column> all(1);
    source.layers({middle}, 60000, all.data());
    const int count = 3 + int(5.999 * random.uniform());
    // Each hides some 150 square km with its bank.
    const double hides = count * 1.5e8, room = std::pow(128. * (1 << homeLevel), 2) / familiesEach;
    if (live * hides > all[0].layers[Weather::Towers].cover * room) return {};
    const Vec wind = source.wind(middle), across = cross(middle, wind);
    // The line lies across the wind, more or less, and the old end is downwind.
    const double lean = random.normal(.45), gap = random.uniform(10e3, 2 * longest / std::max(5, count - 1));
    const Vec line = across * std::cos(lean) + wind * std::sin(lean);
    std::vector<Vec> up;
    std::vector<double> ages;
    const double oldest = random.uniform(.75, 1.05);
    for (int k = 0; k < count; ++k) {
        const double age = std::clamp(oldest * (1 - double(k) / (count - 1)) + random.normal(.12), .06, 1.);
        const double at = std::clamp((k - (count - 1) / 2.) * gap * random.uniform(.85, 1.15), -longest, longest);
        up.push_back(aside(aside(middle, line, at), wind, random.normal(2500) + 14e3 * std::max(0., age - .5)));
        ages.push_back(age);
    }
    all.resize(up.size());
    source.layers(up, 20000, all.data());
    std::vector<Storm> out;
    for (size_t k = 0; k < up.size(); ++k) {
        const Layer& l = all[k].layers[Weather::Towers];
        // They grow to their full height and stay there.
        const float grown = float(std::clamp(.30 + 1.45 * ages[k], .34, 1.) * random.uniform(.88, 1));
        out.push_back({up[k], up[std::min(k + 1, up.size() - 1)], l.base, l.base + grown * (l.top - l.base), float(random.normal(9)), float(ages[k]), uint32_t(2.999 * random.uniform()), l.substance,
                       float(1 - .8 * all[k].layers[Weather::Upper].cover)});
    }
    return out;
}

std::vector<HighClouds::Storm> HighClouds::storms(const Tile& t) const {
    std::vector<Storm> out;
    if (t.level < finest || t.level > lastStorm) return out;
    // Families that begin so near that one of them may stand here.
    const Vec middle = unit(t.origin()), e = unit(cross(middle, std::abs(middle[1]) < .9 ? Vec{0, 1, 0} : Vec{1, 0, 0})), f = cross(middle, e);
    const double reach = .85 * t.size() + longest + 45e3;
    const int steps = int(std::ceil(2 * reach / 60e3));
    std::vector<Tile> homes;
    for (int k = 0; k <= steps; ++k)
        for (int i = 0; i <= steps; ++i) {
            const Tile h = Planet::under(aside(aside(middle, e, (2. * i / steps - 1) * reach), f, (2. * k / steps - 1) * reach), homeLevel);
            if (std::find(homes.begin(), homes.end(), h) == homes.end()) homes.push_back(h);
        }
    // In the same order whoever asks.
    std::sort(homes.begin(), homes.end(), [](const Tile& a, const Tile& b) { return std::tie(a.face, a.x, a.z) < std::tie(b.face, b.x, b.z); });
    for (const Tile& h : homes)
        for (int which = 0; which < familiesEach; ++which)
            for (const Storm& s : family(h, which))
                if (Planet::under(s.up, t.level) == t) out.push_back(s);
    return out;
}

// The low, dark and uneven cloud on which a family stands, from one storm to
// the next.
void HighClouds::bank(const Tile& t, const Storm& s, std::vector<Puff>& out) const {
    const Vec origin = t.origin(), way = s.next - s.up, up = s.up;
    const double length = std::sqrt(dot(way, way)) * Planet::radius;
    const Vec along = length > 1 ? unit(way - up * dot(way, up)) : source.wind(up), across = cross(up, along);
    Random random{tupleHash({int64_t(s.up[0] * 1e9), int64_t(s.up[2] * 1e9), 64})};
    // A bank without a neighbor ends a little way out.
    const double from = -5000, to = std::max(length, 5000.);
    const double apart = t.level == finest ? 1 : t.level < lastStorm ? 5 : 30;
    const int count = int((to - from) * 11e3 / (1.15e6 * apart));
    for (int k = 0; k < count; ++k) {
        const double u = (k + random.uniform()) / count, x = from + (to - from) * u, side = random.normal(1);
        // Its edge winds, and its top rises here and there.
        const double wide = 3000 + 1100 * std::sin(x / 5200 + 9 * s.age) + 700 * std::sin(x / 1900), z = wide * side + 1500 * std::sin(x / 8000.);
        const double body = 520 * std::exp(random.normal(.25)) * std::sqrt(apart), high = (330 + 900 * std::pow(random.uniform(), 2.5)) * std::exp(-.25 * side * side);
        const Vec at = aside(aside(up, along, x), across, z), foot = at * (Planet::radius + s.base) - origin;
        const auto put2 = [&](const Vec& p, double r) {
            put(out, p, {along, across, at}, float(.62 * r), float(.62 * r), float(.40 * r), float(.028 * r / 2), s.substance);
            out.back().heap = true;
        };
        put2(foot + at * high, body);
        if (t.level != finest) continue;
        for (int b = 0; b < 5; ++b) {
            const Vec d = unit({random.normal(1), .5 + std::abs(random.normal(1)), random.normal(1)});
            put2(foot + at * (high + .55 * body * d[1]) + along * (.9 * body * d[0]) + across * (.9 * body * d[2]), body * random.uniform(.3, .5));
        }
    }
}

void HighClouds::raise(const Tile& t, const Storm& s, std::vector<Puff>& out) const {
    const auto& model = Weather::towers()[s.model];
    const Vec along0 = source.wind(s.up), side = cross(s.up, along0), origin = t.origin();
    const double turn = s.turn * M_PI / 180, tall = s.top - s.base, scale = tall / model.tall;
    const Vec along = along0 * std::cos(turn) + side * std::sin(turn), across = cross(along, s.up) * -1.;
    const Vec foot = s.up * (Planet::radius + s.base) - origin;
    const std::array<Vec, 3> axes{along, s.up, cross(along, s.up)};
    // From afar the largest puffs stand for all.
    const size_t most = t.level == finest ? model.puffs.size() : t.level < lastStorm ? 500 : 90;
    // Drops have a hard edge and ice a soft one. A cloud freezes from its top,
    // and as it ages. What is ice loses its small bulges and swells.
    Random frost{tupleHash({int64_t(s.up[0] * 1e9), int64_t(s.up[2] * 1e9), 65})};
    const uint8_t frozen = s.substance == 0 ? 1 : s.substance; // drops become ice, and dust stays dust
    const double fades = rules::step(.7, 1.05, s.age);
    for (size_t k = 0; k < std::min(most, model.puffs.size()); ++k) {
        auto p = model.puffs[k];
        Puff q{};
        const double soft = rules::step(.55, 1.15, p.at[1] / model.tall + 1.1 * (s.age - .45)), chance = frost.uniform();
        const bool ice = chance < soft;
        if (ice) {
            const double wide = std::cbrt(double(p.shape[0]) * p.shape[3] * p.shape[5]);
            if (wide < 180. * 180 && t.level == finest && frost.uniform() < .75) continue;
            for (float& c : p.shape) c *= float(1 + 1.4 * soft);
            p.area *= float((1 - .75 * fades) * (1 + .4 * soft));
        } else p.area *= float(1 - .5 * fades);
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
        q.area = float(p.area * scale * scale), q.substance = ice ? frozen : s.substance, q.heap = true;
        out.push_back(q);
    }
    // At the top the air can rise no further and spreads. The anvil is some 2 km
    // thick over the tower, reaches little upwind, and thins out for 40 to 110 km
    // downwind into fibers of ice.
    Random random{tupleHash({int64_t(s.up[0] * 1e9), int64_t(s.up[2] * 1e9), 63})};
    const double spread = rules::step(.30, .85, s.age); // none while it still grows
    if (spread <= 0) return;
    const double reach = tall * (1.5 + 9 * spread * random.uniform(.6, 1) * s.anvil), broad = .85 * tall * (.5 + spread);
    const int plates = t.level == finest ? 520 : t.level < lastStorm ? 130 : 30;
    const double size = std::sqrt(520. / plates);
    for (int k = 0; k < plates; ++k) {
        // More of them near the tower, where it is thick.
        const double slot = std::fmod(k * .61803398875 + .5, 1.), u = (k + .5) / plates, x = reach * std::pow(u, 1.7), far = x / reach, side = 1.1 * std::log((slot + .03) / (1.03 - slot)) / 1.6;
        const double half = broad * (.42 + 1.1 * std::pow(far, .6)), z = .5 * half * side, edge = std::exp(-.35 * side * side);
        const double upwind = (random.normal(.10 * tall) - .5 * tall * fades * random.uniform()) * (1 - far), thick = tall * (.045 * std::exp(-3.2 * far) + .010);
        const double high = tall * (.985 - .05 * std::exp(-3.2 * far) + .008 * random.normal(1));
        const Vec at = foot + along * (.12 * tall + x + upwind) + across * z + s.up * high;
        const float wide = float(tall * (.085 + .05 * far) * size), long_ = float(wide * (1.3 + 4.5 * far));
        const float depth = float((6 * std::exp(-6 * far) + 1.1 * std::pow(1 - far, 1.4)) * edge * s.anvil * spread * (1 - .45 * fades) * std::exp(random.normal(.12 + .7 * far)));
        put(out, at, {along, across, s.up}, long_, wide, float(thick), depth, frozen);
    }
    // Rain hangs from the whole base and fades on its way down.
    const int curtains = t.level == finest ? 46 : t.level < lastStorm ? 12 : 3;
    for (int k = 0; k < curtains; ++k) {
        if (s.age > .95) break; // it has rained out
        const double r = std::sqrt((k + .5) / curtains), a = 2.399963 * k, x = tall * (-.02 + .36 * r * std::cos(a)), z = tall * .27 * r * std::sin(a), strong = std::exp(random.normal(.5)) * (1.15 - .7 * r);
        for (int part = 0; part < 3; ++part) {
            const double down = s.base * (.12 + .27 * part);
            const float wide = float(tall * .050 * std::sqrt(46. / curtains));
            put(out, foot + along * (x - .12 * down) + across * z - s.up * down, {along, across, s.up}, wide, wide, float(.17 * s.base), float(strong * (part == 0 ? .30 : part == 1 ? .19 : .08)), s.substance);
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
                if (s == Weather::Towers && t.level <= lastStorm) continue;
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
                const Vec at = u * (Planet::radius + (base + top) / 2) - origin;
                put(out, at, {e, f, u}, .56f * wide, .56f * wide, .29f * (top - base), depth / (6.2831853f * .56f * .56f), substance);
            }
        }
    if (t.level <= lastStorm)
        for (const auto& s : storms(t)) bank(t, s, out), raise(t, s, out);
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
            if ((l.genus != Weather::Cirrocumulus && l.genus != Weather::Altocumulus) || live > 1.1 * l.cover) continue;
            const Vec u = up(i, j);
            const Spot at = turned(u);
            const float r = float(apart * .30 * size);
            put(out, u * (Planet::radius + (l.base + l.top) / 2) - origin, {at.along, at.across, at.up}, .8f * r, 1.35f * r, .55f * r, std::min(1.6f, .8f * l.depth), l.substance);
        }
    }
    return out;
}

} // namespace parametric
