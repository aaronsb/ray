// Light must neither appear nor get lost on its way over surfaces and through
// the tree of lamps.
#include "../src/apps/ray/lamp_tree.h"
#include "../src/parametric/scene/scene_loader.h"
#include <cstdio>
using namespace lamp_tree;

#define CHECK(expr)                                                              \
    do {                                                                         \
        if (!(expr)) return fprintf(stderr, "Failed at line %d: %s\n", __LINE__, #expr), 1; \
    } while (0)

namespace {
float all(const std::vector<Lamp>& list) {
    float sum = 0;
    for (const auto& l : list) sum += bright(l.light);
    return sum;
}
Lamp lamp(Vec at, float light, float half = 0, Vec aim = {0, -1, 0}) {
    Lamp l{};
    l.at = at, l.radius = .1f, l.light = {light, light, light}, l.focus = focusOf(half), l.aim = aim, l.own = 1, l.peak = peakOf(l.focus);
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
    if (parser()) return 1;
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
    // On a flat field nothing meets the ground again.
    const Cast flat = [](const Vec& from, const Vec& d) {
        if (d[1] > -1e-4f || from[1] < 0) return Hit{};
        const float t = -from[1] / d[1];
        return Hit{true, along(from, d, t), {0, 1, 0}, {.85f, .85f, .85f}, t};
    };
    const auto open = follow({lamp({0, 30, 0}, 50, .35f)}, flat, 1e-9f);
    printf("flat: %.2f of 42.5, %d bounce\n", all(open.soft), open.deepest);
    CHECK(open.deepest == 1 && std::abs(all(open.soft) / 42.5f - 1) < .02f);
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
