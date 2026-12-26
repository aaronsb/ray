// What ozone takes from the light straight up between two heights, against a sum
// in steps of 10 meters. The functions are those that the shader compiles.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>

// What the shader has built in.
struct vec3 { float x, y, z; vec3(float a, float b, float c) : x(a), y(b), z(c) {} };
static vec3 operator+(vec3 a, vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
static float sqrt(float x) { return std::sqrt(x); }
static float exp(float x) { return std::exp(x); }
static float min(float a, float b) { return std::min(a, b); }
static float max(float a, float b) { return std::max(a, b); }
static float clamp(float x, float a, float b) { return std::clamp(x, a, b); }
using std::abs;
#include "../shaders/includes/air_way.glsl"

// The mean on the way from one height to the other.
static float ozoneBetween(float a, float b) {
    const float radius = 6371000, far = std::fabs(b - a);
    return airWay(a, b, b > a ? radius + b : -(radius + b), far, radius).z / far;
}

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
    // High clouds, seen from their own height up to a million kilometers.
    for (const double cloud : {9000., 11000., 12000., 14000., 16000.})
        for (double away = 12000; away < 1.1e9; away *= 1.2) {
            if (std::fabs(away - cloud) < 1) continue;
            const double far = std::fabs(away - cloud), left = std::exp(-far * 1.9e-6 * ozoneBetween(float(away), float(cloud))), right = std::exp(-far * 1.9e-6 * summed(away, cloud));
            if (std::fabs(left - right) > 1e-4) printf("FAILED: from %.0f km a cloud at %.0f km keeps %.3f of its red, not %.3f\n", away / 1000, cloud / 1000, left, right), ++bad;
        }
    printf("ozone: the light that is left is right to %.6f\n", worst);
    return bad != 0;
}
