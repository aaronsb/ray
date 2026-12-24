#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

// Decides from the counts of earlier frames whether splats are drawn in batches
// with marks between them, and where the batches are cut. All counts are
// shaded fragments, in layers over the picture.
//
// Marks cost about as much as a dozen shaded layers. What they would save can
// not be told from a frame with marks: the pixels that close are those with the
// most layers. So the other way is drawn now and then, and the two are compared.
// Marks can only save layers that show in the picture of a single draw. Where
// few of them do, as in a forest that traced trees hide, there is no need to look.
struct SplatBatches {
    static constexpr size_t most = 16;
    static constexpr double worth = 25, notWorth = 12;     // layers saved to begin and to go on, a band so that it does not swing
    static constexpr double mayPay = 35;                   // layers that show, before it is worth a look: those saved, and those that close a pixel
    static constexpr uint32_t lookOff = 60, lookOn = 240; // frames between two looks at the other way

    bool on = false;
    // Shares of the sorted list, near ones first. Batch k goes from cuts[k] to cuts[k + 1].
    std::array<double, most + 1> cuts{};
    double plain = -1, marked = -1; // the latest count of each way, below 0 if there is none
    double shown = -1;              // and how many of the plain ones were not discarded
    uint32_t since = lookOff;       // look at once

    SplatBatches() {
        for (size_t k = 0; k <= most; ++k) cuts[k] = double(k) / most;
    }
    // How to draw the next frame.
    bool next() {
        if (++since < (on ? lookOn : lookOff) || (!on && shown < mayPay)) return on;
        since = 0;
        return !on;
    }
    // The counts of a frame drawn in one go.
    void drawn(double layers, double notDiscarded) { plain = layers, shown = notDiscarded, choose(); }
    // The counts of a frame with marks, and the cuts it was drawn with.
    void drawn(const std::array<double, most>& layers, const std::array<double, most + 1>& with) {
        marked = 0;
        for (double l : layers) marked += l;
        choose();
        if (marked <= 0) return;
        // Each batch should shade as much as the others. By area alone all of them
        // would crowd where the most is shaded, and the rest of the list would be
        // one batch that begins before anything is closed. So half of it goes by
        // number, and no batch holds more than an eighth of either.
        const auto share = [&](size_t k) { return .5 * layers[k] / marked + .5 * (with[k + 1] - with[k]); };
        std::array<double, most + 1> next = with;
        double before = 0;
        size_t k = 0;
        for (size_t j = 1; j < most; ++j) {
            const double wanted = double(j) / most;
            while (k + 1 < most && before + share(k) < wanted) before += share(k++);
            const double into = share(k) > 0 ? std::clamp((wanted - before) / share(k), 0., 1.) : 1;
            next[j] = with[k] + into * (with[k + 1] - with[k]);
        }
        // The way there is taken by half, since the marks move with the cuts.
        for (size_t j = 1; j < most; ++j) cuts[j] = std::max(cuts[j - 1], .5 * (cuts[j] + next[j]));
    }

private:
    void choose() {
        if (plain < 0 || marked < 0) return;
        const double saved = plain - marked;
        if (on ? saved < notWorth : saved > worth) on = !on, since = 0;
    }
};
