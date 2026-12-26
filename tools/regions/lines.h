// From a map of labels on a globe to the lines between them. Knows nothing of
// climates or planets.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <numeric>
#include <vector>

namespace regions {

// Labels on a grid that goes around the globe: rows from the south pole to the
// north, cells from west to east, from -180 degrees on.
struct Labels {
    int wide = 0, high = 0;
    std::vector<int> cell;
    int at(int i, int j) const { return cell[size_t(j) * wide + (i % wide + wide) % wide]; }
    double area(int j) const { return (std::sin(M_PI * ((j + 1.) / high - .5)) - std::sin(M_PI * (double(j) / high - .5))) / 2 / wide; } // share of the globe
    std::map<int, double> shares() const {
        std::map<int, double> out;
        for (int j = 0; j < high; ++j) for (int i = 0; i < wide; ++i) out[at(i, j)] += area(j);
        return out;
    }
};

using Point = std::array<double, 2>; // degrees east and north
// A line with what lies on its left and on its right, as one goes along it with north above.
// It stays within -180 and 180 degrees. `closed` is a line whose last point is its first.
struct Line { int left, right; bool closed; std::vector<Point> points; };

// Gives each pole one label, and patches of fewer cells than `least` to the
// neighbor with the longest border. Cells count as wide as they are, against those at the equator.
inline Labels cleaned(Labels map, double least) {
    for (int j : {0, map.high - 1}) {
        std::map<int, int> count;
        for (int i = 0; i < map.wide; ++i) ++count[map.at(i, j)];
        const int most = std::max_element(count.begin(), count.end(), [](auto& a, auto& b) { return a.second < b.second; })->first;
        for (int i = 0; i < map.wide; ++i) map.cell[size_t(j) * map.wide + i] = most;
    }
    const int size = map.wide * map.high;
    for (bool changed = true; changed;) {
        changed = false;
        std::vector<char> seen(size, 0);
        std::vector<int> patch;
        for (int k = 0; k < size; ++k) {
            if (seen[k]) continue;
            patch.assign(1, k), seen[k] = 1;
            std::map<int, int> beside;
            double area = 0;
            bool pole = false;
            const int own = map.cell[k];
            for (size_t n = 0; n < patch.size(); ++n) {
                const int i = patch[n] % map.wide, j = patch[n] / map.wide;
                area += std::cos(((j + .5) / map.high - .5) * M_PI), pole |= !j || j == map.high - 1;
                for (const auto [x, y] : {std::array{i + 1, j}, {i - 1, j}, {i, j + 1}, {i, j - 1}}) {
                    if (y < 0 || y >= map.high) continue;
                    const int next = y * map.wide + (x + map.wide) % map.wide;
                    if (map.cell[next] != own) ++beside[map.cell[next]];
                    else if (!seen[next]) seen[next] = 1, patch.push_back(next);
                }
            }
            if (area >= least || pole || beside.empty()) continue;
            const int to = std::max_element(beside.begin(), beside.end(), [](auto& a, auto& b) { return a.second < b.second; })->first;
            for (int n : patch) map.cell[n] = to;
            changed = true;
        }
    }
    return map;
}

namespace detail {
// Keeps the points that lie more than `near` degrees off the line without them.
inline void thin(const std::vector<Point>& p, size_t a, size_t b, double near, std::vector<char>& keep) {
    if (b < a + 2) return;
    const double wide = std::cos((p[a][1] + p[b][1]) / 2 * M_PI / 180), x = (p[b][0] - p[a][0]) * wide, y = p[b][1] - p[a][1], length = x * x + y * y;
    double most = 0;
    size_t far = a;
    for (size_t k = a + 1; k < b; ++k) {
        const double u = (p[k][0] - p[a][0]) * wide, v = p[k][1] - p[a][1], t = length > 0 ? std::clamp((u * x + v * y) / length, 0., 1.) : 0;
        if (const double off = std::hypot(u - t * x, v - t * y); off > most) most = off, far = k;
    }
    if (most <= near) return;
    keep[far] = 1, thin(p, a, far, near, keep), thin(p, far, b, near, keep);
}
} // namespace detail

constexpr double longest = 5; // degrees between two points

// Every border once. Lines end where three labels meet. A stair of cells becomes
// a slope, and `near` says how far, in degrees, a point may lie off to be left out.
inline std::vector<Line> linesOf(const Labels& map, double near) {
    // Corners are numbered as their cell to the north-east. A corner has a border going east and one going north, or not.
    const int wide = map.wide, high = map.high;
    const auto east = [&](int i, int j) { return j > 0 && j < high && map.at(i, j) != map.at(i, j - 1); };
    const auto north = [&](int i, int j) { return j >= 0 && j < high && map.at(i, j) != map.at(i - 1, j); };
    const auto node = [&](int i, int j) { return size_t(j) * wide + (i % wide + wide) % wide; };
    const auto count = [&](int i, int j) { return east(i, j) + east(i - 1, j) + north(i, j) + north(i, j - 1); };
    std::vector<char> usedEast(size_t(wide) * (high + 1), 0), usedNorth = usedEast;
    // One step along a border that no line has taken yet. Which way: 0 east, 1 north, 2 west, 3 south.
    const auto step = [&](int& i, int& j, int way) {
        const int x = i - (way == 2), y = j - (way == 3);
        if (!(way & 1 ? north(x, y) : east(x, y))) return false;
        auto& used = (way & 1 ? usedNorth : usedEast)[node(x, y)];
        if (used) return false;
        used = 1, i += way == 0, i -= way == 2, j += way == 1, j -= way == 3;
        return true;
    };
    std::vector<Line> out;
    const auto trace = [&](int i, int j, int way) {
        const int i0 = i, j0 = j;
        if (!step(i, j, way)) return;
        const int a = way == 0 ? map.at(i0, j0) : way == 1 ? map.at(i0 - 1, j0) : way == 2 ? map.at(i0 - 1, j0 - 1) : map.at(i0, j0 - 1);
        const int b = way == 0 ? map.at(i0, j0 - 1) : way == 1 ? map.at(i0, j0) : way == 2 ? map.at(i0 - 1, j0) : map.at(i0 - 1, j0 - 1);
        const auto place = [&](int x, int y) { return Point{360. * x / wide - 180, 180. * y / high - 90}; };
        std::vector<Point> p{place(i0, j0), place(i, j)};
        bool loop = false;
        while (count(i, j) == 2) {
            if (node(i, j) == node(i0, j0)) { loop = true; break; }
            for (int w = 0; w < 4; ++w) if (step(i, j, w)) break;
            p.push_back(place(i, j));
        }
        // Around a pole a line comes back 360 degrees further on.
        const double turn = loop ? p.back()[0] - p[0][0] : 0;
        std::vector<Point> q;
        if (!loop) q.push_back(p[0]);
        for (size_t k = 1; k < p.size(); ++k) q.push_back({(p[k - 1][0] + p[k][0]) / 2, (p[k - 1][1] + p[k][1]) / 2});
        q.push_back(loop ? Point{q[0][0] + turn, q[0][1]} : p.back());
        p = q;
        for (size_t k = 1; k + 1 < p.size(); ++k) for (int e : {0, 1}) q[k][e] = (p[k - 1][e] + 2 * p[k][e] + p[k + 1][e]) / 4;
        std::vector<char> keep(q.size(), 0);
        keep.front() = keep.back() = 1;
        if (loop && !turn) {
            size_t far = 0;
            const auto off = [&](size_t k) { return std::hypot((q[k][0] - q[0][0]) * std::cos(q[0][1] * M_PI / 180), q[k][1] - q[0][1]); };
            for (size_t k = 1; k + 1 < q.size(); ++k) if (off(k) > off(far)) far = k;
            // Three points at least, or it is no patch any more.
            const size_t third = far > q.size() - far ? far / 2 : (far + q.size()) / 2;
            keep[far] = keep[std::min(third, q.size() - 1)] = 1;
            detail::thin(q, 0, far, near, keep), detail::thin(q, far, q.size() - 1, near, keep);
        } else {
            detail::thin(q, 0, q.size() - 1, near, keep);
        }
        p.clear();
        for (size_t k = 0; k < q.size(); ++k) {
            if (!keep[k]) continue;
            // On a globe a parallel is no straight line, so a long way gets points in between.
            const Point from = p.empty() ? q[k] : p.back();
            const int parts = std::max(1, int(std::ceil(std::max(std::abs(q[k][0] - from[0]), std::abs(q[k][1] - from[1])) / longest)));
            for (int n = 1; n < parts; ++n) p.push_back({from[0] + (q[k][0] - from[0]) * n / parts, from[1] + (q[k][1] - from[1]) * n / parts});
            p.push_back(q[k]);
        }

        // Cut at the date line, and bring each piece back to between -180 and 180.
        std::vector<Line> pieces;
        long before = 0;
        const auto add = [&](const Point& s, const Point& e) {
            const long k = long(std::floor(((s[0] + e[0]) / 2 + 180) / 360));
            if (pieces.empty() || k != before) pieces.push_back({a, b, false, {{s[0] - 360. * k, s[1]}}});
            pieces.back().points.push_back({e[0] - 360. * k, e[1]}), before = k;
        };
        for (size_t k = 1; k < p.size(); ++k) {
            const double lo = std::min(p[k - 1][0], p[k][0]), hi = std::max(p[k - 1][0], p[k][0]), cut = 360 * std::ceil((lo - 180) / 360) + 180;
            if (cut > lo && cut < hi) {
                const double t = (cut - p[k - 1][0]) / (p[k][0] - p[k - 1][0]);
                const Point middle{cut, p[k - 1][1] + t * (p[k][1] - p[k - 1][1])};
                add(p[k - 1], middle), add(middle, p[k]);
            } else {
                add(p[k - 1], p[k]);
            }
        }
        if (pieces.size() == 1 && !turn) pieces[0].closed = pieces[0].points.front() == pieces[0].points.back();
        else if (loop && pieces.size() > 1 && pieces.back().points.back()[0] == pieces[0].points[0][0]) { // it began in the middle of a piece
            auto& last = pieces.back().points;
            last.insert(last.end(), pieces[0].points.begin() + 1, pieces[0].points.end());
            pieces.erase(pieces.begin());
        }
        out.insert(out.end(), pieces.begin(), pieces.end());
    };
    for (int j = 1; j < high; ++j) for (int i = 0; i < wide; ++i) if (count(i, j) > 2) for (int w = 0; w < 4; ++w) trace(i, j, w);
    for (int j = 1; j < high; ++j) for (int i = 0; i < wide; ++i) for (int w : {0, 1}) trace(i, j, w);
    return out;
}

// The share of the globe on each side of such lines, from the lines alone and what lies at the poles.
inline std::map<int, double> sharesOf(const std::vector<Line>& lines, int south, int north) {
    std::map<int, double> out;
    out[south] += .5, out[north] += .5;
    for (const Line& l : lines)
        for (size_t k = 1; k < l.points.size(); ++k) {
            const double x = (l.points[k][0] - l.points[k - 1][0]) * M_PI / 180, a = l.points[k - 1][1] * M_PI / 180, b = l.points[k][1] * M_PI / 180;
            const double under = x * (std::abs(b - a) < 1e-9 ? std::sin(a) : (std::cos(a) - std::cos(b)) / (b - a)) / (4 * M_PI); // of the sine of the latitude
            out[l.left] -= under, out[l.right] += under;
        }
    return out;
}

} // namespace regions
