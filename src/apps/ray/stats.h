#pragma once
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Running figures of performance for a terminal, with --stats. Nothing here
// knows Qt or Vulkan. What a scene does not have stays empty and is left out.
namespace stats {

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
    std::optional<uint64_t> vram, vramBudget, ram; // bytes
    std::optional<double> cpu; // 100 is one core
    std::optional<uint64_t> threads;
};

// What the renderer notes for each frame, until somebody takes it.
class Frames {
  public:
    void frame(double ms) { ++count, ms > 0 ? times.push_back(ms) : void(); } // 0 after a rest
    void gpu(double ms) { gpuSum += ms, ++gpuCount; }
    void pass(const char* name, double ms);
    void rays(std::optional<uint64_t> pixels, uint64_t splats); // that were asked for
    void take(Figures& to);

  private:
    using Clock = std::chrono::steady_clock;
    Clock::time_point since = Clock::now();
    uint32_t count = 0, gpuCount = 0;
    std::optional<uint64_t> pixelRays, splatRays;
    std::vector<double> times;
    double gpuSum = 0;
    std::vector<std::pair<const char*, double>> passes; // in the order of a frame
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

// One line of "key value" pairs. A key never changes its meaning.
std::string logLine(const Figures& f);
// The display, no line wider than the terminal.
std::vector<std::string> layout(const Figures& f, int width, bool color);
// Draws lines from the cursor down, wipes what is below, and goes back up.
// The cursor rests on the first line, so the next drawing covers this one.
std::string redraw(const std::vector<std::string>& lines);

// Standard output, as a log or as a display that stays in place.
class Terminal {
  public:
    explicit Terminal(bool live);
    ~Terminal();
    Terminal(const Terminal&) = delete;
    Terminal& operator=(const Terminal&) = delete;
    void show(const Figures& f);

  private:
    bool live;
};
} // namespace stats
