#pragma once
#include "spot.h"
#include <array>
#include <chrono>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Running figures of performance, for a terminal with --stats and for the plate
// on the picture. Nothing here knows Qt or Vulkan. What a scene does not have stays empty and is left out.
namespace stats {

// Count renderer intervals over elapsed time. Short intervals in a burst
// should carry no more weight than the slow frames that preceded them.
class RenderRate {
  public:
    void frame(double ms) {
        if (ms <= 0) {
            *this = {};
            return;
        }
        elapsed += ms;
        ++frames;
        if (elapsed >= 500) {
            rate = 1000. * frames / elapsed;
            elapsed = 0;
            frames = 0;
        }
    }
    double fps() const { return rate; }

  private:
    double elapsed = 0, rate = 0;
    unsigned frames = 0;
};

struct Figures {
    double seconds = 0; // since the start
    std::optional<double> fps, frameMs, slowestMs, gpuMs; // the median frame, and the mean on the GPU
    std::vector<std::pair<std::string, double>> passes;   // milliseconds on the GPU
    std::optional<uint64_t> splats, splatsPlaced, splatsLoaded, splatPlants;
    std::optional<double> splatPixels;
    std::optional<uint64_t> treePlants, treeMeshes; // in the ray tree
    std::optional<uint64_t> ground, forest, sky, waiting, busy, workers;
    std::optional<uint64_t> lamps, litGround;
    std::optional<uint64_t> pixelRays, splatRays, rayBudget; // the most in one frame, and what fits of each
    std::optional<uint64_t> vram, vramBudget, ram, tiles, tilesBudget; // bytes. Tiles are a part of ram
    std::optional<double> cpu; // 100 is one core
    std::optional<uint64_t> threads;
    std::optional<Spot> spot; // on a planet
    std::optional<double> speed; // of the camera there, meters per second
};

// What the renderer notes for each frame. The terminal and the picture read the
// same notes, each at its own pace.
class Frames {
  public:
    using Clock = std::chrono::steady_clock;
    using Vec = std::array<double, 3>;
    explicit Frames(Clock::time_point start = Clock::now()) : taken(start) {}
    // Starts the notes of a frame. `ms` is the time since the one before, or 0 after a rest.
    void frame(double ms, Clock::time_point now = Clock::now());
    // These belong to the frame that was started last.
    void gpu(double ms) { auto& n = last(); n.gpuSum += ms, ++n.gpuCount; }
    void pass(const char* name, double ms);
    void rays(std::optional<uint64_t> pixels, uint64_t splats); // that were asked for
    void place(const Vec& meters) { last().place = meters; }    // of the camera
    void jumped() { for (auto& n : notes) n.place.reset(); }    // to somewhere else, which is no flight
    void take(Figures& to, Clock::time_point now = Clock::now()); // since the last time
    // Over the last second with frames, and it takes nothing away. While the
    // picture is `resting`, fps and speed are 0. Only the renderer knows that,
    // since no frame comes during a freeze either.
    void recent(Figures& to, bool resting) const;
    // The newest frame that recent() tells of.
    std::optional<Clock::time_point> newest() const;

  private:
    struct Note {
        Clock::time_point when;
        bool drawn = true, taken = false;
        double ms = 0, gpuSum = 0;
        uint32_t gpuCount = 0;
        std::vector<std::pair<const char*, double>> passes; // in the order of a frame
        std::optional<uint64_t> pixelRays, splatRays;
        std::optional<Vec> place;
    };
    std::deque<Note> notes;
    Clock::time_point taken;
    Note& last();
    using At = std::deque<Note>::const_iterator;
    void sum(At from, At to, Figures& out) const;
    At behindNewest() const;
};

// Memory, threads and load of this process.
class Process {
  public:
    void read(Figures& to);
    static void status(const std::string& text, Figures& to); // of /proc/self/status
    static std::optional<uint64_t> ticks(const std::string& text); // of /proc/self/stat

  private:
    std::optional<uint64_t> before;
    std::chrono::steady_clock::time_point at;
};

std::string grouped(uint64_t v); // 1,234,567
std::string gib(uint64_t bytes);

// One line of "key value" pairs. A key never changes its meaning.
std::string logLine(const Figures& f);
// The display, no line wider than the terminal.
std::vector<std::string> layout(const Figures& f, int width, bool color);
// Draws lines from the cursor down, wipes what is below, and goes back up.
// The cursor rests on the first line, so the next drawing covers this one.
std::string redraw(const std::vector<std::string>& lines);
} // namespace stats
