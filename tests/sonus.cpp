#include "../src/apps/ray/sonus/synth.h"
#include <cstdio>
#include <vector>

using namespace sonus;
static std::vector<float> play(Input input, int block = 960) {
    Synth synth;
    std::vector<float> out(2 * Synth::rate);
    for (int i = 0; i < Synth::rate; i += block)
        synth.render(out.data() + 2*i, std::min(block, Synth::rate-i), input);
    return out;
}

static double energy(const std::vector<float>& samples) {
    double total = 0;
    for (float x : samples) {
        if (!std::isfinite(x) || std::abs(x) >= .9f) return -1;
        total += x*x;
    }
    return total;
}

int main() {
    const Input rain{0, 0, 90, 0, 1};
    const auto soft = play(rain);
    const auto hard = play({0, 0, 90, 0, 1, 1});
    if (energy(play({0, 0, 0, 1, 1})) != 0 || energy(play({0, 0, 90, 0, 0})) != 0)
        return std::puts("Expected silence at rest or without a medium"), 1;
    if (energy(soft) <= 0 || energy(hard) <= 0 || soft == hard)
        return std::puts("Expected distinct, finite soft and hard impacts"), 1;
    // Fused operations can round differently in short blocks. Keep
    // the tolerance well below a single 16-bit output level.
    const auto shortBlocks = play(rain, 73);
    if (!std::equal(soft.begin(), soft.end(), shortBlocks.begin(),
                    [](float a, float b) { return std::abs(a - b) < 1.e-6f; }))
        return std::puts("Impact timing depends on audio block size"), 1;
    const double slow = energy(play({0, 0, 10, 1, 0}));
    if (slow <= 0 || energy(play({0, 0, 90, 1, 0})) <= slow)
        return std::puts("Expected air response to increase with speed"), 1;
}
