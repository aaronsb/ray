#include "stats_plate.h"
#include "columns.h"
#include <cmath>

namespace stats {
using columns::fixed;

std::vector<Row> rows(const Figures& f, std::vector<std::string>& passes) {
    std::vector<Row> all;
    bool first = false;
    const auto group = [&] { first = !all.empty(); };
    const auto add = [&](const std::string& label, const std::string& value, bool warn = false) {
        all.push_back({label, value, warn, first});
        first = false;
    };
    const auto count = [&](const char* label, const std::optional<uint64_t>& v) { if (v) add(label, grouped(*v)); };
    const auto real = [&](const std::string& label, const std::optional<double>& v, int digits) { add(label, v ? fixed(*v, digits) : "-"); };

    add("fps", f.fps && *f.fps > 0 ? fixed(*f.fps, 1) : "at rest");
    real("longest ms", f.slowestMs, 1), real("GPU ms", f.gpuMs, 2);
    group();
    for (const auto& [name, ms] : f.passes)
        if (std::find(passes.begin(), passes.end(), name) == passes.end()) passes.push_back(name);
    for (const auto& name : passes) {
        const auto found = std::find_if(f.passes.begin(), f.passes.end(), [&](const auto& p) { return p.first == name; });
        real(name + " ms", found == f.passes.end() ? std::nullopt : std::optional(found->second), 2);
    }
    group();
    count("splats drawn", f.splats), count("splats placed", f.splatsPlaced), count("splats in file", f.splatsLoaded);
    count("tiles waiting", f.waiting);
    if (f.vram && f.vramBudget) add("VRAM GiB", gib(*f.vram) + " of " + gib(*f.vramBudget), *f.vram > *f.vramBudget / 10 * 9);
    if (f.ram) add("RAM GiB", gib(*f.ram));
    group();
    if (f.spot) {
        add("above ground", Spot::length(f.spot->above)), add("height", Spot::length(f.spot->height));
        add("speed", f.speed ? Spot::length(*f.speed) + "/s" : "-");
        add("latitude deg", fixed(f.spot->latitude, 5)), add("longitude deg", fixed(f.spot->longitude, 5));
    }
    return all;
}

Plate plate(std::vector<Row> rows, int windowWidth, int windowHeight, double ratio) {
    using namespace picture_text;
    const auto height = [](const std::vector<Row>& rows) {
        int h = 2 * Plate::border - 1; // the last row needs no space below
        for (const auto& r : rows) h += cellHeight + (r.first ? Plate::gap : 0);
        return h;
    };
    Plate out;
    const auto all = std::move(rows);
    // As large as the desktop draws its own letters, in whole steps, and larger
    // by one for each 2,000 lines. Smaller where no group would have room.
    for (out.scale = std::max({1, int(std::lround(ratio)), 1 + windowHeight / 2000}); out.scale; --out.scale) {
        rows = (Plate::width + 2 * Plate::margin) * out.scale > windowWidth ? std::vector<Row>() : all;
        const int most = std::min(Plate::highest, windowHeight / out.scale - 2 * Plate::margin);
        while (!rows.empty() && height(rows) > most) { // the last group goes
            while (!rows.empty() && !rows.back().first) rows.pop_back();
            if (!rows.empty()) rows.pop_back();
        }
        if (!rows.empty()) break;
    }
    if (rows.empty()) return {};
    out.page = Page(Plate::width, height(rows));
    int y = Plate::border;
    for (const auto& r : rows) {
        if (r.first) y += Plate::gap;
        const auto value = r.value.substr(0, Plate::columns);
        const auto label = r.label.substr(0, Plate::columns - std::min(size_t(Plate::columns), value.size() + 1));
        draw(out.page, Plate::border, y, label, Plate::Label);
        draw(out.page, Plate::width - Plate::border - size(value).first, y, value, r.warn ? Plate::Warning : Plate::Value);
        y += cellHeight;
    }
    return out;
}
} // namespace stats
