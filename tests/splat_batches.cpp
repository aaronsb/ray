// When splats are drawn in batches, and where these are cut.
#include "../src/apps/ray/splat_batches.h"

#include <cmath>
#include <cstdio>

namespace {
// A view with this many layers at each place of the sorted list, of which all
// but a share are hidden once a pixel closes. Marks see what earlier batches drew.
struct View {
    double nearLayers, nearShare; // that many of the layers lie in the first share of the list
    double layers;
    double closes; // pixels close after this many layers, and 0 never
    double shown = layers; // those that are not discarded
    double at(double share) const {
        const double rest = std::max(0., share - nearShare) / (1 - nearShare);
        return nearLayers * std::min(1., share / nearShare) + (layers - nearLayers) * rest;
    }
    std::array<double, SplatBatches::most> batches(const std::array<double, SplatBatches::most + 1>& cuts) const {
        std::array<double, SplatBatches::most> out{};
        for (size_t k = 0; k < out.size(); ++k) out[k] = closes && at(cuts[k]) >= closes ? 0 : at(cuts[k + 1]) - at(cuts[k]);
        return out;
    }
};
double sum(const std::array<double, SplatBatches::most>& a) {
    double all = 0;
    for (double x : a) all += x;
    return all;
}
int run(SplatBatches& b, const View& v, int frames, int* changes = nullptr) {
    int marked = 0;
    for (int f = 0; f < frames; ++f) {
        const bool was = b.on, with = b.next();
        if (with) b.drawn(v.batches(b.cuts), b.cuts), ++marked;
        else b.drawn(v.layers, v.shown);
        if (changes) *changes += was != b.on;
    }
    return marked;
}
} // namespace

int main() {
    int bad = 0;
    const auto check = [&](bool ok, const char* what, double found) {
        if (!ok) printf("wrong: %s, %.3f\n", what, found), ++bad;
    };
    {
        // Measured: a forest shades 220 layers, of which traced trees leave 25, and
        // the view from orbit 20 and 10. From near to far a forest would come out
        // worse (tests/blend_order.cpp), so not even a single frame may go that way.
        for (const View v : {View{20, .1, 220, 0, 25}, View{5, .5, 20, 0, 10}}) {
            SplatBatches b;
            const int marked = run(b, v, 5000);
            check(!b.on && !marked, "a forest is never drawn in batches", marked);
        }
    }
    {
        SplatBatches b; // much shows and little closes
        const int marked = run(b, {20, .1, 220, 0}, 600);
        check(!b.on, "a view that never closes is drawn in one go", b.marked);
        check(marked <= 11, "and marks are only tried now and then", marked);
    }
    {
        SplatBatches b; // as in the storm: most layers lie in an eighth of the list
        const View storm{140, .125, 254, 30};
        const double even = sum(storm.batches(b.cuts));
        int changes = 0;
        run(b, storm, 600, &changes);
        const auto now = storm.batches(b.cuts);
        check(b.on && changes == 1, "a view that closes gets marks, and keeps them", changes);
        check(sum(now) < .75 * even, "cuts by area shade less than cuts by number", sum(now) / even);
        for (size_t k = 0; k < b.most; ++k) check(b.cuts[k] <= b.cuts[k + 1], "cuts stay in order", double(k));
        for (size_t k = 0; k < b.most; ++k) check(b.cuts[k + 1] - b.cuts[k] < .13, "no batch takes most of the list", b.cuts[k + 1] - b.cuts[k]);
        check(b.cuts[0] == 0 && b.cuts[b.most] == 1, "and they hold the whole list", b.cuts[b.most]);
        // The camera turns away.
        run(b, {10, .5, 20, 0}, 600);
        check(!b.on, "marks end when they no longer pay", b.marked);
    }
    {
        SplatBatches b; // savings between the two limits
        int changes = 0;
        for (int f = 0; f < 2000; ++f) b.next() ? b.drawn({100}, b.cuts) : b.drawn(100 + 12.5 + 6 * (1 + std::sin(f * .37)), 100), changes += b.on;
        check(!changes, "it does not begin within the band", changes);
        b.drawn(200, 100), b.drawn({100}, b.cuts);
        check(b.on, "it begins above", b.plain - b.marked);
        for (int f = 0; f < 2000; ++f) b.next() ? b.drawn({100}, b.cuts) : b.drawn(100 + 12.5 + 6 * (1 + std::sin(f * .37)), 100), check(b.on, "it does not end within the band", f);
    }
    {
        SplatBatches b; // nothing in view
        b.drawn({}, b.cuts), b.drawn(0, 0);
        check(!b.on && std::isfinite(b.cuts[8]) && b.cuts[8] == .5, "an empty view changes nothing", b.cuts[8]);
    }
    return bad != 0;
}
