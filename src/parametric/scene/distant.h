#pragma once
// What stands far beyond the ground of a scene: balls with a place, and lights
// that are so far away that only their direction counts. These numbers are all
// that is known of them. What they are is a matter of whoever makes the scene.
#include <algorithm>
#include <array>
#include <cmath>
#include <istream>
#include <locale>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace parametric {

// Places are in meters from the center of the planet and along its axes, where
// y leads to the north pole, as in land/globe.h.
struct Distant {
    using Vec = std::array<double, 3>;
    std::string name;
    Vec at{};
    double radius = 0;
    Vec axis{0, 1, 0};              // of length 1, toward its own north
    double turn = 0;                // eastward around that axis, in radians
    std::array<float, 3> color{1, 1, 1}; // the share of the light that it sends back
    std::string picture;            // laid around it, from 180 degrees west to 180 east and from north to south
    struct Rings {
        double inner = 0, outer = 0; // meters from the middle of the ball
        std::string picture;        // from the inner edge on the left to the outer one. Its alpha is what a ring hides, seen from straight above
    };
    std::optional<Rings> rings;
    struct Light { Vec toward; double strength; }; // the way to its star, of length 1, and the light against that of the scene's sun outside of the air
    std::optional<Light> light; // or that of the scene
    // Optional drawing data supplied by the scene. An ellipse in the same
    // coordinates as at. Focus gives physical metres per scene metre.
    struct Track { Vec center, u, v; };
    std::optional<Track> track;
    double focus = 0;
    struct Sheet {
        std::string picture;
        double ratio = 1, depth = 0, drift = 0;
        Vec albedo{};
        double thickness = 0; // full radial extent, in sphere radii
        std::string detail;
        int repeats = 0; // around the equator
        std::optional<std::array<double,4>> fractions; // radial optical depth, inner quarter first
        std::optional<double> upperDrift; // outer two quarters, in radians per second
        std::optional<std::array<double,5>> flow; // shared drift, then two (amplitude, rate) pairs
        bool depth16 = false; // base map stores the high and low bytes in R and G
        std::optional<double> taper; // maximum fractional contraction about the profile centroid
        // Check both the input and the rounded edges used by the shader.
        const char* invalidGeometry() const {
            if (taper) {
                if (!(*taper >= 0 && *taper <= .75)) return "sheet taper out of its range";
                if (!fractions || !repeats) return "sheet taper needs a profile and detail";
                if (upperDrift || flow) return "sheet taper cannot use upper-drift or flow";
            }
            if (fractions && !thickness) return "sheet profile needs positive thickness";
            if (upperDrift && !fractions) return "sheet upper-drift needs a profile";
            if (flow && !upperDrift) return "sheet flow needs upper-drift";
            if (repeats && !thickness) return "sheet detail needs positive thickness";
            if (float(ratio) <= 1) return "sheet radius must exceed the ball radius";
            if (thickness > 0) {
                const double half = .5 * thickness;
                const float r = float(ratio), h = float(half);
                if (float(ratio - half) <= 1 || ratio + half > 2 ||
                    r - h <= 1 || r + h > 2 || r - h == r + h)
                    return "sheet edges must be distinct in single precision, above 1 and at most 2";
            }
            return nullptr;
        }
        struct Flow { double phase, sine, cosine; };
        Flow flowAt(double seconds) const {
            const auto& [speed, a, rateA, b, rateB] = flow.value();
            const auto wrap = [seconds](double rate) { return std::remainder(rate * seconds, 2 * M_PI); };
            return {wrap(speed), a * std::sin(wrap(rateA)), b * std::sin(wrap(rateB))};
        }
        double phase(double seconds) const { return std::remainder(drift * seconds, 2 * M_PI); }
        double upperPhase(double seconds) const { return std::remainder(upperDrift.value_or(drift) * seconds, 2 * M_PI); }
    };
    std::optional<Sheet> sheet;
    // Homogeneous outer layer, with inner and outer distances in body radii.
    struct Veil {
        double inner = 1, outer = 1, depth = 0;
        Vec albedo{};
    };
    std::optional<Veil> veil;
    double reach() const {
        return std::max({radius, rings ? rings->outer : 0.,
                         sheet ? radius * (sheet->ratio + .5 * sheet->thickness) : 0.,
                         veil ? radius * veil->outer : 0.});
    }
    bool hasVolume() const { return veil || (sheet && sheet->thickness > 0); }
    // A finite layer can lie inside the usual camera margin. Stay clear
    // of the solid and the renderer's 1.000001 visibility cutoff.
    double cameraLimit() const {
        return radius * (hasVolume() ? 1.000002 : 1.001);
    }

    // The way from its middle to the place where longitude and latitude are 0.
    // The shortest turn that takes y to the axis takes +z along, and then it
    // goes east by `turn`.
    Vec zero() const {
        const Vec& a = axis;
        // For a = -y every turn is as short. This one goes around x.
        const Vec z = a[1] < -1 + 1e-12 ? Vec{0, 0, -1} : Vec{-a[0] * a[2] / (1 + a[1]), -a[2], 1 - a[2] * a[2] / (1 + a[1])};
        const Vec east{a[1] * z[2] - a[2] * z[1], a[2] * z[0] - a[0] * z[2], a[0] * z[1] - a[1] * z[0]};
        const double c = std::cos(turn), s = std::sin(turn);
        return {c * z[0] + s * east[0], c * z[1] + s * east[1], c * z[2] + s * east[2]};
    }
};

struct FarLights {
    struct Light {
        std::array<double, 3> toward; // of length 1, along the axes of the planet
        float lux;                    // on a surface that faces it, before any air
        std::array<float, 3> color;   // only the ratio of its parts counts
    };
    static constexpr size_t most = 65536;
    std::vector<Light> lights;

    // One line for each light: a direction, its lux, and red, green and blue.
    // What follows a # is left out.
    static std::vector<Light> read(std::istream& file) {
        std::vector<Light> out;
        std::string line;
        for (int number = 1; std::getline(file, line); ++number) {
            std::istringstream in(line.substr(0, line.find('#')));
            in.imbue(std::locale::classic());
            double v[7];
            int found = 0;
            while (found < 7 && in >> v[found]) ++found;
            std::string rest;
            const bool bad = !in.eof() && (in.clear(), in >> rest);
            if (!found && !bad) continue;
            const auto refuse = [&](const char* what) { throw std::runtime_error("line " + std::to_string(number) + ": " + what); };
            if (found != 7 || bad) refuse("a light takes seven numbers: x y z lux red green blue");
            for (double x : v) if (!std::isfinite(x)) refuse("a number is not finite");
            const double far = std::hypot(v[0], v[1], v[2]);
            if (!(far > 0)) refuse("a light needs a direction, not 0 0 0");
            if (v[3] < 0 || v[4] < 0 || v[5] < 0 || v[6] < 0) refuse("lux and colors cannot be below 0");
            if (!(v[4] + v[5] + v[6] > 0)) refuse("a light needs a color, not 0 0 0");
            if (out.size() == most) refuse("a scene has at most 65536 far lights");
            const Light light{{v[0] / far, v[1] / far, v[2] / far}, float(v[3]), {float(v[4]), float(v[5]), float(v[6])}};
            // Only the ratio of the color counts, so ordinary numbers do for everybody.
            for (double x : {v[4], v[5], v[6]}) if (x > 1e6) refuse("a color goes up to 1000000");
            if (light.lux > 1e6f) refuse("a far light has at most 1000000 lux");
            if (v[4] + v[5] + v[6] < 1e-6) refuse("a color needs a part of at least 0.000001");
            out.push_back(light);
        }
        return out;
    }
};

} // namespace parametric
