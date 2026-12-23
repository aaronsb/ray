// The figures of --stats as text: they fit the terminal, a log keeps its keys,
// and a display that is drawn again covers the one before.
#include "../src/apps/ray/stats.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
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
    f.vram = 3328599654, f.vramBudget = 16320875724, f.ram = 2576980377, f.cpu = 214.6, f.threads = 61;
    return f;
}
// What a room without tiles and trees has.
Figures roomy() {
    Figures f;
    f.fps = 0., f.ram = 1 << 30, f.cpu = 1., f.threads = 20;
    return f;
}

// Just enough of a terminal: text, colors, wiping, and the cursor going up.
struct Screen {
    size_t width, height, x = 0, y = 0;
    std::vector<std::string> cells;
    bool strange = false, wide = false;
    int up = 0; // lines that the cursor went up
    Screen(size_t w, size_t h) : width(w), height(h), cells(h, std::string(w, ' ')) {}
    void write(const std::string& text) {
        for (size_t i = 0; i < text.size(); ++i) {
            if (text[i] == '\r') x = 0;
            else if (text[i] == '\n') { // the terminal adds the return
                x = 0;
                if (++y == height) cells.erase(cells.begin()), cells.emplace_back(width, ' '), --y;
            } else if (text[i] == '\x1b') {
                size_t end = i + 2;
                while (end < text.size() && (isdigit(text[end]) || text[end] == '?')) ++end;
                const int n = std::atoi(text.c_str() + i + 2);
                if (text[end] == 'A') up += n, strange |= size_t(n) > y, y -= std::min(y, size_t(n));
                else if (text[end] == 'K' && n == 2) cells[y].assign(width, ' ');
                else if (text[end] == 'J' && !n) {
                    cells[y].replace(x, std::string::npos, width - x, ' ');
                    for (size_t k = y + 1; k < height; ++k) cells[k].assign(width, ' ');
                } else if (text[end] != 'm') strange = true;
                i = end;
            } else if (x == width) wide = true;
            else cells[y][x++] = text[i];
        }
    }
    std::string line(size_t at) const { return cells[at].substr(0, cells[at].find_last_not_of(' ') + 1); }
};
std::string plain(const std::string& line) {
    std::string out;
    for (size_t i = 0; i < line.size(); ++i)
        if (line[i] == '\x1b') i = line.find('m', i);
        else out += line[i];
    return out;
}
} // namespace

int main() {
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
        for (const char* part : {"58.9 fps", "median 16.7 ms", "slowest 24.1 ms", "9.80 ms", "smooth 0.40", "1,234,567 drawn", "0.61 px wide", "5,120 plants", "412 ground",
                                 "12 waiting", "3 of 24 busy", "38 lamps", "1,204 pieces of lit ground", "212,004 for pixels", "524,288 fit in each", "VRAM 3.1 of 15.2 GiB", "RAM 2.4 GiB", "CPU 215 %", "61 threads"})
            CHECK(all.find(part) != std::string::npos);
    }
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
        CHECK(found["splats"] == "1234567" && found["ray-budget"] == "524288" && found["vram-mib"] == "3174" && found["busy"] == "3");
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
