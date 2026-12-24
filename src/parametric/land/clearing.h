#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <vector>

namespace parametric {

// Places without plants: boxes over x and z of the scene, without a floor or a
// ceiling. Land and Planet ask it for every plant, so all levels of detail
// leave out the same ones. It never changes, so any thread may ask.
class Clearing {
  public:
    using Vec = std::array<double, 3>;
    struct Box { double x0, z0, x1, z1; }; // the lowest x and z, then the highest

    explicit Clearing(std::vector<Box> list) : boxes(std::move(list)) {
        for (uint32_t i = 0; i < boxes.size(); ++i) {
            const auto& b = boxes[i];
            const double wide = (std::floor(b.x1 / side) - std::floor(b.x0 / side) + 1) * (std::floor(b.z1 / side) - std::floor(b.z0 / side) + 1);
            if (wide > 256) { large.push_back(i); continue; }
            for (auto x = index(b.x0); x <= index(b.x1); ++x)
                for (auto z = index(b.z0); z <= index(b.z1); ++z) squares[{x, z}].push_back(i);
        }
        // Boxes of one town are sorted into bins once, for all its tiles.
        Around every;
        every.boxes = boxes;
        const double far = every.bound({-1e12, -1e12, 1e12, 1e12});
        if (far <= 512 * 32) every.sort(int(far / 8) + 1), together = std::make_shared<const Around>(std::move(every));
    }
    // The same on a ball around 0. The scene has its origin at a place of the
    // world, and three axes.
    Clearing(std::vector<Box> list, const Vec& origin, const Vec& east, const Vec& up, const Vec& south) : Clearing(std::move(list)) {
        ball = true, at = origin, axis = {east, up, south};
    }

    // x and z in the scene.
    std::array<double, 2> place(const Vec& world) const {
        const Vec d{world[0] - at[0], world[1] - at[1], world[2] - at[2]};
        return {dot(axis[0], d), dot(axis[2], d)};
    }

    // The boxes near a tile, sorted into bins, so that a question costs a few
    // nanoseconds.
    class Around {
      public:
        bool holds(double x, double z) const {
            if (!(x >= all.x0 && x <= all.x1 && z >= all.z0 && z <= all.z1)) return false;
            const auto& bin = bins[size_t(row(z)) * n + column(x)];
            if (bin.full) return true;
            for (uint32_t k = bin.first; k < bin.last; ++k)
                if (const auto& b = boxes[list[k]]; x >= b.x0 && x <= b.x1 && z >= b.z0 && z <= b.z1) return true;
            return false;
        }
        bool holds(const std::array<double, 2>& p) const { return holds(p[0], p[1]); }
        // False if no box touches an area.
        bool near(const Box& a) const {
            if (a.x0 > all.x1 || a.x1 < all.x0 || a.z0 > all.z1 || a.z1 < all.z0) return false;
            for (int j = row(a.z0), end = row(a.z1), left = column(a.x0), right = column(a.x1); j <= end; ++j)
                for (int i = left; i <= right; ++i) {
                    const auto& bin = bins[size_t(j) * n + i];
                    if (bin.full) return true;
                    for (uint32_t k = bin.first; k < bin.last; ++k)
                        if (const auto& b = boxes[list[k]]; a.x0 <= b.x1 && a.x1 >= b.x0 && a.z0 <= b.z1 && a.z1 >= b.z0) return true;
                }
            return false;
        }

      private:
        friend class Clearing;
        struct Bin { uint32_t first = 0, last = 0; bool full = false; };
        std::vector<Box> boxes;
        std::vector<uint32_t> list;
        std::vector<Bin> bins;
        Box all{};
        int n = 0;
        double wide = 0, deep = 0; // bins for each meter
        int column(double x) const { return std::clamp(int((std::clamp(x, all.x0, all.x1) - all.x0) * wide), 0, n - 1); }
        int row(double z) const { return std::clamp(int((std::clamp(z, all.z0, all.z1) - all.z0) * deep), 0, n - 1); }
        // The part of an area that has boxes, and how far it goes.
        double bound(const Box& area) {
            all = {1e300, 1e300, -1e300, -1e300};
            for (const auto& b : boxes) all = {std::min(all.x0, b.x0), std::min(all.z0, b.z0), std::max(all.x1, b.x1), std::max(all.z1, b.z1)};
            all = {std::max(all.x0, area.x0), std::max(all.z0, area.z0), std::min(all.x1, area.x1), std::min(all.z1, area.z1)};
            return boxes.empty() ? 0 : std::max(all.x1 - all.x0, all.z1 - all.z0);
        }
        void sort(int bins_) {
            n = std::clamp(bins_, 1, 512);
            wide = n / std::max(1e-9, all.x1 - all.x0), deep = n / std::max(1e-9, all.z1 - all.z0);
            bins.assign(size_t(n) * n, {});
            const auto each = [&](auto&& work) {
                for (uint32_t k = 0; k < boxes.size(); ++k) {
                    const auto& b = boxes[k];
                    for (int j = row(b.z0); j <= row(b.z1); ++j)
                        for (int i = column(b.x0); i <= column(b.x1); ++i) work(k, i, j, bins[size_t(j) * n + i]);
                }
            };
            // A hair wider, so that rounding cannot fill a bin too early.
            const double hair = 1e-6;
            each([&](uint32_t k, int i, int j, Bin& bin) {
                const auto& b = boxes[k];
                bin.full |= b.x0 <= all.x0 + i / wide - hair && b.x1 >= all.x0 + (i + 1) / wide + hair && b.z0 <= all.z0 + j / deep - hair && b.z1 >= all.z0 + (j + 1) / deep + hair;
                ++bin.last;
            });
            uint32_t sum = 0;
            for (auto& bin : bins) {
                const uint32_t count = bin.full ? 0 : bin.last;
                bin.first = bin.last = sum, sum += count;
            }
            list.resize(sum);
            each([&](uint32_t k, int, int, Bin& bin) { if (!bin.full) list[bin.last++] = k; });
        }
    };

    // What to ask for a tile, or nothing if no box is near it.
    using Near = std::shared_ptr<const Around>;
    Near around(double x, double z, double reach) const {
        const Box area{x - reach, z - reach, x + reach, z + reach};
        std::vector<uint32_t> found = large;
        const auto x0 = index(area.x0), x1 = index(area.x1), z0 = index(area.z0), z1 = index(area.z1);
        for (auto it = squares.lower_bound({x0, z0}); it != squares.end() && it->first[0] <= x1;) {
            const auto [sx, sz] = it->first;
            if (sz < z0) { it = squares.lower_bound({sx, z0}); continue; }
            if (sz > z1) { it = squares.lower_bound({sx + 1, z0}); continue; }
            if (together) return together;
            found.insert(found.end(), it->second.begin(), it->second.end()), ++it;
        }
        std::sort(found.begin(), found.end());
        found.erase(std::unique(found.begin(), found.end()), found.end());
        Around out;
        for (auto i : found)
            if (const auto& b = boxes[i]; b.x0 <= area.x1 && b.x1 >= area.x0 && b.z0 <= area.z1 && b.z1 >= area.z0) out.boxes.push_back(b);
        if (out.boxes.empty()) return {};
        if (together) return together;
        out.bound(area), out.sort(int(3 * std::sqrt(double(out.boxes.size()))));
        return std::make_shared<const Around>(std::move(out));
    }
    // Around a place of the world. The other side of the ball has the same x
    // and z, and no boxes.
    Near around(const Vec& middle, double reach) const {
        if (ball && dot(axis[1], middle) <= 0) return {};
        const auto [x, z] = place(middle);
        return around(x, z, reach);
    }

  private:
    static constexpr double side = 128; // of the squares, about a tile of the finest level
    std::vector<Box> boxes;
    std::map<std::array<int64_t, 2>, std::vector<uint32_t>> squares;
    std::vector<uint32_t> large;
    std::shared_ptr<const Around> together;
    bool ball = false;
    Vec at{};
    std::array<Vec, 3> axis{Vec{1, 0, 0}, Vec{0, 1, 0}, Vec{0, 0, 1}};
    static int64_t index(double a) { return int64_t(std::floor(std::clamp(a, -1e12, 1e12) / side)); }
    static double dot(const Vec& a, const Vec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
};

// What is left of a cell of forest, in up to four parts, one for each quarter.
// s and t go from 0 to 1 along the cell, and so do the spreads.
struct Remains {
    struct Part { double s, t, ss, tt, share; };
    std::array<Part, 4> part;
    int count = 0;
    bool whole = true; // no box takes anything
    double share = 1;

    // The cell has its corners at x and z of the scene, along s first.
    Remains(const Clearing::Around& around, const std::array<std::array<double, 2>, 4>& corner) {
        const auto [x0, x1] = std::minmax({corner[0][0], corner[1][0], corner[2][0], corner[3][0]});
        const auto [z0, z1] = std::minmax({corner[0][1], corner[1][1], corner[2][1], corner[3][1]});
        if (!around.near({x0, z0, x1, z1})) return;
        // 8 x 8 tries, in rows that are shifted against each other. The cell is
        // small on its ball, so its sides are as good as parallel.
        constexpr int half = 4, n = 2 * half;
        const std::array<double, 2> &o = corner[0], e{corner[1][0] - o[0], corner[1][1] - o[1]}, f{corner[2][0] - o[0], corner[2][1] - o[1]};
        const auto at = [&](double s, double t) { return std::array<double, 2>{o[0] + s * e[0] + t * f[0], o[1] + s * e[1] + t * f[1]}; };
        static constexpr double shift[n] = {.5, .118, .736, .354, .972, .590, .208, .826};
        const auto tryS = [&](int i, int j) { return (i + shift[j]) / n; };
        struct Sum { double n = 0, s = 0, t = 0, ss = 0, tt = 0; } sums[4];
        int free = 0;
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) {
                const double s = tryS(i, j), t = (j + .5) / n;
                if (around.holds(at(s, t))) continue;
                auto& q = sums[(i >= half) + 2 * (j >= half)];
                ++free, ++q.n, q.s += s, q.t += t, q.ss += s * s, q.tt += t * t;
            }
        if (free == n * n) return;
        whole = false, share = double(free) / (n * n);
        for (int k = 0; k < 4; ++k) {
            const auto& q = sums[k];
            if (!q.n) continue;
            Part p{q.s / q.n, q.t / q.n, 0, 0, q.n / (n * n)};
            const double least = 1. / (12 * n * n); // of a single try
            p.ss = std::max(least, q.ss / q.n - p.s * p.s), p.tt = std::max(least, q.tt / q.n - p.t * p.t);
            // The middle of what lies on both sides of a street is the street.
            if (around.holds(at(p.s, p.t))) {
                double best = 1e30, s = p.s, t = p.t;
                for (int j = k / 2 * half, m = 0; m < half; ++m, ++j)
                    for (int i = k % 2 * half, o = 0; o < half; ++o, ++i) {
                        const double a = tryS(i, j), b = (j + .5) / n, d = (a - p.s) * (a - p.s) + (b - p.t) * (b - p.t);
                        if (d < best && !around.holds(at(a, b))) best = d, s = a, t = b;
                    }
                p.s = s, p.t = t;
            }
            part[count++] = p;
        }
    }
    Remains() = default;
};

} // namespace parametric
