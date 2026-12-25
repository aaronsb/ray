// Figures of performance as text.
#include "stats.h"
#include "columns.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <unistd.h>

namespace stats {
using columns::fixed;
std::string grouped(uint64_t v) {
    auto text = std::to_string(v);
    for (int at = int(text.size()) - 3; at > 0; at -= 3) text.insert(size_t(at), ",");
    return text;
}
std::string gib(uint64_t bytes) { return fixed(double(bytes) / (1 << 30), 1); }
namespace {
std::string whole(const char* path) {
    std::ifstream file(path);
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}
} // namespace

// ---- What a frame notes

void Frames::frame(double ms, Clock::time_point now) {
    // A second for the picture, and all that the terminal has not taken, unless
    // nobody takes it. The way of the first one of those begins at the one before.
    while (notes.size() > 1 && notes.front().when < now - std::chrono::seconds(notes.front().taken ? 1 : 10) && notes[0].taken == notes[1].taken) notes.pop_front();
    notes.emplace_back();
    notes.back().when = now, notes.back().ms = ms;
}

Frames::Note& Frames::last() {
    if (notes.empty()) {
        notes.emplace_back();
        notes.back().when = Clock::now(), notes.back().drawn = false;
    }
    return notes.back();
}

void Frames::pass(const char* name, double ms) {
    auto& passes = last().passes;
    const auto found = std::find_if(passes.begin(), passes.end(), [&](const auto& p) { return !std::strcmp(p.first, name); });
    if (found == passes.end()) passes.push_back({name, ms});
    else found->second += ms;
}

void Frames::rays(std::optional<uint64_t> pixels, uint64_t splats) {
    auto& n = last();
    n.pixelRays = std::max(n.pixelRays, pixels); // nothing is less than any number
    n.splatRays = std::max(n.splatRays, std::optional(splats));
}

void Frames::sum(At from, At to, Figures& out) const {
    std::vector<double> times;
    double gpuSum = 0;
    uint32_t gpuCount = 0;
    double way = 0, seconds = 0; // from frame to frame, without rests and jumps
    for (auto n = from; n != to; ++n) {
        if (n->ms > 0) times.push_back(n->ms);
        gpuSum += n->gpuSum, gpuCount += n->gpuCount;
        for (const auto& [name, ms] : n->passes) {
            const auto found = std::find_if(out.passes.begin(), out.passes.end(), [&, name = name](const auto& p) { return p.first == name; });
            if (found == out.passes.end()) out.passes.push_back({name, ms});
            else found->second += ms;
        }
        out.pixelRays = std::max(out.pixelRays, n->pixelRays), out.splatRays = std::max(out.splatRays, n->splatRays);
        if (n->ms > 0 && n->place && n != notes.cbegin() && std::prev(n)->place) {
            const auto &a = *std::prev(n)->place, &b = *n->place;
            way += std::hypot(b[0] - a[0], b[1] - a[1], b[2] - a[2]);
            seconds += std::chrono::duration<double>(n->when - std::prev(n)->when).count();
        }
    }
    if (!times.empty()) {
        std::sort(times.begin(), times.end());
        const auto half = times.size() / 2;
        out.frameMs = times.size() % 2 ? times[half] : (times[half - 1] + times[half]) / 2;
        out.slowestMs = times.back();
    }
    if (gpuCount) {
        out.gpuMs = gpuSum / gpuCount;
        for (auto& [name, ms] : out.passes) ms /= gpuCount;
    } else out.passes.clear();
    if (seconds > 0) out.speed = way / seconds;
}

void Frames::take(Figures& to, Clock::time_point now) {
    const double seconds = std::chrono::duration<double>(now - taken).count();
    const auto from = std::find_if(notes.cbegin(), notes.cend(), [](const auto& n) { return !n.taken; });
    taken = now;
    to.fps = seconds > 0 ? double(std::count_if(from, notes.cend(), [](const auto& n) { return n.drawn; })) / seconds : 0;
    sum(from, notes.cend(), to);
    for (auto n = notes.rbegin(); n != notes.rend() && !n->taken; ++n) n->taken = true;
}

// A frame after a rest has no time, and may be there only to show the figures.
Frames::At Frames::behindNewest() const {
    return std::find_if(notes.crbegin(), notes.crend(), [](const auto& n) { return n.ms > 0; }).base();
}

std::optional<Frames::Clock::time_point> Frames::newest() const {
    const auto end = behindNewest();
    return end == notes.cbegin() ? std::nullopt : std::optional(std::prev(end)->when);
}

void Frames::recent(Figures& to, bool resting) const {
    to.fps = 0;
    const auto timed = behindNewest(), end = timed == notes.cbegin() ? notes.cend() : timed;
    if (end == notes.cbegin()) return;
    const auto since = std::prev(end)->when - std::chrono::seconds(1);
    const auto from = std::find_if(notes.cbegin(), end, [&](const auto& n) { return n.when > since; });
    sum(from, end, to);
    double ms = 0;
    int frames = 0;
    for (auto n = from; n != end; ++n) ms += n->ms, frames += n->ms > 0;
    if (resting) to.speed = 0;
    else if (frames) to.fps = 1000 * frames / ms;
}

// ---- The process

void Process::status(const std::string& text, Figures& to) {
    std::istringstream lines(text);
    for (std::string line; std::getline(lines, line);) {
        unsigned long long n;
        if (std::sscanf(line.c_str(), "VmRSS: %llu kB", &n) == 1) to.ram = n * 1024;
        if (std::sscanf(line.c_str(), "Threads: %llu", &n) == 1) to.threads = n;
    }
}

std::optional<uint64_t> Process::ticks(const std::string& text) {
    // The name of the program may hold spaces and brackets itself.
    const auto name = text.rfind(')');
    unsigned long long user, system;
    if (name == std::string::npos ||
        std::sscanf(text.c_str() + name + 1, " %*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %llu %llu", &user, &system) != 2) return {};
    return user + system;
}

void Process::read(Figures& to) {
    status(whole("/proc/self/status"), to);
    const auto used = ticks(whole("/proc/self/stat"));
    const auto now = std::chrono::steady_clock::now();
    const double seconds = std::chrono::duration<double>(now - at).count();
    if (used && before && seconds > 0) to.cpu = 100. * double(*used - *before) / double(sysconf(_SC_CLK_TCK)) / seconds;
    before = used, at = now;
}

// ---- As text

std::string logLine(const Figures& f) {
    std::string line = "stats time " + fixed(f.seconds, 1);
    const auto real = [&](const std::string& key, const std::optional<double>& v, int digits) {
        if (v) line += " " + key + " " + fixed(*v, digits);
    };
    const auto count = [&](const char* key, const std::optional<uint64_t>& v, uint64_t unit = 1) {
        if (v) line += std::string(" ") + key + " " + std::to_string(*v / unit);
    };
    real("fps", f.fps, 1), real("frame-ms", f.frameMs, 2), real("slowest-ms", f.slowestMs, 2), real("gpu-ms", f.gpuMs, 2);
    for (const auto& [name, ms] : f.passes) real("gpu-" + name, ms, 2);
    count("splats", f.splats), real("splat-px", f.splatPixels, 2), count("splat-plants", f.splatPlants);
    count("splats-placed", f.splatsPlaced), count("splats-loaded", f.splatsLoaded);
    count("tree-plants", f.treePlants), count("tree-meshes", f.treeMeshes);
    count("ground", f.ground), count("forest", f.forest), count("sky", f.sky), count("waiting", f.waiting);
    count("busy", f.busy), count("workers", f.workers);
    count("lamps", f.lamps), count("lit-ground", f.litGround);
    count("pixel-rays", f.pixelRays), count("splat-rays", f.splatRays), count("ray-budget", f.rayBudget);
    count("vram-mib", f.vram, 1 << 20), count("vram-budget-mib", f.vramBudget, 1 << 20), count("ram-mib", f.ram, 1 << 20);
    count("tiles-mib", f.tiles, 1 << 20), count("tiles-budget-mib", f.tilesBudget, 1 << 20);
    real("cpu", f.cpu, 0), count("threads", f.threads);
    if (f.spot) real("latitude", f.spot->latitude, 7), real("longitude", f.spot->longitude, 7), real("height-m", f.spot->height, 2), real("above-ground-m", f.spot->above, 2);
    real("speed-m-per-s", f.speed, 2);
    return line;
}

std::vector<std::string> layout(const Figures& f, int width, bool color) {
    std::vector<std::string> lines;
    std::vector<columns::Part> parts;
    const auto count = [&](const std::optional<uint64_t>& v, const char* what, bool warn = false) {
        if (v) parts.push_back({grouped(*v) + what, warn});
    };
    const auto done = [&](const char* label) { columns::row(lines, label, parts, width, color), parts.clear(); };

    if (f.fps && *f.fps > 0) parts.push_back({fixed(*f.fps, 1) + " fps"});
    else if (f.fps) parts.push_back({"at rest"});
    if (f.frameMs) parts.push_back({"median " + fixed(*f.frameMs, 1) + " ms"});
    if (f.slowestMs) parts.push_back({"slowest " + fixed(*f.slowestMs, 1) + " ms"});
    done("frames");
    if (f.spot) parts = {{"lat " + fixed(f.spot->latitude, 5)}, {"lon " + fixed(f.spot->longitude, 5)}, {"height " + Spot::length(f.spot->height)}, {f.spot->overGround()}};
    if (f.spot && f.speed) parts.push_back({Spot::length(*f.speed) + "/s"});
    done("place");
    if (f.gpuMs) parts.push_back({fixed(*f.gpuMs, 2) + " ms"});
    for (const auto& [name, ms] : f.passes) parts.push_back({name + " " + fixed(ms, 2)});
    done("GPU");
    count(f.splats, " drawn");
    if (f.splatPixels) parts.push_back({fixed(*f.splatPixels, 2) + " px wide"});
    count(f.splatPlants, " plants"), count(f.splatsPlaced, " placed on meshes"), count(f.splatsLoaded, " in the scene");
    done("splats");
    count(f.treePlants, " plants"), count(f.treeMeshes, " meshes in all");
    done("ray tree");
    count(f.ground, " ground"), count(f.forest, " forest"), count(f.sky, " sky"), count(f.waiting, " waiting");
    if (f.tiles && f.tilesBudget) parts.push_back({"hold " + gib(*f.tiles) + " of " + gib(*f.tilesBudget) + " GiB of RAM"});
    done("tiles");
    if (f.busy && f.workers) parts.push_back({grouped(*f.busy) + " of " + grouped(*f.workers) + " busy"});
    done("workers");
    count(f.lamps, " lamps"), count(f.litGround, " pieces of lit ground");
    done("light");
    // Rays that do not fit are not sent.
    if (f.rayBudget) {
        count(f.pixelRays, " for pixels", f.pixelRays > f.rayBudget), count(f.splatRays, " for splats", f.splatRays > f.rayBudget);
        if (!parts.empty()) count(f.rayBudget, " fit in each");
    }
    done("shadows");
    if (f.vram && f.vramBudget) parts.push_back({"VRAM " + gib(*f.vram) + " of " + gib(*f.vramBudget) + " GiB", *f.vram > *f.vramBudget / 10 * 9});
    if (f.ram) parts.push_back({"RAM " + gib(*f.ram) + " GiB"});
    done("memory");
    if (f.cpu) parts.push_back({"CPU " + fixed(*f.cpu, 0) + " %"});
    count(f.threads, " threads");
    done("process");
    return lines;
}

std::string redraw(const std::vector<std::string>& lines) {
    std::string text = "\r";
    for (const auto& line : lines) text += "\x1b[2K" + line + "\n";
    text += "\x1b[J";
    if (!lines.empty()) text += "\x1b[" + std::to_string(lines.size()) + "A";
    return text;
}
} // namespace stats
