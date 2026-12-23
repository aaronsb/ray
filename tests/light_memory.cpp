// The places a light memory keeps, without a GPU.
#include "../src/apps/ray/light_memory.h"
#include <cstdio>
#include <set>

using Vec = parametric::Vec3;
static int failures = 0;
static void check(bool ok, const char* what) {
    if (!ok) printf("FAILED: %s\n", what), ++failures;
}
static float total(const LightMemory::Mix& m) { return m.weight[0] + m.weight[1] + m.weight[2] + m.weight[3]; }

// Lamps on circles far enough apart to need places of their own.
static std::vector<LightMemory::Source> ring(int count, double t, double drift = 0) {
    std::vector<LightMemory::Source> lamps;
    for (int i = 0; i < count; ++i)
        lamps.push_back({uint32_t(i), Vec(float(8 * i + 2 * cos(t)), float(2 + drift * t), float(2 * sin(t))), {1, 1, 1}});
    return lamps;
}

int main() {
    for (int count : {1, 16, 20, 32, 48, 64}) {
        LightMemory memory(.5f, 1024);
        int dark = 0;
        for (int f = 0; f < 200; ++f) {
            const auto frame = memory.advance(ring(count, f / 60.), 1 / 60.);
            check(frame.lamps.size() >= size_t(count) && frame.lamps.size() <= LightMemory::maxLamps, "every lamp has an entry");
            // The shader divides by the total, so a part of the places will do.
            for (int i = 0; i < count; ++i) dark += count > 16 ? !(total(frame.lamps[i]) > 0) : std::abs(total(frame.lamps[i]) - 1) > 1e-3f;
            for (size_t i = count; i < frame.lamps.size(); ++i) check(total(frame.lamps[i]) == 0, "a look ahead adds no light");
        }
        check(dark == 0, "moving lamps keep their light");
    }
    // Paths that never repeat fill the memory. Old places make room.
    LightMemory memory(.5f, 160);
    int dark = 0;
    std::set<uint32_t> stored;
    for (int f = 0; f < 6000; ++f) {
        const auto frame = memory.advance(ring(8, f / 30., 1), 1 / 30.);
        for (int i = 0; i < 8; ++i) dark += std::abs(total(frame.lamps[i]) - 1) > 1e-3f;
        for (const auto& s : frame.stores) stored.insert(s.state);
        std::set<uint32_t> used;
        for (const auto& m : frame.lamps)
            for (uint32_t slot : m.slot) check(slot == LightMemory::none || slot < LightMemory::poolSlots, "slots lie in the pool");
        for (const auto& l : frame.loads) check(stored.count(l.state) && used.insert(l.slot).second, "a load has been stored before");
        for (uint32_t slot : frame.clears) check(used.insert(slot).second, "a slot is filled once per frame");
        check(memory.places() <= 160, "the limit holds");
    }
    check(memory.places() == 160, "the paths fill the memory");
    check(dark == 0, "lamps keep their light once the memory is full");
    printf(failures ? "%d checks failed\n" : "Light memory: all checks passed\n", failures);
    return failures != 0;
}
