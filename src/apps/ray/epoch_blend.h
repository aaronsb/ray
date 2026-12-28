#pragma once
#include "epoch_lights.h"

// Two validated, identity-matched snapshots of one loaded surface scene.
// This is interpolation for short angular arcs, never a prediction past
// the supplied endpoint. Keep the sphere range when moving its bearing.
namespace epoch_blend {
using V = EpochSky::Vec;
inline double length(V a) { return std::hypot(a[0],a[1],a[2]); }
inline V scaled(V a, double f) { return {a[0]*f,a[1]*f,a[2]*f}; }
inline V unit(V a) { return scaled(a,1/length(a)); }
inline V cross(V a, V b) {
    return {a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0]};
}
inline V axis(const double (&v)[3]) { return {v[0],v[1],v[2]}; }
inline bool close(V a,V b) {
    // Less than five degrees. Larger arcs require another provider sample.
    return a[0]*b[0]+a[1]*b[1]+a[2]*b[2] > .996194698 * length(a)*length(b);
}
inline bool compatible(const EpochLighting& a, const EpochLighting& b) {
    if (!a.sky || !b.sky || a.sky->base != b.sky->base ||
        a.sky->spheres.size() != b.sky->spheres.size() ||
        !close(axis(a.sun.toward),axis(b.sun.toward)) ||
        bool(a.extra) != bool(b.extra) || (a.extra && !close(a.extra->toward,b.extra->toward))) return false;
    for (int k=0;k<3;++k)
        if (!close(a.sky->columns[k],b.sky->columns[k])) return false;
    for (size_t i=0;i<a.sky->spheres.size();++i) {
        const auto& x = a.sky->spheres[i];
        const auto& y = b.sky->spheres[i];
        if (!close(x.center,y.center) || !close(x.axis,y.axis) || !close(x.light.toward,y.light.toward) ||
            bool(x.track) != bool(y.track) || std::abs(std::remainder(y.turn-x.turn,2*M_PI)) > M_PI/4)
            return false;
        if (!x.track) continue;
        const auto& p = *x.track;
        const auto& q = *y.track;
        if (p.center != q.center && !close(p.center,q.center)) return false;
        if (!close(p.u,q.u) || !close(p.v,q.v)) return false;
        // A near-collinear pair can go through a zero-area guide.
        if (length(cross(unit(p.u),unit(p.v))) < .2 ||
            length(cross(unit(q.u),unit(q.v))) < .2) return false;
    }
    return true;
}

// Evaluate from the original endpoints each frame to avoid accumulating drift.
inline EpochLighting between(const EpochLighting& a, const EpochLighting& b, double t) {
    if (t <= 0) return a;
    if (t >= 1) return b;
    const auto mix = [t](double x,double y) { return x+(y-x)*t; };
    const auto vector = [&](V x,V y) -> V { return {mix(x[0],y[0]),mix(x[1],y[1]),mix(x[2],y[2])}; };
    const auto direction = [&](V x,V y) { return unit(vector(x,y)); };
    const auto radial = [&](V x,V y) {
        if (x == y) return x; // including the fixed origin
        return scaled(direction(unit(x),unit(y)),mix(length(x),length(y)));
    };
    const auto source = [&](auto& out,const auto& x,const auto& y) {
        out.r = mix(x.r,y.r); out.g = mix(x.g,y.g); out.b = mix(x.b,y.b);
        out.intensity = mix(x.intensity,y.intensity);
    };
    EpochLighting out = a;
    const auto sun = direction(axis(a.sun.toward),axis(b.sun.toward));
    std::copy(sun.begin(),sun.end(),out.sun.toward);
    source(out.sun,a.sun,b.sun);
    out.sun.ambient = mix(a.sun.ambient,b.sun.ambient);
    out.sun.angularRadius = mix(a.sun.angularRadius,b.sun.angularRadius);
    if (out.extra) {
        out.extra->toward = direction(a.extra->toward,b.extra->toward);
        source(out.extra->local,a.extra->local,b.extra->local);
    }
    auto& cols = out.sky->columns;
    cols[0] = direction(a.sky->columns[0],b.sky->columns[0]);
    cols[2] = unit(cross(cols[0],vector(a.sky->columns[1],b.sky->columns[1])));
    cols[1] = cross(cols[2],cols[0]);
    for (size_t i=0;i<out.sky->spheres.size();++i) {
        auto& s = out.sky->spheres[i];
        const auto& x = a.sky->spheres[i];
        const auto& y = b.sky->spheres[i];
        s.center = radial(x.center,y.center);
        s.axis = direction(x.axis,y.axis);
        s.turn = x.turn+t*std::remainder(y.turn-x.turn,2*M_PI);
        s.light.toward = direction(x.light.toward,y.light.toward);
        s.light.strength = mix(x.light.strength,y.light.strength);
        if (s.track) {
            s.track->center = radial(x.track->center,y.track->center);
            s.track->u = radial(x.track->u,y.track->u);
            s.track->v = radial(x.track->v,y.track->v);
        }
    }
    return out;
}
} // namespace epoch_blend
