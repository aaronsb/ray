// What ozone takes from the light between two heights, against a sum in steps of
// 10 meters. The functions are those that the shader compiles.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>

// What the shader has built in.
static double max(double a, double b) { return std::max(a, b); }
static float clamp(float x, float a, float b) { return std::clamp(x, a, b); }
using std::abs;
#include "../shaders/includes/ozone.glsl"

static double summed(double a, double b) {
    const double low = std::clamp(std::min(a, b), 0., 45000.), high = std::clamp(std::max(a, b), 0., 45000.), step = (high - low) / 4500;
    double all = 0;
    for (int k = 0; k < 4500; ++k) all += step * std::max(0., 1 - std::fabs(low + (k + .5) * step - 25000) / 15000);
    return all / std::fabs(b - a);
}

int main() {
    int bad = 0;
    std::mt19937 random(5);
    std::uniform_real_distribution<double> any;
    double worst = 0;
    for (int k = 0; k < 4000; ++k) {
        // One end in the air, the other there too or up to a million kilometers away.
        const double a = 60000 * any(random), b = k % 2 ? 60000 * any(random) : std::pow(10, 3 + 6 * any(random));
        if (std::fabs(b - a) < 1) continue;
        // In light: what is left of the red, straight up. Colors have 255 steps.
        const double left = std::exp(-std::fabs(b - a) * 1.9e-6 * ozoneBetween(float(a), float(b))), right = std::exp(-std::fabs(b - a) * 1.9e-6 * summed(a, b));
        worst = std::max(worst, std::fabs(left - right));
    }
    if (worst > 1e-4) printf("FAILED: the light that is left is wrong by %.5f\n", worst), ++bad;
    // Thin clouds of ice lie between 10 and 16 km. However far away the camera is,
    // they keep at least 97 % of their red.
    for (const float away : {4e5f, 5e6f, 1.2742e7f, 8.5e7f, 1e9f})
        for (const float cloud : {9000.f, 11000.f, 12000.f, 14000.f, 16000.f})
            if (const double left = std::exp(-(away - cloud) * 1.9e-6 * ozoneBetween(away, cloud)); left < .97 || left > .98)
                printf("FAILED: from %.0f km a cloud at %.0f km keeps %.3f of its red\n", away / 1000, cloud / 1000, left), ++bad;
    printf("ozone: the light that is left is right to %.6f\n", worst);
    return bad != 0;
}
