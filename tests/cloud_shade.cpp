// The shadow of clouds from their map: the edge of a round, thick cloud must not
// show the cells of the map, and a flat sheet must shade as its spread says. The
// lookup and the reading of a cell are those that the shader compiles, and sheets
// are packed as Ray packs them.
#include "../src/apps/ray/land_frame.h"
#include <cstdio>

// What the shader has built in.
using std::abs;
static float clamp(float x, float a, float b) { return std::clamp(x, a, b); }
static float exp(float x) { return std::exp(x); }
static float exp2(float x) { return std::exp2(x); }
static float floor(float x) { return std::floor(x); }
static float max(float a, float b) { return std::max(a, b); }
static float min(float a, float b) { return std::min(a, b); }
#include "../shaders/includes/cloud_cell.glsl"
#include "../shaders/includes/blend_cells.glsl"

// The depth of a cloud with a hard edge in a cell, as wide as a small heap.
constexpr double wide = 4.3, thick = 30;
double depthIn(int i, int j, double x, double y) {
    double inside = 0;
    for (int k = 0; k < 64; ++k) inside += std::hypot(i + (k % 8 + .5) / 8 - .5 - x, j + (k / 8 + .5) / 8 - .5 - y) < wide;
    return thick * inside / 64;
}
double lit(double depth) { return std::exp(-.7 * depth); }

// Where the cloud lies, and whether cells tell their light, as cloudShade() asks
// for it, or their depth.
double cloudX, cloudY;
bool light = true;
float cellLight(int i, int j, float, float) {
    const double depth = depthIn(i, j, cloudX, cloudY);
    return float(light ? lit(depth) : depth);
}
double shade(double u, double v, double x, double y, bool ofLight) {
    cloudX = x, cloudY = y, light = ofLight;
    const double sum = blendCells(float(u), float(v), 0, 0);
    return light ? sum : lit(sum);
}
// From four cells and their depth, as it was before.
double four(double u, double v, double x, double y) {
    const int i = int(std::floor(u)), j = int(std::floor(v));
    double sum = 0;
    for (int k = 0; k < 4; ++k) sum += (k & 1 ? u - i : 1 - u + i) * (k >> 1 ? v - j : 1 - v + j) * depthIn(i + (k & 1), j + (k >> 1), x, y);
    return lit(sum);
}

int main() {
    int bad = 0;
    const auto check = [&](bool ok, const char* what) { if (!ok) printf("FAILED: %s\n", what), ++bad; };
    double off = 0, jump = 0, least = 1;
    for (double x = 0; x < 1; x += 1 / 256.) {
        double sum = 0;
        for (int k = -2; k <= 3; ++k) {
            const float w = cellWeight(float(x - k));
            sum += w, least = std::min(least, double(w)), jump = std::max(jump, std::abs(double(w) - cellWeight(float(x + 1 / 256. - k))));
        }
        off = std::max(off, std::abs(sum - 1));
    }
    check(off < 1e-6 && least >= 0 && jump < .005, "the weights sum up to 1 and do not jump");

    // The edge of a round shadow faces away from its middle everywhere. One that
    // runs along the cells faces along their two axes and turns at corners. So
    // what counts is by how many degrees it faces elsewhere, over all directions
    // and over clouds that lie differently on the cells.
    struct Edge { double turned = 0, corner = 0, far = 0; };
    const auto edge = [](auto&& at) {
        Edge out;
        constexpr int clouds = 12, ways = 360;
        for (int c = 0; c < clouds; ++c) {
            const double x = std::fmod(c * .618, 1), y = std::fmod(c * .381, 1);
            double last = 0;
            for (int k = 0; k <= ways; ++k) {
                const double a = 2 * M_PI * k / ways, h = .02;
                double r = 3, step = 3;
                for (int i = 0; i < 24; ++i) step /= 2, r += at(x + r * std::cos(a), y + r * std::sin(a), x, y) < .5 ? step : -step;
                const double u = x + r * std::cos(a), v = y + r * std::sin(a);
                const double faces = std::atan2(at(u, v + h, x, y) - at(u, v - h, x, y), at(u + h, v, x, y) - at(u - h, v, x, y));
                const double turned = std::remainder(faces - a, 2 * M_PI) * 180 / M_PI;
                if (k) out.turned += turned * turned / (clouds * ways), out.far += r / (clouds * ways), out.corner = std::max(out.corner, std::abs(turned - last));
                last = turned;
            }
        }
        out.turned = std::sqrt(out.turned);
        return out;
    };
    const Edge now = edge([](double u, double v, double x, double y) { return shade(u, v, x, y, true); });
    const Edge before = edge(four), deep = edge([](double u, double v, double x, double y) { return shade(u, v, x, y, false); });
    for (const auto& [name, e] : {std::pair{"light of nine cells", now}, {"depth of four", before}, {"depth of nine", deep}})
        printf("%-20s the edge of a round cloud of %.1f cells lies at %.2f, faces %.1f degrees elsewhere, and turns by %.1f at its sharpest corner\n", name, wide, e.far, e.turned, e.corner);
    check(now.turned < .75 * before.turned, "the edge does not run along the cells");
    check(now.corner < .25 * before.corner, "the shadow has no corners");
    check(now.far < before.far, "and it is not as much too wide");

    // A flat sheet at a height, with a spread in height, against the sum over its
    // Gaussian. The light crosses all of the sheet that lies over the place. The
    // map keeps the spread along the light, which is longer the lower the sun, and
    // the shader has to turn it back. Both sides must agree on that.
    double wrong = 0;
    for (const double depth : {.5, 2., 8.})
        for (const double height : {1500., 6000., 11000.})
            for (const double spread : {60., 400., 1500.})
                for (const double up : {std::sin(5 * M_PI / 180), std::sin(15 * M_PI / 180), std::sin(60 * M_PI / 180)}) {
                    const uint32_t sheet = land_math::packSheet(depth, height, spread / up);
                    for (double steps = -4; steps <= 4; steps += .25) {
                        const double exact = lit(depth * .5 * std::erfc(steps / std::sqrt(2.)));
                        wrong = std::max(wrong, std::abs(lit(sheetCrossed(sheet, float(height + steps * spread), sheetSlope(float(up)))) - exact));
                    }
                }
    printf("A sheet of cloud lets through the light of suns at 5, 15 and 60 degrees with an error of at most %.3f\n", wrong);
    // The curve of the shader differs from the true sum by up to .047 at a depth of 8.
    check(wrong < .055, "a sheet shades as its spread along the light says");
    check(sheetCrossed(0, 0, 1) == 0, "a cell without a sheet lets all light through");
    printf(bad ? "%d checks failed\n" : "Shade of clouds: all checks passed\n", bad);
    return bad != 0;
}
