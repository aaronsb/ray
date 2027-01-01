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

inline void append(std::vector<float>& out, const LandFrame& frame, const parametric::WeatherGrid* grid, double seconds) {
    const size_t head = out.size();
    out.resize(head+4);
    if (!grid || grid->currents.empty()) return;
    if (!grid->seaIce.empty()) std::copy_n(grid->iceReflectance.begin(),3,out.begin()+head+1);
    else std::fill_n(out.begin()+head+1,3,.62f);
    std::vector<Segment> lines;
    for (const auto& flow : grid->currents) {
        auto point = [&](size_t i) {
            auto v = flow.knots[i].up;
            for (auto& x : v) x *= frame.radius + flow.knots[i].level;
            return v;
        };
        double elapsed = 0;
        auto a = point(0);
        for (size_t i = 1; i < flow.knots.size(); ++i) {
            const auto& p = flow.knots[i-1];
            const auto& q = flow.knots[i];
            const auto b = point(i);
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
