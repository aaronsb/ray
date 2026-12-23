#pragma once
// Lamps of a landscape, the light that surfaces pass on, and the tree that
// merges both with distance. Nothing here needs a renderer.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <queue>
#include <random>
#include <vector>

namespace lamp_tree {
constexpr float pi = 3.14159265f;
using Vec = std::array<float, 3>;
inline float dot(const Vec& a, const Vec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline Vec cross(const Vec& a, const Vec& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
inline Vec along(const Vec& a, const Vec& b, float t) { return {a[0] + t * b[0], a[1] + t * b[1], a[2] + t * b[2]}; }
inline Vec unit(const Vec& a) { const float n = std::max(1e-20f, std::sqrt(dot(a, a))); return {a[0] / n, a[1] / n, a[2] / n}; }

// As in field/lamps.glsl. light is over the square of the distance, averaged
// over all directions, so 4 pi times it is all that the lamp gives off.
struct Lamp {
    Vec at;
    float radius;
    Vec light;
    float focus;
    Vec aim;
    uint32_t own;
    float reach;
    uint32_t next, soft;
    float peak;
};
static_assert(sizeof(Lamp) == 64);

// So that the beam is half as bright this far from its middle, in radians.
inline float focusOf(float half) { return half <= 0 || half >= 3.1415f ? 0 : std::log(2.f) / (1 - std::cos(half)); }
// The middle of a beam against the mean over all directions, as in beamShare.
inline float peakOf(float focus) { return focus > 0 ? .98f * 2 * focus / (1 - std::exp(-2 * focus)) + .02f : 1; }
// A surface that light falls on shines with the cosine of the angle to its
// normal, 4 times that against the mean over all directions. For soft lamps
// focus is the share of that in a group whose sides face different ways.
constexpr float softLength = 2 / 3.f, softPeak = 4;
inline float beamShare(const Lamp& l, const Vec& from) {
    if (l.soft) return 1 - l.focus + 4 * l.focus * std::max(0.f, dot(l.aim, from));
    if (l.focus <= 0) return 1;
    return .98f * 2 * l.focus / (1 - std::exp(-2 * l.focus)) * std::exp(l.focus * (dot(l.aim, from) - 1)) + .02f;
}
// How long the mean of all directions of a beam is, and back. Beams merge by
// their means, so a ring of floodlights becomes a lamp for all sides.
inline float lengthOf(float focus) { return focus < 1e-3f ? focus / 3 : 1 / std::tanh(focus) - 1 / focus; }
inline float focusFrom(float length) { return length < 1e-3f ? 0 : length * (3 - length * length) / std::max(1e-4f, 1 - length * length); }
inline float bright(const Vec& c) { return dot(c, {.2126f, .7152f, .0722f}); }

// Many lamps as one, with the light of all.
inline Lamp merged(const Lamp* from, const Lamp* to) {
    Lamp group{};
    Vec mean{};
    float total = 0;
    group.soft = 1;
    for (auto* l = from; l != to; ++l) group.soft &= l->soft;
    for (auto* l = from; l != to; ++l) {
        const float w = std::max(1e-20f, bright(l->light)), length = l->soft ? softLength * l->focus : lengthOf(l->focus);
        total += w;
        group.own = (group.own ^ l->own) * 0x01000193u;
        for (int k = 0; k < 3; ++k) group.at[k] += w * l->at[k], group.light[k] += l->light[k], mean[k] += w * length * l->aim[k];
    }
    for (int k = 0; k < 3; ++k) group.at[k] /= total, mean[k] /= total;
    const float length = std::sqrt(dot(mean, mean));
    group.focus = group.soft ? std::min(1.f, length / softLength) : focusFrom(length);
    if (length > 0) group.aim = unit(mean);
    for (auto* l = from; l != to; ++l) {
        const Vec d = along(l->at, group.at, -1);
        group.reach = std::max(group.reach, std::sqrt(dot(d, d)) + (l->soft ? 0 : l->radius));
        group.radius = std::max(group.radius, l->radius);
        group.peak = std::max(group.peak, l->peak);
    }
    group.radius = std::max(group.radius, .5f * group.reach);
    group.reach = std::max(group.reach, 1e-3f);
    return group;
}

// Puts one half of the lamps before the other, along the widest side of their
// box, and tells how wide that is.
inline float halve(Lamp* from, Lamp* to) {
    Vec lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for (auto* l = from; l != to; ++l)
        for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], l->at[k]), hi[k] = std::max(hi[k], l->at[k]);
    int side = 0;
    for (int k = 1; k < 3; ++k)
        if (hi[k] - lo[k] > hi[side] - lo[side]) side = k;
    std::nth_element(from, from + (to - from) / 2, to, [&](const auto& a, const auto& b) { return a.at[side] < b.at[side]; });
    return hi[side] - lo[side];
}

// Writes the group before its parts, and in each entry where the next one
// beside it stands.
inline void grow(Lamp* from, Lamp* to, std::vector<Lamp>& out) {
    const size_t at = out.size();
    out.push_back(to - from == 1 ? *from : merged(from, to));
    if (to - from > 1) {
        halve(from, to);
        auto* half = from + (to - from) / 2;
        grow(from, half, out), grow(half, to, out);
    }
    out[at].next = uint32_t(out.size());
}

// One tree for each kind, side by side. A beam would lose its direction beside
// the ground that it lights.
inline std::vector<Lamp> trees(std::vector<Lamp>& all) {
    std::vector<Lamp> out;
    out.reserve(2 * all.size());
    const auto beams = std::partition(all.begin(), all.end(), [](const Lamp& l) { return !l.soft && l.focus > 1; });
    const auto lamps = std::partition(beams, all.end(), [](const Lamp& l) { return !l.soft; });
    for (const auto& [a, b] : {std::pair{all.begin(), beams}, {beams, lamps}, {lamps, all.end()}})
        if (a != b) grow(&*a, &*a + (b - a), out);
    return out;
}

// The light at a place without shadows, on a surface that faces up, and how
// many entries of the tree it takes. As lampRough and lampLight in
// field/lamps.glsl, for the tests.
inline float roughAt(const std::vector<Lamp>& tree, const Vec& p, int& steps) {
    float sum = 0;
    for (size_t i = 0; i < tree.size(); ++steps) {
        const auto& s = tree[i];
        const Vec d = along(s.at, p, -1);
        const float middle = std::sqrt(dot(d, d));
        if (s.reach > .8f * middle) { ++i; continue; }
        i = s.next;
        sum += bright(s.light) * beamShare(s, unit({-d[0], -d[1], -d[2]})) / std::max(s.radius * s.radius, middle * middle);
    }
    return .5f * sum;
}
inline float lightAt(const std::vector<Lamp>& tree, const Vec& p, const Vec& up, float step, int& steps) {
    float sum = 0;
    for (size_t i = 0; i < tree.size(); ++steps) {
        const auto& s = tree[i];
        const Vec d = along(s.at, p, -1);
        const float middle = std::sqrt(dot(d, d));
        if (s.reach > 0) {
            const float near = std::max(middle - s.reach, 2.f), wide = s.reach / std::max(middle, s.reach);
            if (bright(s.light) * s.peak / (near * near) * wide * wide > step) { ++i; continue; }
        }
        i = s.next;
        const float far = std::max(middle, s.radius);
        const Vec to = unit(d);
        sum += bright(s.light) * beamShare(s, {-to[0], -to[1], -to[2]}) / (far * far) * std::max(0.f, dot(to, up));
    }
    return sum;
}

// ---- Light that surfaces pass on

struct Hit {
    bool any = false;
    Vec at{}, up{}, back{}; // the normal, and the part of each color that comes back
    float far = 0;
};
using Cast = std::function<Hit(const Vec& from, const Vec& direction)>;

struct Bounced {
    std::vector<Lamp> soft;
    int deepest = 0;  // bounces that were followed
    int casts = 0;
};

// A direction from a beam, or from a white surface that faces aim. u and v are
// even numbers below 1.
inline Vec sample(const Lamp& l, float u, float v) {
    float c;
    if (l.soft) c = std::sqrt(1 - u);
    else if (l.focus <= 0) c = 1 - 2 * u;
    else c = std::max(-1.f, 1 + std::log(u + (1 - u) * std::exp(-2 * l.focus)) / l.focus);
    const float s = std::sqrt(std::max(0.f, 1 - c * c)), a = 2 * pi * v;
    const Vec w = l.soft || l.focus > 0 ? l.aim : Vec{0, 1, 0}, x = unit(std::abs(w[0]) < .9f ? cross(w, {1, 0, 0}) : cross(w, {0, 1, 0})), y = cross(w, x);
    Vec d{};
    for (int k = 0; k < 3; ++k) d[k] = c * w[k] + s * (std::cos(a) * x[k] + std::sin(a) * y[k]);
    return d;
}

// Follows the light of the lamps from surface to surface. The source with the
// most light left goes first. Each sends some rays, and where they land, new
// soft sources shine. One stops when what it would add, at the places that it
// reaches, is too little for an eye beside the light that they have. Then the
// rest of its bounces is added at once, since each is the same part of the one
// before: 1 + q + q^2 + ... = 1 / (1 - q).
inline Bounced follow(const std::vector<Lamp>& lamps, const Cast& cast, float dark, int mostGroups = 160) {
    constexpr float eye = .02f;
    constexpr int rays = 16;
    Bounced out;
    std::mt19937 dice(1);
    std::uniform_real_distribution<float> even(0, 1);
    struct Source { float left; std::vector<Lamp> parts; int depth; };
    const auto less = [](const Source& a, const Source& b) { return a.left < b.left; };
    std::priority_queue<Source, std::vector<Source>, decltype(less)> waiting(less);
    const auto put = [&](std::vector<Lamp> parts, int depth) {
        float left = 0;
        for (const auto& p : parts) left += bright(p.light);
        if (left > 0) waiting.push({left, std::move(parts), depth});
    };
    float most = 0;
    for (const auto& l : lamps) most = std::max(most, bright(l.light));

    // Where the light of a source lands, as up to `pieces` soft sources. Also
    // the part that lands anywhere, and how much of that comes back.
    const auto land = [&](const std::vector<Lamp>& parts, int count, int pieces, float& lands, float& back) {
        std::vector<Lamp> hits;
        float all = 0;
        for (const auto& p : parts) all += bright(p.light);
        const float turn = even(dice), shift = even(dice);
        float up = 0;
        size_t part = 0;
        lands = back = 0;
        for (int i = 0; i < count; ++i) {
            // Strong parts send more rays.
            const float want = (i + .5f) / count * all;
            while (part + 1 < parts.size() && up + bright(parts[part].light) < want) up += bright(parts[part++].light);
            const auto& p = parts[part];
            // Points of a sunflower are even on a disk, and so on a sphere.
            const float u = std::fmod((i * 7 % count + .5f) / count + shift / count, 1.f), v = std::fmod(.61803399f * i + turn, 1.f);
            const Vec d = sample(p, u, v);
            Vec from = p.at;
            if (p.soft) {
                const float a = 2 * pi * even(dice), r = p.radius * std::sqrt(even(dice));
                const Vec x = unit(std::abs(p.aim[0]) < .9f ? cross(p.aim, {1, 0, 0}) : cross(p.aim, {0, 1, 0})), y = cross(p.aim, x);
                from = along(along(from, x, r * std::cos(a)), y, r * std::sin(a));
            }
            const Hit h = cast(from, d);
            ++out.casts;
            if (!h.any) continue;
            lands += 1.f / count, back += bright(h.back) / count;
            Lamp soft{};
            soft.at = along(h.at, h.up, .3f);
            // A ray stands for a cone of its part of all directions.
            soft.radius = std::max(.3f, h.far * std::sqrt(2.f / (count * std::max(.3f, p.soft ? 2.f : p.focus > 0 ? p.focus : 1.f))));
            const float scale = bright(p.light) > 0 ? all / (count * bright(p.light)) : 0;
            for (int k = 0; k < 3; ++k) soft.light[k] = p.light[k] * scale * h.back[k];
            soft.focus = 1, soft.peak = softPeak, soft.aim = h.up, soft.soft = 1;
            if (bright(soft.light) > 0) hits.push_back(soft);
        }
        if (lands > 0) back /= lands;
        // Near ones melt together until few enough are left.
        std::vector<Lamp> few;
        const std::function<void(Lamp*, Lamp*, int)> melt = [&](Lamp* a, Lamp* b, int left) {
            if (a == b) return;
            if (left <= 1 || b - a == 1) {
                Lamp one = b - a == 1 ? *a : merged(a, b);
                if (b - a > 1) one.radius = std::max(one.radius, .7f * one.reach);
                one.reach = 0;
                few.push_back(one);
                return;
            }
            halve(a, b);
            auto* half = a + (b - a) / 2;
            melt(a, half, left / 2), melt(half, b, left - left / 2);
        };
        melt(hits.data(), hits.data() + hits.size(), pieces);
        return few;
    };

    std::vector<Lamp> first;
    for (const auto& l : lamps) {
        float lands, back;
        const int pieces = std::clamp(int(rays * bright(l.light) / std::max(1e-20f, most) + .5f), 1, rays);
        auto lit = land({l}, rays, pieces, lands, back);
        if (l.focus > 0) { // what a beam spills to all sides
            Lamp all = l;
            all.focus = 0;
            for (auto& p : lit)
                for (auto& c : p.light) c *= .98f;
            for (auto& c : all.light) c *= .02f;
            for (auto& s : land({all}, rays, std::max(1, pieces / 2), lands, back)) lit.push_back(s);
        }
        for (auto& s : lit) s.own = l.own * 0x9e3779b9u + uint32_t(first.size()), first.push_back(s);
    }
    if (first.empty()) return out;
    out.deepest = 1;
    // From here on they go on in groups.
    std::vector<std::pair<size_t, size_t>> groups{{0, first.size()}};
    while (int(groups.size()) < mostGroups / 4) {
        size_t widest = groups.size();
        float best = 0;
        for (size_t i = 0; i < groups.size(); ++i) {
            const auto [a, b] = groups[i];
            if (b - a < 2) continue;
            float light = 0;
            for (size_t k = a; k < b; ++k) light += bright(first[k].light);
            if (light > best) best = light, widest = i;
        }
        if (widest == groups.size()) break;
        const auto [a, b] = groups[widest];
        halve(first.data() + a, first.data() + b);
        const size_t half = a + (b - a) / 2;
        groups[widest] = {a, half}, groups.push_back({half, b});
    }
    for (const auto& [a, b] : groups) put({first.begin() + long(a), first.begin() + long(b)}, 1);

    // The light that a place has: from the lamps, and from soft sources so far.
    std::vector<Lamp> known(lamps);
    const auto reaches = [&](const Vec& p) {
        float sum = dark;
        for (const auto* list : {&known, &out.soft})
            for (const auto& l : *list) {
                const Vec d = along(l.at, p, -1);
                const float far2 = std::max(dot(d, d), l.radius * l.radius);
                sum += bright(l.light) * beamShare(l, unit({-d[0], -d[1], -d[2]})) / far2;
            }
        return sum;
    };
    if (known.size() > 256) { // enough to compare with
        std::nth_element(known.begin(), known.begin() + 256, known.end(), [](const auto& a, const auto& b) { return bright(a.light) > bright(b.light); });
        known.resize(256);
    }
    int done = 0;
    while (!waiting.empty()) {
        Source s = waiting.top();
        waiting.pop();
        float lands = 0, back = 0;
        auto next = done < mostGroups ? land(s.parts, 2 * rays, 4, lands, back) : land(s.parts, 4, 1, lands, back);
        ++done;
        bool matters = false;
        for (const auto& n : next) {
            // What arrives there, against what is there.
            const float area = pi * n.radius * n.radius, comes = 4 * pi * bright(n.light) / std::max(1e-6f, back) / area;
            matters |= comes > eye * reaches(n.at);
        }
        if (!matters || done >= mostGroups) {
            const float rest = 1 / (1 - std::min(.95f, lands * back));
            for (auto& p : s.parts)
                for (auto& c : p.light) c *= rest;
            next.clear();
        }
        for (auto& p : s.parts) p.next = uint32_t(s.depth), out.soft.push_back(p);
        if (next.empty()) continue;
        for (auto& n : next) n.own = uint32_t(out.soft.size() * 16 + (&n - next.data())) * 0x9e3779b9u + 7;
        out.deepest = std::max(out.deepest, s.depth + 1);
        put(std::move(next), s.depth + 1);
    }
    return out;
}
} // namespace lamp_tree
