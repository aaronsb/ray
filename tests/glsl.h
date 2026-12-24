#pragma once
// Enough of GLSL to compile a few shader files as C++. Numbers such as 1. are
// doubles here, so functions take those and give floats.
#include <algorithm>
#include <cmath>

namespace glsl {
struct vec3 {
    float x = 0, y = 0, z = 0;
    vec3() = default;
    explicit vec3(double a) : vec3(a, a, a) {}
    vec3(double a, double b, double c) : x(float(a)), y(float(b)), z(float(c)) {}
};
inline vec3 operator+(vec3 a, vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline vec3 operator-(vec3 a, vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline vec3 operator-(vec3 a) { return {-a.x, -a.y, -a.z}; }
inline vec3 operator*(vec3 a, double s) { return {a.x*s, a.y*s, a.z*s}; }
inline vec3 operator*(double s, vec3 a) { return a*s; }
inline vec3 operator/(vec3 a, double s) { return {a.x/s, a.y/s, a.z/s}; }
inline float dot(vec3 a, vec3 b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
inline vec3 cross(vec3 a, vec3 b) { return {a.y*b.z - a.z*b.y, a.z*b.x - a.x*b.z, a.x*b.y - a.y*b.x}; }
inline float length(vec3 a) { return std::sqrt(dot(a, a)); }
inline vec3 normalize(vec3 a) { return a/length(a); }
inline float max(double a, double b) { return float(a > b ? a : b); }
inline float min(double a, double b) { return float(a < b ? a : b); }
inline float clamp(double x, double a, double b) { return min(max(x, a), b); }
inline float abs(double x) { return float(std::fabs(x)); }
inline float sqrt(double x) { return float(std::sqrt(x)); }
inline float exp(double x) { return float(std::exp(x)); }
inline float pow(double x, double y) { return float(std::pow(x, y)); }
inline float floor(double x) { return float(std::floor(x)); }
inline float cos(double x) { return float(std::cos(x)); }
inline float sin(double x) { return float(std::sin(x)); }
inline vec3 clamp(vec3 a, vec3 lo, vec3 hi) { return {clamp(a.x, lo.x, hi.x), clamp(a.y, lo.y, hi.y), clamp(a.z, lo.z, hi.z)}; }
inline vec3 pow(vec3 a, vec3 b) { return {pow(a.x, b.x), pow(a.y, b.y), pow(a.z, b.z)}; }
inline float atan(double y, double x) { return float(std::atan2(y, x)); }
#define OUT(T) T&
#include "../shaders/includes/glass.glsl"
#include "../shaders/includes/footprint.glsl"
#include "../shaders/includes/relief.glsl"
} // namespace glsl
