// The figures of --stats as text: they fit the terminal, a log keeps its keys,
// and a display that is drawn again covers the one before.
#include "../src/apps/ray/stats.h"
#include "../src/apps/ray/stats_plate.h"
#include "screen.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <sstream>
using namespace stats;

#define CHECK(expr)                                                              \
    do {                                                                         \
        if (!(expr)) return fprintf(stderr, "Failed at line %d: %s\n", __LINE__, #expr), 1; \
    } while (0)

namespace {
Figures landscape() {
    Figures f;
    f.seconds = 12.5, f.fps = 58.93, f.frameMs = 16.71, f.slowestMs = 24.14, f.gpuMs = 9.8;
    f.passes = {{"trees", .31}, {"field", 1.2}, {"air", .44}, {"camera", 3.05}, {"edges", .01}, {"sunrays", 1.12}, {"find", .52}, {"light", .9}, {"draw", 1.61}, {"resolve", .24}, {"smooth", .4}};
    f.splats = 1234567, f.splatPixels = .61, f.splatPlants = 8421, f.treePlants = 5120, f.treeMeshes = 5640;
    f.ground = 412, f.forest = 388, f.sky = 96, f.waiting = 12, f.busy = 3, f.workers = 24;
    f.lamps = 38, f.litGround = 1204, f.pixelRays = 212004, f.splatRays = 600120, f.rayBudget = 524288;
    f.spot = Spot{43.6907387, -10.0435876, 500.06, 336.21};
    f.vram = 3328599654, f.vramBudget = 16320875724, f.ram = 2576980377, f.tiles = 1181116006, f.tilesBudget = 8000000000, f.cpu = 214.6, f.threads = 61;
    return f;
}
// What a room without tiles and trees has.
Figures roomy() {
    Figures f;
    f.fps = 0., f.ram = 1 << 30, f.cpu = 1., f.threads = 20;
    return f;
}
} // namespace

int main() {
    RenderRate rate;
    for (int i = 0; i < 20; ++i) {
        rate.frame(5);
        rate.frame(20);
    }
    CHECK(rate.fps() == 80); // 40 intervals in half a second, not the mean of 200 and 50
    rate.frame(200);
    rate.frame(0);
    CHECK(rate.fps() == 0);
    for (int i = 0; i < 25; ++i) rate.frame(20);
    CHECK(rate.fps() == 50);

    const auto full = landscape(), small = roomy();
    for (int width = 1; width <= 200; ++width)
        for (const auto& f : {full, small}) {
            const auto bare = layout(f, width, false), colored = layout(f, width, true);
            CHECK(bare.size() == colored.size());
            for (size_t i = 0; i < bare.size(); ++i) {
                CHECK(bare[i].size() <= size_t(width));
                CHECK(bare[i].find('\x1b') == std::string::npos && plain(colored[i]) == bare[i]);
            }
        }
    // Nothing gets lost at common widths, and a wider terminal needs fewer lines.
    const auto narrow = layout(full, 80, false), broad = layout(full, 120, false);
    CHECK(broad.size() < narrow.size());
    for (const auto& lines : {narrow, broad}) {
        std::string all;
        for (const auto& l : lines) all += l + "\n";
        for (const char* part : {"58.9 fps", "median 16.7 ms", "slowest 24.1 ms", "9.80 ms", "smooth 0.40", "1,234,567 drawn", "0.61 px wide", "lat 43.69074", "lon -10.04359", "height 500.1 m", "336.2 m above ground", "5,120 plants", "412 ground",
                                 "12 waiting", "hold 1.1 of 7.5 GiB of RAM", "3 of 24 busy", "38 lamps", "1,204 pieces of lit ground", "212,004 for pixels", "524,288 fit in each", "VRAM 3.1 of 15.2 GiB", "RAM 2.4 GiB", "CPU 215 %", "61 threads"})
            CHECK(all.find(part) != std::string::npos);
    }
    // Where the camera is takes one line of a usual terminal, right below the frames.
    CHECK(narrow[1] == "place    lat 43.69074    lon -10.04359   height 500.1 m  336.2 m above ground");
    CHECK(Spot::length(-.01) == "0.0 m" && Spot::length(-20) == "-20.0 m" && Spot::length(8848.6) == "8849 m" && Spot::length(12345) == "12.3 km" && Spot::length(4e5) == "400 km");
    CHECK((Spot{0, 0, 0, -.3}.overGround() == "0.3 m below ground") && (Spot{0, 0, 0, -.01}.overGround() == "0.0 m above ground"));
    // A scene without something has no line for it.
    CHECK(layout(small, 80, false).size() == 3);
    CHECK(layout(small, 80, false)[0] == "frames   at rest");

    // Keys and values take turns, no key comes twice, and none has a unit or a comma.
    {
        const auto line = logLine(full);
        CHECK(line.rfind("stats time 12.5 fps 58.9 frame-ms 16.71 slowest-ms 24.14 gpu-ms 9.80 gpu-trees 0.31 ", 0) == 0);
        std::istringstream words(line.substr(6));
        std::map<std::string, std::string> found;
        for (std::string key, value; words >> key;) {
            CHECK(words >> value);
            CHECK(!isdigit(key[0]) && found.emplace(key, value).second);
            char* end = nullptr;
            std::strtod(value.c_str(), &end);
            CHECK(!*end);
        }
        CHECK(found["splats"] == "1234567" && found["ray-budget"] == "524288" && found["vram-mib"] == "3174" && found["tiles-mib"] == "1126" && found["tiles-budget-mib"] == "7629" && found["busy"] == "3");
        CHECK(found["latitude"] == "43.6907387" && found["longitude"] == "-10.0435876" && found["height-m"] == "500.06" && found["above-ground-m"] == "336.21");
        CHECK(logLine(small) == "stats time 0.0 fps 0.0 ram-mib 1024 cpu 1 threads 20");
    }

    // Drawn again and again, also with fewer or more lines and at the bottom
    // of the terminal, there is one display below what was there before.
    for (int width : {80, 120}) {
        Screen screen(size_t(width), 30);
        for (int i = 0; i < 25; ++i) screen.write("before\n");
        for (const auto* f : {&full, &full, &small, &full, &small, &small, &full}) {
            const auto lines = layout(*f, width, true);
            screen.up = 0;
            screen.write(redraw(lines));
            CHECK(size_t(screen.up) == lines.size() && screen.x == 0 && !screen.strange && !screen.wide);
            CHECK(screen.y > 0 && screen.line(screen.y - 1) == "before");
            for (size_t i = 0; i < lines.size(); ++i) CHECK(screen.line(screen.y + i) == plain(lines[i]));
            for (size_t i = screen.y + lines.size(); i < screen.height; ++i) CHECK(screen.line(i).empty());
        }
    }

    // What frames note, and then a rest.
    {
        Frames frames;
        for (double ms : {0., 16., 17., 40., 15.}) frames.frame(ms);
        for (int i = 0; i < 2; ++i) frames.gpu(8), frames.pass("light", 1), frames.pass("sunrays", 2), frames.pass("sunrays", 1);
        frames.rays({}, 70), frames.rays({}, 50);
        Figures f, later;
        frames.take(f);
        CHECK(*f.fps > 0 && *f.frameMs == 16.5 && *f.slowestMs == 40 && *f.gpuMs == 8);
        CHECK(f.passes.size() == 2 && f.passes[1].first == "sunrays" && f.passes[1].second == 3);
        CHECK(!f.pixelRays && *f.splatRays == 70);
        frames.take(later);
        CHECK(*later.fps == 0 && !later.frameMs && !later.gpuMs && later.passes.empty() && !later.splatRays);
    }

    // Two readers of the same frames. The terminal takes them, and the picture looks at the last second.
    {
        const auto start = Frames::Clock::time_point() + std::chrono::hours(1);
        const auto at = [&](double ms) { return start + std::chrono::microseconds(int64_t(ms * 1000)); };
        Frames frames(start);
        Figures none;
        frames.recent(none, true);
        CHECK(*none.fps == 0 && !none.frameMs);
        for (int i = 1; i <= 200; ++i) { // 2 seconds of 10 ms, with a slow one in each, on the way at 30 m/s
            frames.frame(i == 50 ? 90 : i == 150 ? 40 : 10, at(10 * i));
            frames.gpu(i <= 100 ? 2 : 4), frames.pass("light", 1), frames.rays({}, uint64_t(i));
            frames.place({.18 * i, 100, .24 * i});
        }
        Figures picture, terminal, again, rest;
        frames.recent(picture, false);
        frames.take(terminal, at(2000));
        frames.recent(again, false);
        CHECK(*picture.slowestMs == 40 && *picture.gpuMs == 4 && *picture.splatRays == 200 && std::abs(*picture.fps - 1000 * 100 / 1030.) < .01);
        CHECK(picture.passes.size() == 1 && picture.passes[0].second == 1 && std::abs(*picture.speed - 30) < 1e-6);
        CHECK(*terminal.slowestMs == 90 && *terminal.gpuMs == 3 && std::abs(*terminal.fps - 100) < 1e-6 && std::abs(*terminal.speed - 30) < 1e-6);
        CHECK(*again.fps == *picture.fps && *again.slowestMs == 40); // nobody took anything away
        // Frames that only show the figures do not end a rest, nor change them.
        frames.frame(0, at(2400)), frames.gpu(77);
        frames.recent(rest, true);
        CHECK(*rest.fps == 0 && *rest.slowestMs == 40 && *rest.gpuMs == 4 && *rest.speed == 0);
        frames.take(terminal = {}, at(3000));
        CHECK(*terminal.fps == 1 && !terminal.frameMs);
        // One slow frame after the other is no rest.
        Frames slow(start);
        for (int i = 1; i <= 4; ++i) slow.frame(700, at(700 * i));
        Figures f;
        slow.recent(f, false);
        CHECK(std::abs(*f.fps - 1000 / 700.) < 1e-6);
    }

    // The speed: a freeze is no rest, a jump is no flight, and slow frames fly as fast.
    {
        const auto start = Frames::Clock::time_point() + std::chrono::hours(1);
        const auto at = [&](double ms) { return start + std::chrono::microseconds(int64_t(ms * 1000)); };
        Frames frames(start);
        for (int i = 1; i <= 60; ++i) frames.frame(16.7, at(16.7 * i)), frames.place({.501 * i, 0, 0});
        Figures frozen, thawed, away, back, terminal;
        frames.recent(frozen, false); // however late somebody asks
        CHECK(std::abs(*frozen.fps - 1000 / 16.7) < 1e-6 && std::abs(*frozen.speed - 30) < 1e-3 && *frames.newest() == at(1002));
        frames.frame(900, at(1902)), frames.place({57.06, 0, 0});
        frames.recent(thawed, false);
        CHECK(*thawed.slowestMs == 900 && std::abs(*thawed.speed - 30) < 1e-3 && *frames.newest() == at(1902));
        frames.jumped();
        frames.recent(away, false);
        CHECK(!away.speed && *away.fps > 0);
        frames.frame(20, at(1922)), frames.place({1e6, 0, 0});
        frames.take(terminal, at(1930));
        CHECK(!terminal.speed);
        frames.frame(20, at(1942)), frames.place({1e6 + .6, 0, 0});
        frames.recent(back, false);
        frames.take(terminal = {}, at(1950));
        CHECK(std::abs(*back.speed - 30) < 1e-3 && std::abs(*terminal.speed - 30) < 1e-3);
        // A rest between two flights takes no time. One frame alone has no speed.
        Figures again;
        frames.frame(0, at(9000)), frames.place({1e6 + .6, 0, 0});
        frames.take(terminal = {}, at(9001));
        CHECK(!terminal.speed);
        frames.frame(10, at(9010)), frames.place({1e6 + .9, 0, 0});
        frames.recent(again, false);
        CHECK(std::abs(*again.speed - 30) < 1e-3);

        for (double ms : {5., 16.7, 300., 400., 600., 1500., 4000.}) {
            Frames steady(start);
            int frame = 0, some = 0;
            for (int tick = 1; tick <= 60; ++tick) {
                while (ms * (frame + 1) <= 500 * tick) ++frame, steady.frame(frame > 1 ? ms : 0, at(ms * frame)), steady.place({.03 * ms * frame, 0, 0});
                Figures f, g;
                steady.take(f, at(500 * tick)), steady.recent(g, false);
                for (const auto& s : {f.speed, g.speed}) CHECK(!s || std::abs(*s - 30) < 1e-3);
                CHECK(f.speed.has_value() == bool(f.frameMs) && g.speed.has_value() == (frame > 1));
                some += f.speed.has_value();
            }
            CHECK(some >= std::min(58., 30000 / ms - 2));
        }
    }

    // The letters: all there, all different, and drawn where they should be.
    {
        using namespace picture_text;
        std::set<std::string> seen;
        for (int c = ' '; c <= '~' + 1; ++c) {
            std::string rows;
            for (int y = 0; y < glyphRows; ++y) rows += char('A' + glyphRow(char(c), y));
            CHECK(seen.insert(rows).second && (c == ' ') == (rows == "AAAAAAAAA"));
        }
        CHECK(glyphRow('\n', 0) == 0x1f && glyphRow('\xc3', 0) == 0x1f && glyphRow('1', 0) == 4 && glyphRow('1', 9) == 0);
        CHECK(size("") == std::pair(0, 9) && size("ab") == std::pair(11, 9) && size("ab", 3) == std::pair(33, 27));
        for (int scale : {1, 2, 3}) {
            const auto [w, h] = size("L", scale);
            Page page(w, h);
            draw(page, 0, 0, "L", 7, scale);
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) CHECK(page.pixels[size_t(y * w + x)] == (y / scale < 7 && (x < scale || y / scale == 6) ? 7 : 0));
        }
        Page small(4, 4); // and nothing beside the page
        for (int x = -20; x < 8; ++x)
            for (int y = -12; y < 8; ++y) draw(small, x, y, "@W#", 1, 2);
    }

    // The plate on the picture.
    {
        std::vector<std::string> passes;
        auto f = landscape();
        f.speed = 12.04;
        const auto all = rows(f, passes);
        const auto value = [](const std::vector<Row>& rows, const std::string& label) {
            for (const auto& r : rows) if (r.label == label) return r.value;
            return std::string("no row");
        };
        CHECK(all[0].label == "fps" && all[0].value == "58.9" && all[1].label == "longest ms" && all[1].value == "24.1" && all[2].label == "GPU ms" && all[2].value == "9.80");
        CHECK(value(all, "draw ms") == "1.61" && value(all, "splats drawn") == "1,234,567" && value(all, "tiles waiting") == "12" && value(all, "VRAM GiB") == "3.1 of 15.2" && value(all, "RAM GiB") == "2.4");
        CHECK(value(all, "above ground") == "336.2 m" && value(all, "height") == "500.1 m" && value(all, "speed") == "12.0 m/s" && value(all, "latitude deg") == "43.69074" && value(all, "longitude deg") == "-10.04359");
        // Rows stay where they are when a pass rests or numbers change.
        auto g = f;
        g.passes.erase(g.passes.begin() + 1), g.fps = 0, g.splats = 7, g.vram = 16000000000, g.spot->height = 35786e3, g.speed = 7800;
        const auto later = rows(g, passes);
        CHECK(later.size() == all.size() && value(later, "field ms") == "-" && later[0].value == "at rest" && value(later, "speed") == "7800 m/s");
        for (size_t i = 0; i < all.size(); ++i) CHECK(later[i].label == all[i].label && later[i].first == all[i].first && later[i].warn == (all[i].label == "VRAM GiB"));
        for (const auto& list : {all, later}) // with a gap between the columns
            for (const auto& r : list) CHECK(r.label.size() + r.value.size() < size_t(Plate::columns));
        const auto here = plate(all, 1833, 997, 1), there = plate(later, 1833, 997, 1);
        CHECK(here.scale == 1 && here.page.width == Plate::width && here.page.height == there.page.height && here.page.pixels != there.page.pixels);
        const auto has = [](const Plate& p, uint8_t tone) { return std::count(p.page.pixels.begin(), p.page.pixels.end(), tone); };
        CHECK(has(here, Plate::Label) && has(here, Plate::Value) && !has(here, Plate::Warning) && has(there, Plate::Warning));
        CHECK(plate(all, 3804, 2116, 1).scale == 2 && plate(all, 1833, 997, 2).scale == 2 && plate(all, 300, 997, 2).scale == 1);
        CHECK(plate(all, 2493, 1201, 1.25).scale == 1 && plate(all, 2493, 1201, 1.5).scale == 2 && plate(all, 3840, 2160, 3).scale == 3 && plate(all, 7680, 4320, 1).scale == 3 && plate(all, 480, 360, .6).scale == 1);
        // The border stays free, and it fits any window or is not there.
        std::vector<Row> many = all;
        for (int i = 0; i < 80; ++i) many.push_back({"a label that is far too long", "123456789012345678901234567890", false, i % 5 == 0});
        std::set<int> heights;
        for (const auto& list : {all, many, rows(roomy(), passes = {}), std::vector<Row>{}})
            for (int w : {1, 100, Plate::width + 2 * Plate::margin - 1, Plate::width + 2 * Plate::margin, 800, 4000})
                for (int h = 1; h < 2400; h += 7)
                    for (double ratio : {1., 2.}) {
                        const auto p = plate(list, w, h, ratio);
                        if (p.page.pixels.empty()) { CHECK(list.empty() || w < Plate::width + 2 * Plate::margin || h < 80); continue; }
                        CHECK((p.page.width + 2 * Plate::margin) * p.scale <= w && (p.page.height + 2 * Plate::margin) * p.scale <= h && p.page.height <= Plate::highest);
                        heights.insert(p.page.height);
                        for (int y = 0; y < p.page.height; ++y)
                            for (int x = 0; x < p.page.width; ++x)
                                if (x < Plate::border || y < Plate::border || x >= p.page.width - Plate::border || y >= p.page.height - Plate::border) CHECK(!p.page.pixels[size_t(y * p.page.width + x)]);
                    }
        CHECK(heights.size() > 5); // whole groups went
    }

    // The process, whose name may be anything.
    {
        Figures f;
        Process::status("Name:\tray\nVmHWM:\t 9000 kB\nVmRSS:\t 2048 kB\nThreads:\t17\n", f);
        CHECK(*f.ram == 2048 * 1024 && *f.threads == 17);
        CHECK(*Process::ticks("42 (a) b (c) S 1 2 3 4 5 6 7 8 9 10 300 45 0 0 20 0 17") == 345);
        CHECK(!Process::ticks(""));
        Process process;
        Figures first, second;
        process.read(first);
        CHECK(first.ram && first.threads && !first.cpu);
        process.read(second);
        CHECK(second.cpu && *second.cpu >= 0);
    }
    return 0;
}
