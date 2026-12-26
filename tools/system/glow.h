#pragma once
// The color of a glowing body (Kim and others 2002, by way of the CIE's x and y).
#include <algorithm>
#include <array>

// Light in red, green and blue as a screen mixes it, before its curve, the strongest at 1.
inline std::array<double, 3> glow(double kelvin) {
    const double t = std::clamp(kelvin, 1667., 25000.), a = 1e3 / t, x = t < 4000 ? -.2661239 * a * a * a - .2343589 * a * a + .8776956 * a + .179910 : -3.0258469 * a * a * a + 2.1070379 * a * a + .2226347 * a + .240390;
    const double y = t < 2222 ? -1.1063814 * x * x * x - 1.34811020 * x * x + 2.18555832 * x - .20219683
                   : t < 4000 ? -.9549476 * x * x * x - 1.37418593 * x * x + 2.09137015 * x - .16748867
                              : 3.0817580 * x * x * x - 5.87338670 * x * x + 3.75112997 * x - .37001483;
    const double X = x / y, Z = (1 - x - y) / y;
    std::array<double, 3> c{3.2406 * X - 1.5372 - .4986 * Z, -.9689 * X + 1.8758 + .0415 * Z, .0557 * X - .2040 + 1.0570 * Z};
    const double most = std::max({c[0], c[1], c[2]});
    for (double& v : c) v = std::max(0., v / most);
    return c;
}
