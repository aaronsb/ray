#include "landforms.h"
#include "rules.h"
#include <algorithm>
#include <cmath>

namespace parametric {
using namespace rules;
namespace {
using Vec = Landforms::Vec;
constexpr double km = 1 / 6371.; // of the radius

double dot(const Vec& a, const Vec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec cross(const Vec& a, const Vec& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
Vec plus(const Vec& a, const Vec& b, double s) { return {a[0] + s * b[0], a[1] + s * b[1], a[2] + s * b[2]}; }
Vec unit(const Vec& a) { return plus({}, a, 1 / std::sqrt(dot(a, a))); }
double mix(double a, double b, double t) { return a + (b - a) * t; }
double bell(double x, double wide) { const double t = std::max(0., 1 - x * x / (wide * wide)); return t * t; }
// The greater of two, without a fold where they meet.
double over(double a, double b, double round) {
    const double near = std::max(0., round - std::abs(a - b));
    return std::max(a, b) + near * near / (4 * round);
}

class Plates : public Landforms {
  public:
    Plates(int64_t seed, double edge, int plates) : grown(edge) {
        uint64_t state = mixed(uint64_t(seed) * 0x9E3779B97F4A7C15u + 77);
        const auto uniform = [&](double lo, double hi) { return lo + (hi - lo) * double((state = mixed(state + 0x9E3779B97F4A7C15u)) >> 11) * 0x1p-53; };
        // A round piece of a continent. How far a place is inside of it, near
        // its edge, is a number and what the two directions have in common.
        const auto grow = [&](const Vec& middle, double wide) {
            if (size % 4 == 0) pieces.push_back({}), pieces.back().from -= 1e6;
            Four4& to = pieces.back();
            to.from[size % 4] = (wide * wide - 2) / (2 * wide * km);
            for (int i = 0; i < 3; ++i) to.way[i][size % 4] = middle[i] / (wide * km);
            ++size;
        };
        const auto anywhere = [&] {
            const double y = uniform(-1, 1), a = uniform(0, 2 * M_PI), r = std::sqrt(1 - y * y);
            return Vec{r * std::cos(a), y, r * std::sin(a)};
        };
        const int drawn = 9 + int(uniform(0, 6)), count = plates ? std::clamp(plates, 3, 16) : drawn;
        for (int k = 0; k < count; ++k) {
            // The one of some places that is furthest from the others.
            Plate best;
            double room = -1;
            for (int i = 0; i < 8; ++i) {
                const Vec p = anywhere();
                double near = 4;
                for (const auto& o : all) near = std::min(near, 2 - 2 * dot(p, o.middle));
                if (near > room) room = near, best.middle = p;
            }
            // One draw in each statement. Compilers differ in the order in which
            // they work out the arguments of a call.
            const double speed = uniform(.5, 1);
            best.turn = plus({}, anywhere(), speed);
            best.weight = uniform(0, 1);
            all.push_back(best);
        }
        // Two plates of three carry a continent, made of a few round pieces that
        // lie toward where the plate goes. So it has mountains at its front and
        // a quiet coast at its back.
        const double wide = 2 / std::sqrt(double(count));
        for (int k = 0; k < count * 2 / 3; ++k) {
            const Plate& plate = all[k];
            const Vec way = cross(plate.turn, plate.middle), side = cross(plate.middle, way);
            const double large = uniform(.55, 1.15);
            all[k].weight += 1; // light rock stays up where plates meet
            for (int i = 0; i < 8; ++i) {
                const double size = uniform(.1, .42);
                const double aside = uniform(-.8, .8);
                const double ahead = uniform(-.25, .75);
                grow(unit(plus(plus(plate.middle, way, wide * ahead), side, wide * aside)), large * wide * size);
            }
        }
        for (size_t a = 0; a < all.size(); ++a)
            for (size_t b = a + 1; b < all.size(); ++b) {
                const Vec apart = plus(all[a].middle, all[b].middle, -1), turn = plus(all[a].turn, all[b].turn, -1);
                const double length = std::sqrt(dot(apart, apart));
                const double on = all[a].weight > all[b].weight ? 1 : -1;
                Border border{1 / (length * km), plus({}, cross(turn, apart), 1 / length), on};
                // Two continents that drift apart were one before. Halfway
                // between them its seam opened, and both keep the shape of it.
                const Vec half = unit(plus(all[a].middle, all[b].middle, 1));
                const bool neighbors = std::none_of(all.begin(), all.end(), [&](const Plate& o) { return dot(o.middle, half) > dot(all[a].middle, half) + 1e-9; });
                const double wide = uniform(420, 1000), long_ = uniform(900, 1700);
                if (neighbors && all[a].weight > 1 && all[b].weight > 1 && dot(border.meets, half) < -.15)
                    border.torn = wide, border.reach = long_, border.along = plus({}, unit(cross(apart, half)), 1 / km), border.key = mixed(uint64_t(a * 16 + b) ^ state);
                borders[a][b] = border, border.on = -on, borders[b][a] = border;
            }
    }

    std::vector<Landform> at(const std::vector<Vec>& up, double, const Noise& noise) const override {
        // Borders and coasts wind in and out.
        const auto wx = noise(60, 1 << 22, 1 << 19, .5), wy = noise(61, 1 << 22, 1 << 19, .5), wz = noise(62, 1 << 22, 1 << 19, .5);
        const auto coast = noise(63, 1 << 21, 1 << 15, .58), upland = noise(64, 1 << 21, 1 << 17, .5), broken = noise(65, 1 << 19, 1 << 16, .7);
        std::vector<Landform> out(up.size());
        for (size_t k = 0; k < up.size(); ++k) {
            const Vec p = unit({up[k][0] + .055 * wx[k], up[k][1] + .055 * wy[k], up[k][2] + .055 * wz[k]});
            const Edge e = edgeAt(p);
            const Ground g = groundAt(p);
            const double edge = -over(-over(g.inside + grown, e.grows, 300), -e.ends, 100);
            out[k] = shape(edge + (430 - 340 * e.torn) * coast[k], e, g.seam, upland[k], broken[k], wx[k]);
        }
        return out;
    }

  private:
    struct Plate { Vec middle, turn; double weight = 0; };
    typedef double Four __attribute__((vector_size(32)));
    struct Four4 { Four from{}, way[3]{}; }; // four pieces
    std::vector<Plate> all;
    std::vector<Four4> pieces;
    int size = 0; // of all pieces
    // Between each two plates: kilometers from there for a difference of what
    // they have in common with a place, and how fast they meet.
    struct Border {
        double far;
        Vec meets;
        double on;        // 1 where the first stays up, or -1
        double torn = 0;  // kilometers from there to the coasts of a continent that broke, or 0
        double reach = 0; // and how far along the border they go to both sides
        Vec along{};      // tells how far that is
        uint64_t key = 0;
    };
    std::array<std::array<Border, 16>, 16> borders;
    double grown = 0;

    // Kilometers to the edge of the continents, positive on them, and how much
    // of a seam between two old pieces is there.
    struct Ground { double inside, seam; };
    Ground groundAt(const Vec& p) const {
        constexpr double round = 300;
        Four most = Four{} - 1e6;
        std::array<Four, 24> in;
        for (size_t k = 0; k < pieces.size(); ++k) {
            const Four4& c = pieces[k];
            in[k] = c.from + p[0] * c.way[0] + p[1] * c.way[1] + p[2] * c.way[2];
            most = in[k] > most ? in[k] : most;
        }
        const double top = std::max(std::max(most[0], most[1]), std::max(most[2], most[3]));
        // Pieces that end at about the same place grow together there.
        Four sum{}, next = Four{} - 1e6;
        for (size_t k = 0; k < pieces.size(); ++k) {
            const Four near = in[k] - top + round, rest = in[k] < top ? in[k] : Four{} - 1e6;
            sum += near > 0 ? near * near : Four{}, next = rest > next ? rest : next;
        }
        const double second = std::max(std::max(next[0], next[1]), std::max(next[2], next[3]));
        return {top + (sum[0] + sum[1] + sum[2] + sum[3] - round * round) / (4 * round), bell(top - second, 260) * step(-100, 250, second + grown)};
    }

    // A line that winds, the same from both sides: kilometers for kilometers.
    static double winds(double t, uint64_t key) {
        double out = 0, tall = 210;
        for (double wave = 1500; wave > 100; wave *= .5, tall *= .55, key = mixed(key + 1)) {
            const double u = t / wave, c = std::floor(u), f = u - c;
            const auto value = [&](double i) { return double(mixed(key ^ uint64_t(int64_t(c + i)) * 0x9E3779B97F4A7C15u)) * 0x1p-63 - 1; };
            const double r = 1 - f;
            out += tall * 1.5 * (r * r * r * value(-1) + (3 * f * f * f - 6 * f * f + 4) * value(0) + (3 * r * r * r - 6 * r * r + 4) * value(1) + f * f * f * value(2)) / 6;
        }
        return out;
    }

    // What the borders of plates do at a place.
    struct Edge {
        double ridge = 0, rift = 0;            // where plates part
        double trench = 0, arc = 0, front = 0, high = 0; // where they meet
        double near = 0;
        double grows = -1e4, ends = 1e4, torn = 0; // where a continent broke: its coast from inside and from outside, and how surely
    };
    Edge edgeAt(const Vec& p) const {
        std::array<double, 16> m;
        double most = -1;
        for (size_t k = 0; k < all.size(); ++k) most = std::max(most, m[k] = dot(p, all[k].middle));
        Edge out;
        for (size_t a = 0; a < all.size(); ++a) {
            // Only the two plates that lie closest have a border here. Beyond a
            // corner of three it fades out.
            const double off = most - m[a];
            if (off >= .05) continue;
            for (size_t b = 0; b < all.size(); ++b) {
                if (b == a || m[b] > m[a] || (m[b] == m[a] && b < a)) continue;
                const Border& border = borders[a][b];
                const double x = (m[a] - m[b]) * border.far; // kilometers from the border, toward a
                if (x > 2400) continue;
                const double closing = dot(border.meets, p), here = step(.05, 0, off);
                const double parts = here * step(.1, .5, -closing), meets = here * step(.1, .5, closing);
                if (border.torn > 0) {
                    const double t = dot(border.along, p), sure = step(border.reach + 500, border.reach, std::abs(t)) * step(.05, .01, off);
                    if (sure > 0) {
                        // The coast lies on the same line for both, moved apart.
                        const double inland = x - border.torn - (a < b ? 1 : -1) * winds(t, border.key);
                        const double block = std::min(std::min(inland, 1500 - inland), border.reach - std::abs(t));
                        out.grows = std::max(out.grows, mix(-3000, block, sure)), out.ends = std::min(out.ends, mix(inland, 3000, std::pow(1 - sure, 2)));
                        out.torn = std::max(out.torn, sure * bell(inland, 900));
                    }
                }
                if (parts > 0) {
                    out.ridge = std::max(out.ridge, parts * std::max(0., 1 - std::sqrt(std::abs(x) / 2400)));
                    out.rift = std::max(out.rift, parts * bell(x, 60));
                }
                if (meets > 0) {
                    // The heavier one goes down, and behind the edge of the other
                    // its rock comes up again.
                    const double on = border.on * x;
                    out.trench = std::max(out.trench, meets * bell(on + 70, 90)), out.arc = std::max(out.arc, meets * bell(on - 190, 110));
                    out.front = std::max(out.front, meets * bell(on - 170, on < 170 ? 420 : 560)), out.high = std::max(out.high, meets * bell(on - 560, 760));
                    out.near = std::max(out.near, meets * bell(x, 700));
                }
            }
        }
        return out;
    }

    static Landform shape(double s, const Edge& e, double seam, double upland, double broken, double wide) {
        const double land = step(-130, 10, s); // 0 on the floor of an ocean, 1 from the edge of a shelf on
        // Heights are in meters and distances in kilometers. The depths of
        // floors, ridges and shelves and the height of continents follow means
        // of the Earth roughly. The widths, and how high chains and arcs rise,
        // were chosen by eye until the planet met the limits in
        // tests/landforms.cpp.
        // The floor gets deeper as it cools, away from the ridge that made it.
        double floor = -5300 + 2900 * e.ridge - 500 * e.rift + 260 * wide;
        floor += (4700 + 1500 * broken) * e.arc - 3300 * e.trench;
        // A shelf is wide at a quiet coast and narrow at a front.
        const double shelf = (160 + 110 * clip(wide, -1, 1)) * (1 - .8 * e.near);
        const double inland = s - shelf, far = 1 - std::exp(-std::max(0., inland) / 420);
        double ground = inland < 0 ? -150 * std::pow(std::min(1., -inland / shelf), 1.5) : 12 + 60 * std::min(1., inland / 60) + far * (60 + over(0, 270 + 420 * upland + 200 * wide, 300));
        const double chain = e.front * step(-1.6, .1, broken);
        // Where two old pieces met, their mountains have worn down since.
        const double old = seam * step(-.9, .5, broken + .4 * upland) * step(60, 350, inland) * (1 - e.near);
        ground += 1700 * chain + 2300 * e.high * e.front + 500 * e.high + 1000 * old - 500 * e.rift;
        Landform out;
        out.height = mix(floor, ground, land);
        out.mountains = clip(land * std::max(1.25 * chain, .6 * old) + (1 - land) * .8 * e.arc, 0, 1);
        out.worn = clip(step(0, .3, old - chain), 0, 1);
        out.detail = mix(.35 + .4 * e.ridge + .6 * e.arc, 1, land);
        return out;
    }
};
} // namespace

std::shared_ptr<const Landforms> plates(int64_t seed, double edge, int count) { return std::make_shared<Plates>(seed, edge, count); }

} // namespace parametric
