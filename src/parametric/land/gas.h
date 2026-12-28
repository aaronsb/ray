#pragma once
#include <array>

namespace parametric {
// A clear, vertically exponential column. Each optical depth is integrated
// from the reference surface to infinity in 640, 550, 440 nm order.
struct GasColumn {
    static constexpr double minHeight = 1000, maxHeight = 20000, maxDepth = 8;
    double height = 0;
    std::array<double, 3> scatter{}, absorb{};
    double depth(int i) const { return scatter[i] + absorb[i]; }
};
} // namespace parametric
