#pragma once

#include "distant_report.h"
#include "ray_camera.h"

namespace distant {

// One-shot handoff of a submitted view to the next scene.
// Rebuilt assets may have new paths and texture indices. Identify the data
// that was actually uploaded. Other spheres can move on the full reload.
struct FocusGain {
    parametric::Distant sphere;
    Surface picture;
    QByteArray ringDigest;
    // Distant illumination scales with this light. The apparent size and
    // position of the background disc can change on the resolved frame.
    std::array<float,6> sun; // RGB, intensity, ambient, haze
    double epoch;
    RayCamera camera;
    QSize pixels;
    float aperture, focus, stops;
    bool adapts, centered, cartesian;
    float gain = 0;
    bool preview = true;

    // A clock jump can turn a static texture under the same light. A
    // surface with moving layers or relief needs a new measurement.
    bool staticMap() const {
        return !sphere.sheet && (!sphere.rings || !ringDigest.isEmpty()) && !sphere.veil && !picture.relief &&
               picture.color && !picture.digest.isEmpty();
    }

    bool accepts(const FocusGain& previous) const {
        if (!adapts || !previous.adapts || !(previous.gain > 0 && std::isfinite(previous.gain)) ||
            sun != previous.sun || centered != previous.centered ||
            cartesian != previous.cartesian || pixels != previous.pixels || stops != previous.stops ||
            aperture != previous.aperture || focus != previous.focus ||
            !camera.frame() || !previous.camera.frame() || camera.frame()->radius != previous.camera.frame()->radius ||
            camera.distance() != previous.camera.distance() ||
            camera.filmScale != previous.camera.filmScale || camera.world() != previous.camera.world()) return false;
        // A unit vector may have gone through normalization or a quaternion
        // round trip. Scalars and the world-space eye still have exact IDs.
        const auto sameDirection = [](const auto& a, const auto& b) {
            for (int i = 0; i < 3; ++i) if (!(std::abs(a[i]-b[i]) <= 1e-9)) return false;
            return true;
        };
        const auto& a = sphere;
        const auto& b = previous.sphere;
        if (previous.preview) {
            if (epoch != previous.epoch || !(std::abs(a.turn-b.turn) <= 1e-9)) return false;
        } else if (epoch == previous.epoch || !std::isfinite(epoch) || !std::isfinite(previous.epoch) ||
                   !std::isfinite(a.turn) || !std::isfinite(b.turn) || !staticMap() || !previous.staticMap()) {
            return false;
        }
        // During a direct clock step a slowly moving orbit can shift the
        // pole and the light slightly even though the observer stays put.
        // Allow one milliradian of drift on each unit vector only for a
        // static map. Preview and observer directions stay strict.
        const auto sameOrbit = [&](const auto& x, const auto& y) {
            if (previous.preview) return sameDirection(x,y);
            return std::hypot(x[0]-y[0], x[1]-y[1], x[2]-y[2]) <= 1e-3;
        };
        if (a.name.empty() || a.name != b.name || a.at != b.at || a.radius != b.radius ||
            !(a.focus > 0) || a.focus != b.focus || a.color != b.color ||
            !sameOrbit(a.axis,b.axis) ||
            !a.light || !b.light || a.light->strength != b.light->strength ||
            !sameOrbit(a.light->toward,b.light->toward) ||
            !sameDirection(camera.worldForward(),previous.camera.worldForward()) ||
            !sameDirection(camera.worldUp(),previous.camera.worldUp())) return false;
        if (bool(a.rings) != bool(b.rings) ||
            (a.rings && (ringDigest.isEmpty() || ringDigest != previous.ringDigest ||
                         a.rings->inner != b.rings->inner || a.rings->outer != b.rings->outer))) return false;
        if (bool(a.veil) != bool(b.veil) ||
            (a.veil && (a.veil->inner != b.veil->inner || a.veil->outer != b.veil->outer ||
                        a.veil->depth != b.veil->depth || a.veil->albedo != b.veil->albedo))) return false;
        const auto& p = previous.picture;
        if (bool(a.sheet) != bool(b.sheet)) return false;
        const auto sameMap = [](const Surface::SheetMap& x, const Surface::SheetMap& y) {
            return x.texture && y.texture && !x.digest.isEmpty() && x.digest == y.digest &&
                   x.width == y.width && x.height == y.height;
        };
        if (a.sheet && (a.sheet->ratio != b.sheet->ratio || a.sheet->thickness != b.sheet->thickness || a.sheet->depth != b.sheet->depth ||
                        a.sheet->fractions != b.sheet->fractions || a.sheet->taper != b.sheet->taper ||
                        a.sheet->drift != b.sheet->drift ||
                        a.sheet->upperDrift != b.sheet->upperDrift || a.sheet->flow != b.sheet->flow ||
                        a.sheet->albedo != b.sheet->albedo || a.sheet->depth16 != b.sheet->depth16 ||
                        !sameMap(picture.sheet,p.sheet) || a.sheet->repeats != b.sheet->repeats ||
                        (a.sheet->repeats && !sameMap(picture.detail,p.detail)))) return false;
        return picture.color && p.color && !picture.digest.isEmpty() && picture.digest == p.digest &&
               picture.width == p.width && picture.height == p.height &&
               bool(picture.relief) == bool(p.relief) && picture.range == p.range;
    }
};
}
