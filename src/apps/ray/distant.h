#pragma once
// Balls and lights far beyond the planet, as the shader wants them. Their places
// stay in doubles here. Only the direction from the eye and the distance in radii
// become floats, so a ball stands still in the picture however far away it is.
// This is the way of Celestia and SpaceEngine, which draw each body around the
// camera and at its own scale. Nothing here needs a renderer.
#include "../../parametric/scene/distant.h"
#include "land_frame.h"
#include <cstddef>
#include <cstring>
#include <limits>
#include <optional>

namespace distant {
using Vec = LandFrame::Vec;
constexpr double pi = 3.14159265358979;

// The sky pass needs the unmodified single-slice picture buffer. Both a
// clock preview and the drawing pass must use the same camera restrictions.
inline bool canProject(bool picture, double aperture, bool emission, uint32_t slices) {
    return picture && aperture == 0 && !emission && slices == 1;
}

// As in shaders/includes/distant_ball.glsl.
struct Body {
    float toward[3], far, pole[3], inner, zero[3], outer, flat[3], thin, color[3];
    uint32_t picture = 0, strip = 0;
    float reach = 0;
    uint32_t relief = 0;
    float heightRange = 0;
    float sun[3]{}, strength = 1;
    float tint[3]{}, sheetRadius = 0;
    uint32_t sheet = 0;
    float depth = 0, phase = 0, thickness = 0;
    uint32_t detail = 0;
    float repeats = 0, sheetOffset = 0, diagonal = 0;
    float density[4]{1,1,1,1}; // extinction relative to the vertical mean
    float upperPhase = 0, flowPhase = 0, flowSine = 0, flowCosine = 0;
    float veilTint[3]{}, veilInner = 0;
    float veilOuter = 0, veilDepth = 0, veilOffset = 0;
    uint32_t flow = 0;
    float taper = 0, padding[3]{};
};
static_assert(offsetof(Body, taper) == 224 && sizeof(Body) == 240);
constexpr size_t mostBodies = 64;
constexpr int rows = 1024; // of the sums of a ring

// The buffer begins with this.
struct Head {
    uint32_t count[4]{};
    float axes[3][4]{};
    Body body[mostBodies];
};

struct Away {
    Vec toward; // of length 1
    double far;
};
inline Away away(const Vec& place, const Vec& eye) {
    const Vec d{place[0] - eye[0], place[1] - eye[1], place[2] - eye[2]};
    const double far = std::sqrt(land_math::dot(d, d));
    return {{d[0] / far, d[1] / far, d[2] / far}, far};
}
// The angle between two directions of length 1, exact also where it is small.
inline double between(const Vec& a, const Vec& b) {
    const Vec less{a[0] - b[0], a[1] - b[1], a[2] - b[2]}, more{a[0] + b[0], a[1] + b[1], a[2] + b[2]};
    return 2 * std::atan2(std::sqrt(land_math::dot(less, less)), std::sqrt(land_math::dot(more, more)));
}
// Inside the outer bound of a ring, even a ray pointing away from
// the planet can reach the annulus. Let the plane test decide there.
inline double wide(double radius, double far) { return radius >= far ? pi : std::asin(radius / far); }

// Who looks, in meters from the center of the planet and along its axes.
struct Eye {
    Vec at, forward;
    double pixel;  // the angle of a pixel in the middle of the picture
    double corner; // and from there to a corner
    bool planet = true; // whether there is one to hide things
    double referenceRadius = parametric::Planet::radius;
};

// Whether a ray of the camera could meet something there. The planet is a smooth
// ball here, and its mountains only hide more.
inline bool inView(const Eye& eye, const Away& to, double angle) {
    using namespace land_math;
    angle += 4 * eye.pixel;
    if (between(to.toward, eye.forward) > eye.corner + angle) return false;
    const double out = std::sqrt(dot(eye.at, eye.at));
    if (!eye.planet || out <= eye.referenceRadius) return true;
    const Vec down{-eye.at[0] / out, -eye.at[1] / out, -eye.at[2] / out};
    return between(to.toward, down) + angle > std::asin(eye.referenceRadius / out);
}

// Rings seen nearly along their plane get thinner than the rays through a pixel
// lie apart, and would flicker. They are drawn a little less flat then, a whole
// pixel high, and let more light through for that.
struct Turned { Vec flat; double thin; };
inline Turned ringsTurned(const Vec& pole, const Vec& toward, double outerPixels) {
    using namespace land_math;
    const double c = dot(pole, toward), least = std::min(.9, .5 / outerPixels);
    if (std::abs(c) >= least) return {pole, 1};
    const double side = c < 0 ? -least : least, square = std::sqrt((1 - least * least) / (1 - c * c));
    Vec flat;
    for (int k = 0; k < 3; ++k) flat[k] = (pole[k] - c * toward[k]) * square + side * toward[k];
    return {flat, std::abs(c) / least};
}

// Nothing if it is not in view, or the eye is inside of it. `sun` is that of the
// scene, for bodies without a light of their own.
inline std::optional<Body> seen(const parametric::Distant& d, const Eye& eye, const LandFrame& scene,
                                const QVector3D& sun, uint32_t sheet = 0, double seconds = 0, uint32_t detail = 0) {
    const Away to = away(d.at, eye.at);
    if (to.far <= d.radius * 1.000001) return {};
    const double angle = wide(d.reach(), to.far);
    if (!inView(eye, to, angle)) return {};
    Body b;
    const auto put = [&](const Vec& v, float (&out)[3]) {
        const auto turned = scene.turned(v);
        for (int k = 0; k < 3; ++k) out[k] = turned[k];
    };
    put(to.toward, b.toward), put(d.axis, b.pole), put(d.zero(), b.zero);
    if (d.light) put(d.light->toward, b.sun), b.strength = float(d.light->strength);
    else for (int k = 0; k < 3; ++k) b.sun[k] = sun[k];
    b.far = float(to.far / d.radius);
    b.inner = d.rings ? float(d.rings->inner / d.radius) : 0, b.outer = d.rings ? float(d.rings->outer / d.radius) : 0;
    const Turned turned = d.rings ? ringsTurned(d.axis, to.toward, d.rings->outer / to.far / eye.pixel) : Turned{d.axis, 1};
    put(turned.flat, b.flat), b.thin = float(turned.thin);
    std::copy(d.color.begin(), d.color.end(), b.color);
    if (d.veil) {
        b.veilInner = float(d.veil->inner);
        b.veilOuter = float(d.veil->outer);
        b.veilDepth = float(d.veil->depth);
        b.veilOffset = float(to.far / d.radius - d.veil->outer);
        std::copy(d.veil->albedo.begin(), d.veil->albedo.end(), b.veilTint);
    }
    if (d.sheet && sheet && d.sheet->depth > 0) {
        b.sheet = sheet;
        b.sheetRadius = float(d.sheet->ratio);
        b.thickness = float(d.sheet->thickness);
        if (d.sheet->fractions) {
            for (int i=0; i<4; ++i) b.density[i] = float(4*(*d.sheet->fractions)[i]);
        }
        // Resolve the radial offset before narrowing. A float distance
        // from the centre can span a narrow band in only a few steps.
        b.sheetOffset = float(to.far / d.radius - d.sheet->ratio);
        if (detail && d.sheet->repeats) {
            b.detail = detail;
            b.repeats = float(d.sheet->repeats);
            b.taper = float(d.sheet->taper.value_or(0));
            b.diagonal = float(2 * std::tan(eye.corner));
        }
        b.depth = float(d.sheet->depth);
        b.phase = float(d.sheet->phase(seconds));
        b.upperPhase = float(d.sheet->upperPhase(seconds));
        if (d.sheet->flow) {
            const auto f = d.sheet->flowAt(seconds);
            b.flow = 1;
            b.flowPhase = float(f.phase);
            b.flowSine = float(f.sine);
            b.flowCosine = float(f.cosine);
        }
        std::copy(d.sheet->albedo.begin(), d.sheet->albedo.end(), b.tint);
    }
    const double chord = 2 * std::sin(std::min(pi, angle + 4 * eye.pixel) / 2);
    b.reach = angle == pi ? 5.f : float(chord * chord); // above the maximum squared chord, including roundoff
    return b;
}

// How far it is from the surface of the nearest ball, below 0 inside of one.
inline double toNearest(const std::vector<parametric::Distant>& bodies, const Vec& eye) {
    double nearest = 1e300;
    for (const auto& b : bodies) nearest = std::min(nearest, away(b.at, eye).far - b.radius);
    return nearest;
}
// The eye, or the place above the surface if it is inside of a ball.
inline Vec outside(const std::vector<parametric::Distant>& bodies, Vec eye) {
    for (const auto& b : bodies) {
        const Away to = away(b.at, eye);
        const double least = b.cameraLimit();
        if (to.far < least && to.far > 0)
            for (size_t k = 0; k < 3; ++k) eye[k] = b.at[k] - least * to.toward[k];
    }
    return eye;
}

// Distances back along the viewing ray from a target inside the ball to
// the camera limit and the solid surface. The target can be off centre.
inline std::pair<float,float> zoomRange(const parametric::Distant& b, const Vec& target, const Vec& forward) {
    using namespace land_math;
    const Vec d{target[0]-b.at[0],target[1]-b.at[1],target[2]-b.at[2]};
    const double along = dot(d,forward), side2 = dot(d,d)-along*along;
    const auto distance = [&](double r) { return float(along + std::sqrt(std::max(0.,r*r-side2))); };
    // setDistance takes a float. Rounding inward can leave a camera at
    // the wheel stop just inside the double-precision rotation guard.
    return {std::nextafter(distance(b.cameraLimit()),std::numeric_limits<float>::infinity()),distance(b.radius)};
}

// ---- Lights in cells

// As distantCell in the shader.
inline uint32_t cellOf(const Vec& d, uint32_t side) {
    const double n = std::abs(d[0]) + std::abs(d[1]) + std::abs(d[2]);
    double x = d[0] / n, y = d[1] / n;
    if (d[2] < 0) {
        const double u = (1 - std::abs(y)) * (x < 0 ? -1 : 1), v = (1 - std::abs(x)) * (y < 0 ? -1 : 1);
        x = u, y = v;
    }
    const auto at = [&](double v) { return uint32_t(std::clamp(std::floor((.5 * v + .5) * side), 0., side - 1.)); };
    return at(y) * side + at(x);
}
constexpr uint32_t cells = 64;
// A light is also listed in cells this near, in radians. That is enough for its
// spot in pictures of 190 lines and more through the usual lens.
constexpr double beside = .012;

using Row = std::array<uint32_t, 4>;
inline Row rowOf(float a, float b, float c, float d) {
    const float v[4]{a, b, c, d};
    Row row;
    std::memcpy(row.data(), v, sizeof(v));
    return row;
}
// Where the lights of each cell begin, then the lights themselves.
struct Lights {
    std::vector<Row> rows;
    uint32_t first = 0; // row of the first light
};
inline Lights sorted(const parametric::FarLights& far) {
    using namespace land_math;
    std::vector<std::vector<uint32_t>> in(cells * cells);
    for (uint32_t i = 0; i < far.lights.size(); ++i) {
        const Vec d = far.lights[i].toward;
        const Vec u = unit(cross(d, std::abs(d[1]) < .9 ? Vec{0, 1, 0} : Vec{1, 0, 0})), v = cross(d, u);
        std::vector<uint32_t> near{cellOf(d, cells)};
        for (int k = 0; k < 32; ++k) {
            const double a = beside * std::cos(k * pi / 16), b = beside * std::sin(k * pi / 16);
            near.push_back(cellOf({d[0] + a * u[0] + b * v[0], d[1] + a * u[1] + b * v[1], d[2] + a * u[2] + b * v[2]}, cells));
        }
        std::sort(near.begin(), near.end());
        near.erase(std::unique(near.begin(), near.end()), near.end());
        for (uint32_t c : near) in[c].push_back(i);
    }
    Lights out;
    out.first = (cells * cells + 1 + 3) / 4;
    out.rows.resize(out.first);
    uint32_t count = 0;
    for (uint32_t c = 0; c < in.size(); ++c) {
        out.rows[c / 4][c % 4] = count;
        for (uint32_t i : in[c]) {
            const auto& l = far.lights[i];
            // A flat white thing in a light of 1 shines with .85, and its light over
            // all angles is pi times that. 30,000 lux are 1, as for lamp_tree::lux.
            const float bright = .2126f * l.color[0] + .7152f * l.color[1] + .0722f * l.color[2];
            const double light = .85 * pi / 30000 * l.lux / bright;
            out.rows.push_back(rowOf(float(l.toward[0]), float(l.toward[1]), float(l.toward[2]), 0));
            out.rows.push_back(rowOf(float(light * l.color[0]), float(light * l.color[1]), float(light * l.color[2]), 0));
            ++count;
        }
    }
    out.rows[cells * cells / 4][cells * cells % 4] = count;
    return out;
}

// ---- Rings

// Sums from the inner edge outward, so that the mean between any two places is
// the difference of two of them. `at` gives red, green and blue in linear light
// and what the ring hides, for a share of the way from the inner edge.
template <class At> std::vector<Row> sumsOf(const At& at) {
    std::vector<Row> out{rowOf(0, 0, 0, 0)};
    double sum[4]{};
    for (int i = 0; i < rows; ++i) {
        const std::array<float, 4> v = at((i + .5) / rows);
        for (int k = 0; k < 3; ++k) sum[k] += double(v[k]) * v[3];
        sum[3] += v[3];
        out.push_back(rowOf(float(sum[0]), float(sum[1]), float(sum[2]), float(sum[3])));
    }
    return out;
}
} // namespace distant
