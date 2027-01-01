#pragma once
#include "land_frame.h"
#include "../../parametric/land/landforms.h"
#include <vector>

// Optional tail of binding 39, after both wave spectra. A depth-first
// hierarchy can skip a whole branch with one address and no shader stack.
// Splitting contiguous intervals keeps the order fixed across frame changes.
namespace current_packet {
constexpr size_t maxWords = 4 + 28 * parametric::WeatherGrid::currentLimit;
struct Segment {
    QVector3D a, b;
    float width, phase, duration, iceA, iceB;
};

inline LandFrame::Vec point(const parametric::WeatherGrid::Current::Knot& knot, double radius) {
    auto p = knot.up;
    for (auto& x : p) x *= radius + knot.level;
    return p;
}

// Intersect the observer's radial line with the same finite strips as
// currentHit in sea.glsl. Work in world doubles before the camera rebases.
// The higher of the bed and all overlapping sheets supports the arrival.
inline double surface(const parametric::WeatherGrid* grid, double radius, const LandFrame::Vec& up, double floor) {
    if (!grid) return floor;
    using namespace land_math;
    for (const auto& flow : grid->currents) {
        const double width2 = flow.halfWidth * flow.halfWidth;
        for (size_t i = 1; i < flow.knots.size(); ++i) {
            const auto a = point(flow.knots[i-1], radius);
            const auto b = point(flow.knots[i], radius);
            Vec ab{}, mid{};
            for (int k = 0; k < 3; ++k) {
                ab[k] = b[k] - a[k];
                mid[k] = a[k] + .5 * ab[k];
            }
            const double length2 = dot(ab, ab);
            if (length2 < 1.e-6) continue;
            const auto side = cross(mid, ab);
            if (dot(side, side) <= 1.e-6 * dot(mid, mid) * length2) continue;
            const auto normal = unit(cross(ab, side));
            const double down = dot(up, normal);
            if (down < .0001) continue;
            const double distance = dot(a, normal) / down;
            if (distance <= radius + floor) continue;
            Vec local{};
            for (int k = 0; k < 3; ++k) local[k] = distance * up[k] - a[k];
            const double u = std::clamp(dot(local, ab) / length2, 0., 1.);
            for (int k = 0; k < 3; ++k) local[k] -= u * ab[k];
            if (dot(local, local) <= width2) floor = distance - radius;
        }
    }
    return floor;
}

inline void append(std::vector<float>& out, const LandFrame& frame, const parametric::WeatherGrid* grid, double seconds) {
    const size_t head = out.size();
    out.resize(head+4);
    if (!grid || grid->currents.empty()) return;
    if (!grid->seaIce.empty()) std::copy_n(grid->iceReflectance.begin(),3,out.begin()+head+1);
    else std::fill_n(out.begin()+head+1,3,.62f);
    std::vector<Segment> lines;
    for (const auto& flow : grid->currents) {
        double elapsed = 0;
        auto a = point(flow.knots.front(),frame.radius);
        for (size_t i = 1; i < flow.knots.size(); ++i) {
            const auto& p = flow.knots[i-1];
            const auto& q = flow.knots[i];
            const auto b = point(q,frame.radius);
            const double length = std::hypot(b[0]-a[0], b[1]-a[1], b[2]-a[2]);
            // Travel time along the strip keeps phase continuous at bends.
            // Limit frequencies for slow pools where individual waves vanish.
            const double duration = length / std::max(.05, .5*(p.speed+q.speed));
            lines.push_back({frame.toScene(a),frame.toScene(b),float(flow.halfWidth),
                             float(std::remainder(elapsed-seconds,16.)),float(duration),float(p.ice),float(q.ice)});
            elapsed += duration;
            a = b;
        }
    }
    if (lines.empty()) return;
    auto write = [&](QVector3D v, float w) { out.insert(out.end(), {v.x(),v.y(),v.z(),w}); };
    auto offset = [&]() { return float((out.size()-head)/4); };
    auto branch = [&](auto self, size_t first, size_t last) -> void {
        const auto start = out.size();
        QVector3D lo, hi;
        for (size_t i = first; i < last; ++i) {
            const auto& s = lines[i];
            for (int k = 0; k < 3; ++k) {
                const auto l = std::min(s.a[k],s.b[k])-s.width, h = std::max(s.a[k],s.b[k])+s.width;
                lo[k] = i == first ? l : std::min(l,lo[k]);
                hi[k] = i == first ? h : std::max(h,hi[k]);
            }
        }
        write(lo,0);
        write(hi,last-first == 1 ? 1.f : 0.f);
        if (last-first == 1) {
            const auto& s = lines[first];
            write(s.a,s.width);
            write(s.b,s.phase);
            out.insert(out.end(),{s.duration,s.iceA,s.iceB,0.f});
        } else {
            const auto middle = (first+last)/2;
            self(self,first,middle);
            self(self,middle,last);
        }
        out[start+3] = offset();
    };
    branch(branch,0,lines.size());
    out[head] = offset();
}
}
