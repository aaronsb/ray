#pragma once
#include "splat_levels.h"
#include <cstddef>
#include <cstring>

// The Gaussians of tiles lie in pages of one size, so any free page serves any
// tile. The processor works out where each run of them goes, and the shaders
// read plain addresses. The layout is by Omar.

// Where the records of one tile go in its pages. The Gaussians below a coarser
// one are up to 64 neighbors, and such a run never crosses the end of a page.
struct PageLayout {
    static constexpr uint32_t size = 256;
    struct Run { uint32_t first, count, slot; }; // records that follow each other, and the place of the first one
    std::vector<Run> runs;                       // by their first record, none across the end of a page
    uint32_t pages = 0;

    PageLayout() = default;
    explicit PageLayout(const SplatLevels& s) {
        std::vector<uint32_t> filled;
        const auto put = [&](uint32_t first, uint32_t count, size_t page) {
            if (page == filled.size()) filled.push_back(0);
            const uint32_t slot = uint32_t(page) * size + filled[page];
            filled[page] += count;
            if (!runs.empty() && runs.back().first + runs.back().count == first && runs.back().slot + runs.back().count == slot && slot % size) runs.back().count += count;
            else runs.push_back({first, count, slot});
        };
        const auto next = [&](uint32_t first, uint32_t count) { put(first, count, !filled.empty() && filled.back() + count <= size ? filled.size() - 1 : filled.size()); };
        // Lists of what is in view name whole levels. Those that never stand in
        // such a list can fill the ends of pages with their short runs.
        std::vector<std::pair<uint32_t, uint32_t>> brief;
        const size_t levels = s.levels.size();
        for (size_t k = 0; k < levels; ++k) {
            const auto& l = s.levels[k];
            if (k + 3 >= levels) {
                for (uint32_t i = 0; i < l.count; ++i) next(l.first + i, 1);
                continue;
            }
            const auto& above = s.levels[k + 3];
            for (uint32_t i = 0; i < above.count; ++i) {
                const uint32_t below = s.splats[above.first + i].below, count = below & 127;
                if (k < 3 && count < 64) brief.push_back({count, below >> 7});
                else next(below >> 7, count);
            }
        }
        std::sort(brief.rbegin(), brief.rend());
        std::vector<std::vector<size_t>> with(size + 1); // pages by the room at their end
        for (size_t p = 0; p < filled.size(); ++p) with[size - filled[p]].push_back(p);
        for (const auto& [count, first] : brief) {
            uint32_t room = count;
            while (room < size && with[room].empty()) ++room;
            size_t page = filled.size();
            if (!with[room].empty()) page = with[room].back(), with[room].pop_back();
            put(first, count, page);
            with[size - filled[page]].push_back(page);
        }
        std::sort(runs.begin(), runs.end(), [](auto& a, auto& b) { return a.first < b.first; });
        pages = uint32_t(filled.size());
    }
    uint32_t slotOf(uint32_t record) const {
        const auto& r = *std::prev(std::upper_bound(runs.begin(), runs.end(), record, [](uint32_t at, auto& r) { return at < r.first; }));
        return r.slot + record - r.first;
    }
    // Writes the tile into its pages, which begin at the places `at`, and says where
    // the pieces of each level lie, in their order and joined where pages are
    // neighbors.
    std::vector<std::vector<LevelAsset::Part>> place(const SplatLevels& s, const std::vector<uint32_t>& at, SplatLevels::Splat* to) const {
        const auto placed = [&](uint32_t slot) { return at[slot / size] + slot % size; };
        std::vector<std::vector<LevelAsset::Part>> parts(s.levels.size());
        std::array<SplatLevels::Splat, size> copy;
        size_t k = 0;
        for (const auto& r : runs) {
            for (uint32_t i = 0; i < r.count; ++i) {
                copy[i] = s.splats[r.first + i];
                if (const uint32_t below = copy[i].below; below & 127) copy[i].below = placed(slotOf(below >> 7)) << 7 | (below & 127);
            }
            memcpy(to + placed(r.slot), copy.data(), r.count * sizeof(copy[0]));
            for (uint32_t i = r.first; i < r.first + r.count;) {
                while (i >= s.levels[k].first + s.levels[k].count) ++k;
                const uint32_t end = std::min(r.first + r.count, s.levels[k].first + s.levels[k].count), first = placed(r.slot + i - r.first);
                auto& own = parts[k];
                if (!own.empty() && own.back().first + own.back().count == first) own.back().count += end - i;
                else own.push_back({first, end - i});
                i = end;
            }
        }
        return parts;
    }
};
