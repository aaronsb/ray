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
    // Writes the tile into its pages and says where the pieces of each level lie,
    // in their order and joined where pages are neighbors.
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

// Which pages are free, and which tiles have to go when more are wanted.
class TilePages {
  public:
    // A tile that no frame has asked for in this many is out of use, and its
    // pages are free at once. The GPU reads them only through the list of what is
    // in view, which each frame writes anew, and a tile in that list was asked
    // for in that frame. Before a frame is recorded, Qt waits for the one that
    // had its place, at most 3 before it. So the last one that can still read is
    // 2 back, however slow the GPU is, and 3 frames are to spare.
    static constexpr uint64_t flight = 5;
    static constexpr size_t enough = 1500000 / PageLayout::size; // kept free ahead of time
    using Pages = std::vector<uint32_t>;                         // where each page begins in the buffer
    struct Guest { // a tile, as far as its pages go
        Pages pages;        // that it has
        size_t needs = 0;   // that it takes
        bool ready = false; // to be drawn
        uint64_t used = 0;  // the last frame that asked for it
        uint64_t lacks = 0; // since when it has found no room
        bool refused = false;
        bool top = false;   // it has no coarser one that could stand in for it
    };

    void reset(uint32_t first, uint32_t count) {
        free.clear();
        for (uint32_t k = count / PageLayout::size; k--;) free.push_back(first + k * PageLayout::size);
    }
    // Gives a tile its pages, all or none.
    bool take(Guest& t, uint64_t now) {
        if (free.size() < t.needs) return t.lacks = t.lacks ? t.lacks : now, false;
        t.pages.assign(free.rbegin(), free.rbegin() + std::ptrdiff_t(t.needs));
        free.resize(free.size() - t.needs);
        t.lacks = 0, t.refused = false;
        return true;
    }
    // Takes them back from one that is out of use.
    void give(Guest& t) {
        if (t.pages.empty()) return;
        free.insert(free.end(), t.pages.rbegin(), t.pages.rend());
        t.pages.clear();
        t.ready = false;
    }
    size_t room() const { return free.size(); }
    // One that found no room is not asked for again before there is plenty, or
    // it would come and go. None is kept out while detail has more to give.
    bool barred(const Guest& t) const { return t.refused && least && room() < enough / 2; }

    // Once a frame: drops tiles so that those in `wanted` find room and some
    // stays free. The ones out of use for longest go first, and none in use. If
    // that is not enough, detail has to fall. Once it has nothing to give, the
    // largest of `wanted` are refused, so that the fewest are. Says whether
    // detail should fall (-1), stay (0) or may rise (1). Between the first and
    // the last lies more than one step, so that it comes to rest.
    int clear(const std::vector<Guest*>& tiles, std::vector<Guest*> wanted, uint64_t now, bool nothingToGive) {
        least = nothingToGive;
        size_t need = 0;
        for (const auto* t : wanted) need += t->needs;
        if (room() < need + enough) {
            std::vector<Guest*> idle;
            for (auto* t : tiles)
                if (!t->pages.empty() && t->used + flight < now) idle.push_back(t);
            std::sort(idle.begin(), idle.end(), [](auto* a, auto* b) { return a->used < b->used; });
            for (auto* t : idle) {
                if (room() >= need + enough) break;
                give(*t);
            }
        }
        std::sort(wanted.begin(), wanted.end(), [](auto* a, auto* b) { return a->needs > b->needs; });
        const int way = room() < need + enough / 4 ? -1 : room() < need + enough ? 0 : 1;
        for (auto* t : wanted) {
            if (!least || room() >= need) break;
            if (!t->top) t->refused = true, need -= t->needs;
        }
        return way;
    }

  private:
    Pages free;
    bool least = false; // detail had nothing to give in the last frame
};
