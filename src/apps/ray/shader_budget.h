#pragma once
#include <algorithm>
#include <cstdint>

// The driver reports a per-process budget. Reserve room for the active scene,
// swap chain growth and future passes. This is admission control, not a claim
// about driver-private allocation sizes.
struct ShaderBudget {
    unsigned foreground, background;
    uint64_t reserve;
    static constexpr uint64_t GiB = 1ull << 30;

    static uint64_t reserveBytes(uint64_t budget) { return std::max(GiB, budget / 4); }

    static ShaderBudget forDevice(uint64_t budget, uint64_t used, unsigned cores) {
        const auto room = budget - std::min(used,budget);
        const auto keep = reserveBytes(budget);
        const unsigned available = std::max(1u, cores / 2);
        if (!budget || room <= keep) return {1, 0, keep};
        if (budget <= 4 * GiB) return {std::min(available,2u), 0, keep};
        const unsigned limit = budget <= 8 * GiB ? 4 : budget <= 16 * GiB ? 6 : 8;
        const unsigned extra = room < keep + GiB ? 0 : budget <= 8 * GiB ? 1 : 2;
        return {std::min(limit,available), std::min(extra,cores / 4), keep};
    }
};
