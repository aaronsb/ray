// How long the residency table takes for a frame, in each version. Counts what
// it allocates while frames run, which has to be nothing. Not a test of ctest,
// since times depend on what else the machine does.
#include "../src/residency/residency.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

// Every malloc of the program comes by here, those of Rust included.
static size_t allocations = 0;
extern "C" void* __libc_malloc(size_t);
extern "C" void* __libc_realloc(void*, size_t);
extern "C" void* __libc_calloc(size_t, size_t);
extern "C" void* malloc(size_t n) noexcept { ++allocations; return __libc_malloc(n); }
extern "C" void* realloc(void* p, size_t n) noexcept { ++allocations; return __libc_realloc(p, n); }
extern "C" void* calloc(size_t n, size_t each) noexcept { ++allocations; return __libc_calloc(n, each); }

struct Times { double median, worst; };

// `entries` tiles are in system memory and a half of these in video memory,
// both full. A frame asks for `wanted` tiles, of which `fresh` are new, so as
// many are made, sent, and dropped from each memory, up to 64 in a frame. With
// all of them fresh the camera jumps in every frame.
static Times measure(const ResApi& a, uint32_t entries, uint32_t wanted, uint32_t fresh, bool cold, int frames, size_t& allocated) {
    constexpr uint32_t size = 283000;
    // Room for what a frame adds before plan drops the oldest.
    const ResSetup setup{entries + entries / 4 + std::min(4 * fresh, 256u), 1, uint64_t(size) * std::max(entries / 2, wanted + 160), uint64_t(size) * entries, 0};
    ResTable* t = a.create(&setup);
    std::vector<ResWant> wants(wanted);
    std::vector<ResOrder> orders(4096 + entries);
    static std::vector<uint64_t> other(size_t(192) << 20 >> 3); // more than all caches hold
    uint64_t now = 0, first = 1;
    double took = 0;
    const auto frame = [&](uint32_t limit) {
        for (uint32_t k = 0; k < wanted; ++k) { // the caller's part, not timed
            const uint64_t key = first + k;
            // The rank changes in each frame, as with a camera that moves.
            wants[k] = {key * 0x9e3779b97f4a7c15u, wants[k].at, k ? wants[k / 4].at : ResHandle{}, float((key * 7919 + now) % 1000), size, k * 4 >= wanted ? uint32_t(RES_SHOWN) : 0u, 0};
        }
        if (cold) for (auto& v : other) v += now;
        const auto from = std::chrono::steady_clock::now();
        ++now;
        a.begin(t, now, now > 3 ? now - 3 : 0);
        a.want(t, wants.data(), wanted);
        const uint32_t n = a.plan(t, limit, limit, orders.data(), uint32_t(orders.size()));
        for (uint32_t k = 0; k < n; ++k) if (orders[k].what == RES_MAKE) a.made(t, orders[k].at, size);
        took = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
    };
    // The window moves on over the keys.
    const auto move = [&](uint32_t by) {
        for (uint32_t k = 0; k < wanted; ++k) wants[k].at = k + by < wanted ? wants[k + by].at : ResHandle{};
        first += by;
    };
    // Fill it with a wide window, then go on with the one to be measured.
    const uint32_t narrow = wanted;
    const bool warm = !cold;
    cold = false, wanted = std::max(narrow, entries / 8), wants.assign(wanted, {});
    for (uint64_t sum = 0; sum < uint64_t(entries) * 5 / 4; sum += wanted) frame(~0u), frame(~0u), move(wanted);
    wanted = narrow, cold = !warm, wants.assign(wanted, {});
    for (int k = 0; k < 20; ++k) frame(~0u), move(fresh);
    std::vector<double> all;
    all.reserve(size_t(frames));
    const auto full = a.totals(t);
    const size_t before = allocations;
    for (int k = 0; k < frames; ++k) frame(64), all.push_back(took), move(fresh);
    allocated += allocations - before;
    if (full.system < uint64_t(size) * (entries - entries / 50)) std::printf("  the table is not full: %.0f %%\n", 100. * double(full.system) / (double(size) * entries));
    a.destroy(t);
    std::sort(all.begin(), all.end());
    return {all[all.size() / 2], all.back()};
}

static std::string load() {
    std::string one, two;
    std::ifstream("/proc/loadavg") >> one >> two;
    return one;
}

int main() {
    struct Version { const char* name; const ResApi* api; };
    std::vector<Version> versions{{"C++", residency_cpp()}};
#ifdef RAY_RUST_TRIAL
    versions.push_back({"Rust", residency_rust()});
#endif
    struct Case { uint32_t entries, wanted, fresh; int frames; };
    size_t allocated = 0;
    std::printf("%9s %8s %6s %5s  %-5s %9s %9s  load\n", "entries", "wanted", "fresh", "cache", "", "median ms", "worst ms");
    for (const Case c : {Case{5000, 1500, 0, 4000}, {5000, 1500, 20, 4000}, {5000, 1500, 1500, 2000}, {50000, 1500, 20, 2000}, {50000, 15000, 20, 1000}, {1000000, 1500, 20, 200}, {1000000, 300000, 20, 100}})
        for (const bool cold : {false, true})
            for (size_t turn = 0; turn < 2 * versions.size(); ++turn) { // in turn, so that a busy moment meets both
                    const auto& v = versions[(turn + 1) / 2 % versions.size()]; // A, B, B, A
                    const auto t = measure(*v.api, c.entries, c.wanted, c.fresh, cold, cold ? std::min(c.frames, 60) : c.frames, allocated);
                    std::printf("%9u %8u %6u %5s  %-5s %9.4f %9.4f  %s\n", c.entries, c.wanted, c.fresh, cold ? "cold" : "warm", v.name, t.median, t.worst, load().c_str());
                    std::fflush(stdout);
                }
    std::printf("%zu allocations while frames ran\n", allocated);
    return allocated > 0;
}
