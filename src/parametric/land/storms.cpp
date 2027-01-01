// Where thunderstorms stand. They are the output of a whole front and nearly
// never alone. A cold front lifts the moist air before it, most of all 50 to
// 100 km ahead of where it is at the ground (Pacey and others 2023), and storms
// form a line there that follows its course. Cold air that flows out of an old
// storm lifts the air beside it, so new ones form at the end of a line that
// faces the wind of the warm air. Away from fronts they are smaller and stand in
// loose groups, and in the tropics in clusters.
//
// Air that differs in moisture alone also has borders that lift, called dry
// lines. They need a map of moisture and are left out.
#include "air.h"
#include <unordered_map>

namespace parametric {
namespace {
using Thunderstorm = Weather::Thunderstorm;
using Column = Weather::Column;
constexpr int homeLevel = 10; // tiles of 131 km, by which they are found again
uint64_t keyOf(const Tile& t) { return uint64_t(t.face) << 48 | uint64_t(t.x) << 24 | uint64_t(t.z); }
Vec aside(const Vec& up, const Vec& way, double far) { return unit(up + way * (far / Planet::radius)); }
double apart(const Vec& a, const Vec& b) { return std::sqrt(dot(a - b, a - b)) * Planet::radius; }
} // namespace

// Everything here is worked out in the axes of the sky, and turned to the planet
// at the end. So a sky has the same storms wherever it is turned.
struct Weather::Air::Storms {
    std::vector<Thunderstorm> all;
    std::unordered_map<uint64_t, std::vector<uint32_t>> homes;
    explicit Storms(const Air& air);
    const Air& air;
    void columns(std::vector<Vec> up, double cell, Column* out, unsigned wanted) const {
        for (Vec& u : up) u = air.back(u);
        air.columns(up, cell, out, wanted);
    }
    // How the front lies at a place.
    struct Here { double front, lift; Vec into, wind; };
    Here look(const Vec& up) const;
    void line(const std::vector<Vec>& course, Random& random, int which);
    void group(const Tile& home, int which, std::vector<Thunderstorm>& to) const;
    void add(std::vector<Thunderstorm>& to, const Vec& up, const Vec& next, Vec axis, const Vec& ahead, double age, double size, double room, Random& random) const;
};

const Weather::Air::Storms& Weather::Air::storms() const {
    std::call_once(stormy, [&] { gathered = std::make_shared<const Storms>(*this); });
    return *gathered;
}

Weather::Air::Storms::Here Weather::Air::Storms::look(const Vec& up) const {
    const Vec e = unit(cross(up, std::abs(up[1]) < .999 ? Vec{0, 1, 0} : Vec{1, 0, 0})), f = cross(e, up);
    constexpr double step = 25e3;
    Column c[5];
    columns({up, aside(up, e, step), aside(up, e, -step), aside(up, f, step), aside(up, f, -step)}, 60000, c, 0);
    Here out;
    out.front = c[0].front;
    const Vec into = e * double(c[1].front - c[2].front) + f * double(c[3].front - c[4].front);
    out.into = into * (1 / (std::sqrt(dot(into, into)) + 1e-9));
    const Vec wind = air.turned(air.along(air.back(up)));
    out.wind = wind * (1 / std::sqrt(dot(wind, wind) + 1e-30));
    // Cold air on the move lifts, more so where a low is near. Dry air gives no
    // clouds however much it is lifted.
    const double y = std::abs(up[1]);
    const double moist = air.look.spread ? 1 - rules::step(9, 17, air.look.spread(air.back(up))) : 1;
    out.lift = rules::step(.10, .65, -c[0].warm) * rules::step(.36, .52, y) * (1 - rules::step(.86, .93, y)) * (.75 + .4 * std::max(0.f, -c[0].pressure)) * moist;
    return out;
}

void Weather::Air::Storms::add(std::vector<Thunderstorm>& to, const Vec& up, const Vec& next, Vec axis, const Vec& ahead, double age, double size, double room, Random& random) const {
    axis = unit(axis - up * dot(axis, up));
    Column c;
    columns({up}, 20000, &c, 0);
    const Layer& l = c.layers[Towers];
    // They grow to their full height and stay there.
    const double grown = std::clamp(.30 + 1.45 * age, .34, 1.) * random.uniform(.88, 1) * size;
    to.push_back({up, next, axis, cross(up, axis) * (dot(cross(up, axis), ahead) < 0 ? -1. : 1.), l.base, l.base + float(grown) * (l.top - l.base), float(age), l.substance, 1, room > 0, float(room), l.substance == 0 ? uint8_t(1) : l.substance});
}

// Cells along a course, in stretches that each have a young and an old end.
void Weather::Air::Storms::line(const std::vector<Vec>& course, Random& random, int which) {
    std::vector<double> far{0};
    for (size_t k = 1; k < course.size(); ++k) far.push_back(far.back() + apart(course[k], course[k - 1]));
    if (far.back() < 45e3) return;
    const auto at = [&](double s) {
        const size_t k = std::clamp<size_t>(size_t(std::upper_bound(far.begin(), far.end(), s) - far.begin()), 1, far.size() - 1);
        const double t = std::clamp((s - far[k - 1]) / std::max(1., far[k] - far[k - 1]), 0., 1.);
        return unit(course[k - 1] * (1 - t) + course[k] * t);
    };
    double s = random.uniform(0, 12e3);
    while (s < far.back()) {
        const double long_ = std::min(random.uniform(90e3, 240e3), far.back() - s), gap = random.uniform(12e3, 24e3);
        const int count = std::max(3, int(long_ / gap));
        const double each = long_ / count;
        const Here here = look(at(s + long_ / 2));
        const Vec way = at(std::min(far.back(), s + long_)) - at(s);
        const bool youngFirst = dot(way, here.wind) > 0; // the end that the wind reaches first
        std::vector<Vec> up;
        std::vector<double> ages;
        for (int k = 0; k < count; ++k) {
            const double t = (k + .5) / count, age = std::clamp((youngFirst ? t : 1 - t) * 1.05 + random.normal(.10), .05, 1.);
            const Vec p = at(s + (k + .5 + random.uniform(-.2, .2)) * each);
            // Old ones fall behind, into the cold air.
            up.push_back(aside(p, here.into, 22e3 * (age - .35) + random.normal(2500)));
            ages.push_back(age);
        }
        for (int k = 0; k < count; ++k) add(all, up[size_t(k)], up[size_t(std::min(k + 1, count - 1))], way * (youngFirst ? 1. : -1.), here.into * -1., ages[size_t(k)], which ? .85 : 1, std::max(4e3, each * std::sqrt(std::max(0., 1 - std::pow(dot(unit(way), here.wind), 2)))), random);
        s += long_ + random.uniform(20e3, 90e3);
    }
}

// A few storms side by side: a cluster in the tropics, and elsewhere a loose
// group of smaller ones on a warm afternoon.
void Weather::Air::Storms::group(const Tile& home, int which, std::vector<Thunderstorm>& to) const {
    Random random{tupleHash({air.seed, home.face, home.x, home.z, which, 62})};
    const double n = double(home.count()) / 2, live = random.uniform();
    const double inZ = random.uniform(), inX = random.uniform();
    const Vec middle = towards(home.face, (double(home.x) + inX) / n - 1, (double(home.z) + inZ) / n - 1);
    Column c;
    columns({middle}, 60000, &c, 0);
    // A cold front that moves has its lines, and nothing beside them.
    if (c.state == ColdFront || c.state == WarmFront || (std::abs(c.front) < 280 && c.warm < 0)) return;
    const bool cluster = c.state == Tropics || c.state == Storm;
    const int count = cluster ? 4 + int(4.999 * random.uniform()) : 3 + int(2.999 * random.uniform());
    const double hides = count * (cluster ? 1.5e8 : 2.5e8), room = std::pow(128. * (1 << homeLevel), 2) / 3;
    if (live * hides > air.towers(air.back(middle)) * room) return;
    const Vec wind = look(middle).wind, across = cross(middle, wind);
    std::vector<Vec> up;
    for (int k = 0; k < 40 && int(up.size()) < count; ++k) {
        const double spread = cluster ? 19e3 : 15e3;
        const double beside = random.normal(spread), along = random.normal(spread);
        const Vec p = aside(aside(middle, wind, along), across, beside);
        if (std::none_of(up.begin(), up.end(), [&](const Vec& o) { return apart(o, p) < 9e3; })) up.push_back(p);
    }
    // One after the other downwind, so that each bank reaches to a neighbor.
    std::sort(up.begin(), up.end(), [&](const Vec& a, const Vec& b) { return dot(a, wind) < dot(b, wind); });
    for (size_t k = 0; k < up.size(); ++k) {
        const double age = std::clamp((double(k) + .5) / double(up.size()) + random.normal(.15), .05, 1.);
        const bool near = k + 1 < up.size() && apart(up[k], up[k + 1]) < 32e3;
        add(to, up[k], near ? up[k + 1] : up[k], across, wind, age, cluster ? 1 : .72, 0, random);
    }
}

Weather::Air::Storms::Storms(const Air& air) : air(air) {
    if (air.look.grid) {
        // Index exactly the offered cells, even when the background is clear.
        all = air.look.grid->storms;
        for (size_t k = 0; k < all.size(); ++k)
            homes[keyOf(Planet::under(all[k].up, homeLevel))].push_back(uint32_t(k));
        return;
    }
    // Each front is followed along a line at some distance ahead of it, a second
    // one further into the warm air here and there.
    const auto places = [&] {
        std::vector<Vec> out;
        constexpr int count = 60000;
        for (int k = 0; k < count; ++k) {
            const double y = 1 - (2 * k + 1.) / count, r = std::sqrt(1 - y * y), a = k * M_PI * (3 - std::sqrt(5.));
            out.push_back({r * std::cos(a), y, r * std::sin(a)});
        }
        return out;
    }();
    std::vector<Column> sky(places.size());
    parallel(int(places.size() / 1000), [&](int part) {
        columns({places.begin() + part * 1000, places.begin() + (part + 1) * 1000}, 60000, &sky[size_t(part) * 1000], 0);
    });
    const Wave wet(air.seed, 700e3, 30), gaps(air.seed, 420e3, 31);
    for (int which = 0; which < 2; ++which) {
        const double ahead = which ? -190 : -70; // km, into the warm air
        const auto strong = [&](const Vec& up, const Here& h) {
            const F3 q{F{} + float(up[0]), F{} + float(up[1]), F{} + float(up[2])};
            if (h.lift < .12) return false; // no gap in the noise makes up for that
            return h.lift * (air.look.spread ? 1 : rules::clip(.75 + .45 * wet(q)[0], 0, 1.2)) + .16 * gaps(q)[0] > (which ? .62 : .30);
        };
        std::vector<Vec> walked;
        std::unordered_map<uint64_t, std::vector<uint32_t>> cells; // to find them by place
        const auto taken = [&](const Vec& p) {
            for (int k = 0; k < 9; ++k) {
                const Vec e = unit(cross(p, std::abs(p[1]) < .999 ? Vec{0, 1, 0} : Vec{1, 0, 0})), q = aside(aside(p, e, (k % 3 - 1) * 60e3), cross(e, p), (k / 3 - 1) * 60e3);
                const auto found = cells.find(keyOf(Planet::under(q, homeLevel)));
                if (found == cells.end()) continue;
                for (uint32_t i : found->second) if (apart(walked[i], p) < 60e3) return true;
            }
            return false;
        };
        for (size_t k = 0; k < places.size(); ++k) {
            if (std::abs(sky[k].front - ahead) > 45 || sky[k].warm > -.05) continue;
            Vec p = places[k];
            // Onto the line first.
            Here h = look(p);
            for (int i = 0; i < 4; ++i) p = aside(p, h.into, (ahead - h.front) * 900), h = look(p);
            if (std::abs(h.front - ahead) > 20 || !strong(p, h) || taken(p)) continue;
            std::vector<Vec> course[2];
            for (int side = 0; side < 2; ++side) {
                Vec q = p, last{};
                Here g = h;
                for (int step = 0; step < 400; ++step) {
                    Vec way = cross(q, g.into) * (step ? 1. : side ? 1. : -1.);
                    if (step && dot(way, last) < 0) way = way * -1.;
                    last = way;
                    q = aside(q, way, 12e3);
                    g = look(q);
                    q = aside(q, g.into, std::clamp(ahead - g.front, -9., 9.) * 1000);
                    if (std::abs(g.front - ahead) > 60 || !strong(q, g) || taken(q)) break;
                    // Where a front curls up, the way would lead in circles.
                    const auto& own = course[side];
                    if (own.size() > 8 && std::any_of(own.begin(), own.end() - 8, [&](const Vec& o) { return apart(o, q) < 60e3; })) break;
                    if (side && std::any_of(course[0].begin(), course[0].end(), [&](const Vec& o) { return apart(o, q) < 60e3; }) && own.size() > 8) break;
                    course[side].push_back(q);
                }
            }
            std::vector<Vec> whole(course[0].rbegin(), course[0].rend());
            whole.push_back(p);
            whole.insert(whole.end(), course[1].begin(), course[1].end());
            for (const Vec& q : whole) cells[keyOf(Planet::under(q, homeLevel))].push_back(uint32_t(walked.size())), walked.push_back(q);
            Random random{tupleHash({air.seed, int64_t(k), which, 67})};
            line(whole, random, which);
        }
    }
    const int64_t n = Tile{0, homeLevel}.count();
    std::vector<std::vector<Thunderstorm>> groups(size_t(6 * n));
    parallel(int(6 * n), [&](int row) {
        for (int64_t x = 0; x < n; ++x)
            for (int which = 0; which < 3; ++which) group({int(row / n), homeLevel, x, row % n}, which, groups[size_t(row)]);
    });
    for (const auto& g : groups) all.insert(all.end(), g.begin(), g.end());
    // Anvils merge with a sheet that is there already.
    std::vector<Vec> up;
    for (const Thunderstorm& s : all) up.push_back(s.up);
    std::vector<Column> above(up.size());
    columns(up, 20000, above.data(), 1 << Upper);
    for (size_t k = 0; k < all.size(); ++k) {
        all[k].anvil = 1 - .8f * above[k].layers[Upper].cover;
        all[k].up = air.back(all[k].up), all[k].next = air.back(all[k].next), all[k].axis = air.back(all[k].axis), all[k].ahead = air.back(all[k].ahead);
        homes[keyOf(Planet::under(all[k].up, homeLevel))].push_back(uint32_t(k));
    }
}

// A place some 55 km before a line of storms, with little else in the sky.
Vec Weather::Air::beforeStorms() const {
    const Storms storms(*this);
    Vec best = home;
    double most = -1e9;
    for (const Thunderstorm& s : storms.all) {
        if (!s.line || s.age < .35 || s.age > .7) continue;
        int near = 0;
        for (const Thunderstorm& o : storms.all) near += o.line && dot(o.up, s.up) > std::cos(60 * km);
        if (near < 5) continue;
        const Vec p = aside(s.up, storms.look(s.up).into, -55e3);
        int close = 0;
        for (const Thunderstorm& o : storms.all) close += dot(o.up, p) > std::cos(35 * km);
        Column c;
        columns({p}, 15000, &c, 15);
        const double good = std::min(near, 8) - 12 * close - 6 * (c.layers[Lower].cover + c.layers[Middle].cover) - 3 * c.layers[Upper].cover;
        if (good > most) most = good, best = p;
    }
    return best;
}

std::vector<Thunderstorm> Weather::storms(const Tile& t) const {
    std::vector<Thunderstorm> out;
    if (t.level < 7 || (air->look.grid ? air->look.grid->storms.empty() : !kinds())) return out;
    const auto& storms = air->storms();
    const auto from = [&](const Tile& home) {
        const auto found = storms.homes.find(keyOf(home));
        if (found == storms.homes.end()) return;
        for (uint32_t k : found->second) if (Planet::under(storms.all[k].up, t.level) == t) out.push_back(storms.all[k]);
    };
    if (t.level <= homeLevel) {
        const int down = homeLevel - t.level;
        from({t.face, homeLevel, t.x >> down, t.z >> down});
    } else {
        const int64_t span = int64_t(1) << (t.level - homeLevel);
        for (int64_t z = 0; z < span; ++z)
            for (int64_t x = 0; x < span; ++x) from({t.face, homeLevel, t.x * span + x, t.z * span + z});
    }
    return out;
}

} // namespace parametric
