// Light must neither appear nor get lost on its way over surfaces and through
// the tree of lamps, and lamps keep their numbers while others change.
#include "../src/apps/ray/lamp_tree.h"
#include "../src/parametric/scene/scene_loader.h"
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
using namespace lamp_tree;

#define CHECK(expr)                                                              \
    do {                                                                         \
        if (!(expr)) return fprintf(stderr, "Failed at line %d: %s\n", __LINE__, #expr), 1; \
    } while (0)

namespace {
size_t lamps = 0;
float all(const std::vector<Lamp>& list) {
    float sum = 0;
    for (const auto& l : list) sum += bright(l.light);
    return sum;
}
Lamp lamp(Vec at, float light, float half = 0, Vec aim = {0, -1, 0}) {
    Lamp l{};
    l.at = at, l.radius = .1f, l.light = {light, light, light}, l.focus = focusOf(half), l.aim = aim, l.own = ownOf(Kind::Lamp, lamps++), l.peak = peakOf(l.focus);
    return l;
}
// The inside of a white ball, where all light lands again.
Cast ball(float back) {
    return [back](const Vec& from, const Vec& d) {
        const float b = dot(from, d), t = -b + std::sqrt(std::max(0.f, b * b - dot(from, from) + 1e4f));
        const Vec at = along(from, d, t);
        return Hit{true, at, unit({-at[0], -at[1], -at[2]}), {back, back, back}, t};
    };
}
// On a flat field nothing meets the ground again.
Hit flat(const Vec& from, const Vec& d) {
    if (d[1] > -1e-4f || from[1] < 0) return Hit{};
    const float t = -from[1] / d[1];
    return Hit{true, along(from, d, t), {0, 1, 0}, {.85f, .85f, .85f}, t};
}
std::map<uint32_t, Lamp> byNumber(const std::vector<Lamp>& list) {
    std::map<uint32_t, Lamp> out;
    for (const auto& l : list) out[l.own] = l;
    return out;
}
std::set<uint32_t> numbers(const std::vector<Lamp>& list) {
    std::set<uint32_t> out;
    for (const auto& l : list) out.insert(l.own);
    return out;
}

int kinds() {
    // One group never holds lamps of two kinds, nor one that moved beside one
    // that stood still.
    std::vector<Lamp> mixed;
    for (int i = 0; i < 300; ++i) {
        auto l = lamp({float(i * 37 % 300), float(i % 7), float(i * 91 % 300)}, 1, i % 3 ? 0 : .3f);
        l.soft = i % 3 == 1, l.moved = i % 5 ? 0 : 9;
        if (l.soft) l.focus = 1;
        mixed.push_back(l);
    }
    const auto tree = trees(mixed);
    const auto alike = [](const Lamp& a, const Lamp& b) { return a.soft == b.soft && !a.moved == !b.moved && (a.soft || (a.focus > 1) == (b.focus > 1)); };
    size_t leaves = 0, most = 0;
    for (size_t i = 0; i < tree.size(); ++i) {
        const Lamp* first = nullptr;
        for (size_t k = i; k < tree[i].next; ++k) {
            if (tree[k].next != k + 1) continue;
            if (!first) first = &tree[k];
            CHECK(alike(tree[k], *first));
        }
        leaves += tree[i].next == i + 1, most = std::max(most, tree[i].next - i);
    }
    CHECK(leaves == mixed.size() && most > 100);
    return 0;
}

int groups() {
    // A group has a number of its own, the same for the same lamps in any order
    // and at any place, and another one for other lamps.
    std::vector<Lamp> town;
    for (int i = 0; i < 200; ++i) town.push_back(lamp({float(i * 37 % 200), 0, float(i / 20)}, 1));
    auto a = town, b = town;
    std::reverse(b.begin(), b.end());
    const auto before = trees(a), after = trees(b);
    CHECK(numbers(before).size() == before.size() && !numbers(before).count(0));
    CHECK(numbers(before) == numbers(after));
    auto moved = town;
    for (auto& l : moved) l.at[1] += 3;
    CHECK(numbers(trees(moved)) == numbers(before));
    CHECK(merged(&town[0], &town[0] + 9).own != merged(&town[1], &town[1] + 9).own);
    CHECK(merged(&town[0], &town[0] + 9).own != merged(&town[0], &town[0] + 10).own);
    return 0;
}

int changes() {
    // When one lamp moves, the light of the others stays where it is and keeps
    // its numbers. A lamp that goes dark changes no numbers either.
    std::vector<Lamp> town;
    for (int i = 0; i < 40; ++i) town.push_back(lamp({float(60 * (i % 8)), 6, float(60 * (i / 8))}, 1, i % 2 ? .5f : 0));
    const auto before = follow(town, flat, 1e-9f).soft;
    auto moved = town;
    moved[7].at[0] += 5;
    noteMoves(moved, town, 50);
    for (size_t i = 0; i < town.size(); ++i) CHECK(moved[i].own == town[i].own && moved[i].moved == (i == 7 ? 50 : 0));
    auto after = follow(moved, flat, 1e-9f).soft;
    noteMoves(after, before, 60);
    CHECK(numbers(after) == numbers(before));
    const auto was = byNumber(before);
    size_t still = 0;
    for (const auto& l : after) {
        still += !l.moved;
        CHECK(l.moved == (l.at == was.at(l.own).at ? 0 : 60));
    }
    CHECK(still < after.size() && still > after.size() * 9 / 10);
    // Standing still again, it remembers when it moved.
    auto rests = moved;
    noteMoves(rests, moved, 70);
    CHECK(rests[7].moved == 50);
    auto dark = town;
    dark[3].light = {};
    const auto less = follow(dark, flat, 1e-9f).soft;
    CHECK(less.size() < before.size());
    for (const auto& l : less) CHECK(was.count(l.own) && was.at(l.own).at == l.at);
    auto a = town, b = dark;
    CHECK(numbers(trees(a)) == numbers(trees(b)));
    return 0;
}

int places() {
    // Light after several bounces has the number of its place.
    const auto a = lamp({}, 100);
    auto b = a;
    b.at = {60, 0, 0};
    const auto near = follow({a}, ball(.85f), 1e-9f).soft, far = follow({b}, ball(.85f), 1e-9f).soft;
    CHECK(numbers(near).size() == near.size());
    int deep = 0;
    for (const auto& x : near)
        for (const auto& y : far) {
            if (x.next < 2 || y.next < 2) continue; // the first bounce belongs to the lamp
            ++deep;
            const Vec d = along(x.at, y.at, -1);
            if (x.own == y.own) CHECK(std::sqrt(dot(d, d)) < 2 * std::max(1.f, x.radius));
        }
    CHECK(deep > 100);
    return 0;
}

int room() {
    // With too many lamps for the list, each lights fewer places with the same light.
    // All around, beams down, and beams into the sky, of which only the spill lands.
    for (const auto& [half, up, lands] : {std::tuple{0.f, -1.f, .5f}, {.5f, -1.f, .99f}, {.2f, 1.f, .01f}}) {
        std::vector<Lamp> town;
        for (int i = 0; i < mostLamps; ++i) town.push_back(lamp({float(30 * (i % 64)), 6, float(30 * (i / 64))}, 1, half, {0, up, 0}));
        const auto fits = follow(town, flat, 1e-9f).soft, wide = follow(town, flat, 1e-9f, 1 << 20).soft;
        printf("%d lamps: %zu sources with %.2f%% of the light that %zu have\n", mostLamps, fits.size(), 100 * all(fits) / all(wide), wide.size());
        CHECK(fits.size() <= size_t(mostSoft) && wide.size() >= size_t(mostSoft));
        CHECK(std::abs(all(fits) / all(wide) - 1) < .005f);
        CHECK(std::abs(all(fits) / (.85f * mostLamps * lands) - 1) < .02f);
        CHECK(numbers(fits).size() == fits.size());
    }
    return 0;
}

int parser() {
    using namespace parametric;
    // What the loader makes of a form, and what it says.
    const auto read = [](const std::string& text, SceneData& data) {
        std::string why;
        data.land = 1;
        SExpParser p(text);
        try { SceneLoader::verify(p.parseAll(), data, "", &why); } catch (const std::exception& e) { why = e.what(); }
        return why;
    };
    const std::string sun = "(render (caustics off)) (sun (haze 0.000025)) ";
    {
        SceneData data;
        const auto why = read(sun + "(lamp (at 1 2 3) (lumens 4500) (rgb 1 0.5 0) (r 0.2) (beam 60) (aim 1 2 8))", data);
        CHECK(why.find("lamp") == std::string::npos && data.lights.lamps.size() == 1);
        const auto& l = data.lights.lamps[0];
        CHECK(l.at[0] == 1 && l.at[2] == 3 && l.lumens == 4500 && l.rgb[1] == .5f && l.radius == .2f && l.beam == 60 && l.aim[1] == 0 && l.aim[2] == 1);
    }
    for (const char* text : {"(lamp)", "(lamp (lumens 0))", "(lamp (lumens 1000000))", "(lamp (beam 0))", "(lamp (beam 1))", "(lamp (beam 180))"}) {
        SceneData data;
        read(sun + text, data);
        CHECK(data.lights.lamps.size() == 1);
    }
    for (const char* text : {"(lamp (lumens 1e6))", "(lamp (lumens 4500 2))", "(lamp (lumens))", "(lamp (lumens -1))", "(lamp (lumens many))", "(lamp (at 1 2))", "(lamp (at 1 2 3 4))",
                             "(lamp (aim 1 2))", "(lamp (rgb 1 1))", "(lamp (rgb 1 1 1 1))", "(lamp (rgb -1 0.5 0))", "(lamp (r 0))", "(lamp (r -1))", "(lamp (r 0.1) (r))",
                             "(lamp (beam 0.02))", "(lamp (beam -5))", "(lamp (beam 181))", "(lamp (beam 30 2))", "(lamp lumens)", "(lamp (glow 1))", "(lamp (at 0 5 0) (aim 0 5 0))"}) {
        SceneData data;
        const auto why = read(sun + text, data);
        if (!data.lights.lamps.empty() || why.empty()) return fprintf(stderr, "Not refused: %s\n", text), 1;
    }
    // Without haze a lamp would not shine, so the loader says what to add.
    SceneData data;
    CHECK(read("(render (caustics off)) (lamp)", data).find("(sun (haze 0.000025))") != std::string::npos);
    return 0;
}
} // namespace

int main() {
    if (kinds() || groups() || changes() || places() || room() || parser()) return 1;
    // The narrowest beams stay finite, and wide enough for the digits of a float.
    CHECK(focusOf(1e-7f) < 20000);
    for (float half : {1e-7f, 1e-4f, narrowest, .02f}) {
        const auto l = lamp({}, 1, half);
        CHECK(std::isfinite(l.focus) && std::isfinite(l.peak) && std::abs(beamShare(l, l.aim) / l.peak - 1) < .01f);
    }
    // A beam moves light and makes none.
    for (float half : {0.f, .1f, .35f, 1.f}) {
        const auto l = lamp({}, 1, half);
        double sum = 0;
        const int n = 200000;
        for (int i = 0; i < n; ++i) {
            const float y = 1 - 2 * (i + .5f) / n, r = std::sqrt(1 - y * y), a = 2.3999632f * float(i % 100000);
            sum += beamShare(l, {r * std::cos(a), y, r * std::sin(a)});
        }
        CHECK(std::abs(sum / n - 1) < .005);
        if (half > 0) CHECK(std::abs(beamShare(l, {std::sin(half), -std::cos(half), 0}) / beamShare(l, {0, -1, 0}) - .5f) < .02f);
    }
    // A lit surface gives off what it gets, all of it to its own side.
    {
        Lamp l{};
        l.light = {1, 1, 1}, l.aim = {0, 1, 0}, l.soft = 1, l.focus = 1;
        double sum = 0, below = 0;
        for (int i = 0; i < 100000; ++i) {
            const float y = 1 - 2 * (i + .5f) / 100000;
            (y > 0 ? sum : below) += beamShare(l, {std::sqrt(1 - y * y), y, 0});
        }
        CHECK(std::abs(sum / 100000 - 1) < .001 && below == 0);
        Lamp two[2] = {l, l};
        two[1].aim = {0, -1, 0}, two[1].at = {0, -1, 0};
        CHECK(merged(two, two + 2).focus < .01f); // both sides of a sheet shine all around
    }
    // A closed space ends at 1 / (1 - back), of which the first part is not a
    // bounce, however the light is split up.
    for (float back : {.2f, .5f, .85f}) {
        const auto b = follow({lamp({}, 100), lamp({20, 0, 10}, 30, .4f)}, ball(back), 1e-9f);
        const float want = 130 * back / (1 - back);
        printf("back %.2f: %.1f, exact %.1f, %d bounces followed, %d rays, %zu sources\n", back, all(b.soft), want, b.deepest, b.casts, b.soft.size());
        CHECK(std::abs(all(b.soft) / want - 1) < .03f);
    }
    // Brighter ground is worth more bounces.
    CHECK(follow({lamp({}, 100)}, ball(.85f), 1e-9f).deepest > follow({lamp({}, 100)}, ball(.2f), 1e-9f).deepest);
    const auto open = follow({lamp({0, 30, 0}, 50, .35f)}, flat, 1e-9f);
    printf("flat: %.2f of 42.5, %d bounce\n", all(open.soft), open.deepest);
    CHECK(open.deepest == 1 && std::abs(all(open.soft) / 42.5f - 1) < .02f);
    // Of a beam into the sky, only what it spills comes back, half of 2 %.
    const auto sky = follow({lamp({0, 30, 0}, 50, .2f, {0, 1, 0})}, flat, 1e-9f);
    printf("sky: %.3f of 0.425\n", all(sky.soft));
    CHECK(std::abs(all(sky.soft) / .425f - 1) < .05f);
    // Nothing to land on, nothing comes back.
    CHECK(follow({lamp({}, 1)}, [](const Vec&, const Vec&) { return Hit{}; }, 1e-9f).soft.empty());

    // The tree: every group has the light of its parts and holds them all, and
    // the way through it visits each lamp once.
    std::vector<Lamp> town;
    std::mt19937 dice(3);
    std::uniform_real_distribution<float> even(0, 1);
    for (int i = 0; i < 777; ++i) town.push_back(lamp({800 * even(dice), 20 * even(dice), 600 * even(dice)}, .1f + even(dice), i % 3 ? 0 : .5f));
    const float light = all(town);
    std::vector<Lamp> tree;
    grow(town.data(), town.data() + town.size(), tree);
    CHECK(tree.size() == 2 * town.size() - 1 && tree[0].next == tree.size());
    size_t single = 0;
    for (size_t i = 0; i < tree.size(); ++i) {
        const auto& g = tree[i];
        CHECK(g.next > i && g.next <= tree.size());
        if (g.next == i + 1) { ++single; continue; }
        float parts = 0;
        for (size_t k = i + 1; k < g.next; ++k)
            if (tree[k].next == k + 1) {
                const Vec d = along(tree[k].at, g.at, -1);
                CHECK(std::sqrt(dot(d, d)) <= g.reach * 1.001f);
                parts += bright(tree[k].light);
            }
        CHECK(std::abs(parts / bright(g.light) - 1) < 1e-3f);
    }
    CHECK(single == town.size() && std::abs(bright(tree[0].light) / light - 1) < 1e-3f);
    // A town around a floodlit field: at any place the tree gives what all
    // lamps give, and it takes far fewer steps than there are lamps.
    std::vector<Lamp> place;
    for (int i = 0; i < 1800; ++i) place.push_back(lamp({900 * even(dice), 6, 900 * even(dice)}, 5 + 5 * even(dice), i % 2 ? 1.1f : 0));
    for (int i = 0; i < 16; ++i) place.push_back(lamp({(i & 1 ? 375.f : 525.f), 38, (i & 2 ? 400.f : 500.f)}, 50000, .35f, unit({i & 1 ? 1.f : -1.f, -.7f, i & 2 ? .6f : -.6f})));
    const auto lit = follow(place, flat, .1f);
    place.insert(place.end(), lit.soft.begin(), lit.soft.end());
    const auto each = place;
    const auto whole = trees(place);
    float worst = 0;
    int longest = 0;
    for (int i = 0; i < 400; ++i) {
        const Vec p = i < 40 ? Vec{430.f + i, .02f, 450} : Vec{1800 * even(dice) - 450, .02f, 1800 * even(dice) - 450};
        const Vec up{0, 1, 0};
        int steps = 0, ignored = 0;
        float exact = 0;
        for (const auto& l : each) exact += lightAt({[&] { auto one = l; one.next = 1; return one; }()}, p, up, 0, ignored);
        const float step = .02f * (.1f + roughAt(whole, p, steps)), found = lightAt(whole, p, up, step, steps);
        worst = std::max(worst, std::abs(found - exact) / std::max(exact, .1f));
        longest = std::max(longest, steps);
    }
    printf("town: %zu entries, off by %.0f%% at most, %d steps at most\n", whole.size(), 100 * worst, longest);
    CHECK(worst < .15f && longest < 1500);
    printf("Lamps: all checks passed\n");
    return 0;
}
