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

// Each part of 16 km has one storm at most. A storm hides more ground than its
// tower, so there are fewer of them where the cover is small.
std::vector<HighClouds::Storm> HighClouds::storms(const Tile& t) const {
    std::vector<Storm> out;
    if (t.level < finest || t.level > lastStorm) return out;
    constexpr double apart = 128. * (1 << (finest - 1)), hides = 1.1e8;
    const int64_t span = int64_t(1) << (t.level - finest + 1);
    const double half = double(Tile{0, finest - 1}.count()) / 2;
    std::vector<Vec> up;
    std::vector<std::array<double, 3>> draws;
    for (int64_t j = 0; j < span; ++j)
        for (int64_t i = 0; i < span; ++i) {
            const int64_t x = t.x * span + i, z = t.z * span + j;
            Random random{tupleHash({source.seed, t.face, x, z, 62})};
            const double a = random.uniform(.1, .9), b = random.uniform(.1, .9);
            up.push_back(towards(t.face, (double(x) + a) / half - 1, (double(z) + b) / half - 1));
            draws.push_back({random.uniform(), random.uniform(), random.normal(12)});
        }
    std::vector<Column> all(up.size());
    source.layers(up, 6000, all.data());
    for (size_t k = 0; k < up.size(); ++k) {
        const Layer& l = all[k].layers[Weather::Towers];
        if (draws[k][0] * hides > l.cover * apart * apart) continue;
        // Some have only just begun.
        const float grown = float(.62 + .38 * std::sqrt(draws[k][1]));
        out.push_back({up[k], l.base, l.base + grown * (l.top - l.base), float(draws[k][2]), uint32_t(draws[k][1] * 2.999), l.substance,
                       // Anvils side by side merge, and do so with a sheet that is there.
                       (1 - all[k].layers[Weather::Upper].cover) / (1 + 12 * l.cover)});
    }
    return out;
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
    for (size_t k = 0; k < std::min(most, model.puffs.size()); ++k) {
        const auto& p = model.puffs[k];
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
        q.area = float(p.area * scale * scale), q.substance = s.substance, q.heap = true;
        out.push_back(q);
    }
    // At the top the air can rise no further and spreads. The anvil is some 2 km
    // thick over the tower, reaches little upwind, and thins out for 40 to 110 km
    // downwind into fibers of ice.
    Random random{tupleHash({int64_t(s.up[0] * 1e9), int64_t(s.up[2] * 1e9), 63})};
    const double reach = tall * (3 + 8.5 * random.uniform() * s.anvil), broad = .85 * tall;
    const int plates = t.level == finest ? 520 : t.level < lastStorm ? 130 : 30;
    const double size = std::sqrt(520. / plates);
    const uint8_t thinned = s.substance == 0 ? 1 : s.substance; // drops freeze
    for (int k = 0; k < plates; ++k) {
        // More of them near the tower, where it is thick.
        const double slot = std::fmod(k * .61803398875 + .5, 1.), u = (k + .5) / plates, x = reach * std::pow(u, 1.7), far = x / reach, side = 1.1 * std::log((slot + .03) / (1.03 - slot)) / 1.6;
        const double half = broad * (.42 + 1.1 * std::pow(far, .6)), z = .5 * half * side, edge = std::exp(-.35 * side * side);
        const double upwind = random.normal(.10 * tall) * (1 - far), thick = tall * (.045 * std::exp(-3.2 * far) + .010);
        const double high = tall * (.985 - .05 * std::exp(-3.2 * far) + .008 * random.normal(1));
        const Vec at = foot + along * (.12 * tall + x + upwind) + across * z + s.up * high;
        const float wide = float(tall * (.085 + .05 * far) * size), long_ = float(wide * (1.3 + 4.5 * far));
        const float depth = float((6 * std::exp(-6 * far) + 1.1 * std::pow(1 - far, 1.4)) * edge * s.anvil * std::exp(random.normal(.12 + .7 * far)));
        put(out, at, {along, across, s.up}, long_, wide, float(thick), depth, thinned);
    }
    // Rain hangs from the whole base and fades on its way down.
    const int curtains = t.level == finest ? 46 : t.level < lastStorm ? 12 : 3;
    for (int k = 0; k < curtains; ++k) {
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
        for (const auto& s : storms(t)) raise(t, s, out);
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
