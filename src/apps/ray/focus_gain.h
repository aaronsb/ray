#pragma once

#include "distant_report.h"
#include "ray_camera.h"

namespace distant {

// One-shot handoff from a completed focus preview to its resolved view.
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

    bool accepts(const FocusGain& previous) const {
        if (!adapts || !previous.adapts || !(previous.gain > 0 && std::isfinite(previous.gain)) ||
            epoch != previous.epoch || sun != previous.sun || centered != previous.centered ||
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
        if (a.name.empty() || a.name != b.name || a.at != b.at || a.radius != b.radius ||
            !(a.focus > 0) || a.focus != b.focus || a.color != b.color ||
            !sameDirection(a.axis,b.axis) || !(std::abs(a.turn-b.turn) <= 1e-9) ||
            !a.light || !b.light || a.light->strength != b.light->strength ||
            !sameDirection(a.light->toward,b.light->toward) ||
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
                        a.sheet->fractions != b.sheet->fractions || a.sheet->drift != b.sheet->drift ||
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
