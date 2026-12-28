#pragma once
#include "distant.h"
#include "picture_text.h"
#include <cstdio>

// Window-only ink. The provider supplies coordinates and paths. This pass
// only knows the live lens, the local frame and the supplied geometry.
namespace guides {
using namespace land_math;
using Ball = parametric::Distant;
struct Item {
    float x, y, a, b;
    uint32_t color, low, high, scale;
};
static_assert(sizeof(Item) == 32);
constexpr size_t limit = 16384;
enum Ink : uint32_t { Faint, White, Accent, Path };
struct Point { double x, y; };
struct Canvas {
    std::vector<Item> items;
    int scale;
    struct Target { size_t index; Point center; double radius, left, right, y; };
    std::vector<Target> targets{};
    std::optional<size_t> selected{};
    std::optional<size_t> hit(Point p) const {
        for (const auto& t : targets)
            if (p.x >= t.left-3*scale && p.x <= t.right+3*scale && p.y >= t.y-3*scale && p.y <= t.y+12*scale)
                return t.index;
        const Target* best = nullptr;
        for (const auto& t : targets)
            if (std::max(std::abs(p.x-t.center.x),std::abs(p.y-t.center.y)) <= t.radius &&
                (!best || t.radius < best->radius)) best = &t;
        return best ? std::optional<size_t>(best->index) : std::nullopt;
    }
    void stroke(Point p, Point q, Ink color) {
        if (items.size() < limit) items.push_back({float(p.x), float(p.y), float(q.x), float(q.y), color, 0, 0, 0});
    }
    void text(Point p, const std::string& label, Ink color) {
        float x = float(std::round(p.x)), y = float(std::round(p.y));
        for (char c : label) {
            uint64_t bits = 0;
            for (int i = 0; i < picture_text::glyphRows; ++i)
                bits |= uint64_t(picture_text::glyphRow(c, i)) << (5*i);
            if (bits && items.size() < limit)
                items.push_back({x,y,x+5*scale,y+9*scale,color,uint32_t(bits),uint32_t(bits>>32),uint32_t(scale)});
            x += 6*scale;
        }
    }
};
inline std::string distance(double metres) {
    char label[48];
    const double by = metres >= 1e9 ? 1e9 : metres >= 1000 ? 1000 : metres < 1 ? .01 : 1;
    const double n = metres/by;
    std::snprintf(label, sizeof(label), "%.*f %s", n < 10 ? 2 : n < 100 ? 1 : 0, n,
                  by == 1e9 ? "Gm" : by == 1000 ? "km" : by == 1 ? "m" : "cm");
    return label;
}
struct View {
    Vec eye, forward, top;
    double w, h, focal, target;
    bool surface;
    double panelWidth = 0, panelHeight = 0;
    double referenceRadius = parametric::Planet::radius;
    Vec right() const { return cross(forward, top); }
    double depth(const Vec& p) const { return dot(p, forward); }
    Point project(const Vec& p) const {
        const double magnify = focal/depth(p);
        return {w*.5 + magnify*dot(p, right()), h*.5 - magnify*dot(p, top)};
    }
};
inline Vec delta(Vec a, const Vec& b) {
    for (int i = 0; i < 3; ++i) a[i] -= b[i];
    return a;
}
// Use an actual ray against a sphere to avoid writing through the far side.
inline bool behind(const Vec& ray, const Vec& center, double radius) {
    const double sq = dot(ray,ray);
    if (sq <= 0) return false;
    const double t = std::clamp(dot(ray,center)/sq, 0., 1.);
    if (t == 0) return false;
    Vec d{};
    for (int i = 0; i < 3; ++i) d[i] = center[i] - ray[i]*t;
    return dot(d,d) < radius*radius;
}
inline void compass(Canvas& c, const View& v, const Ball* focus) {
    const double s = c.scale;
    Point center{v.w-53*s, v.h-55*s};
    auto axis = [&](const Vec& dir, const char* name, Ink tone) {
        const double dx = dot(dir,v.right()), dy = -dot(dir,v.top);
        if (std::hypot(dx,dy) < .28) return;
        const Ink color = dot(dir,v.forward) > .02 ? Faint : tone;
        c.stroke(center, {center.x+26*s*dx,center.y+26*s*dy}, color);
        c.text({center.x+s*(36*dx-3),center.y+s*(36*dy-4)},name,color);
    };
    std::string measure;
    if (focus) {
        const Vec ray = delta(focus->at,v.eye);
        const double depth = v.depth(ray);
        if (depth > focus->radius) measure = distance(v.w/v.focal*depth*focus->focus) + " across at " + focus->name.substr(0,16);
        axis(focus->axis,"N",White);
        if (focus->light) axis(focus->light->toward,"*",Accent);
    } else if (v.surface && dot(v.eye,v.eye) > 0) {
        const Vec up = unit(v.eye), side = cross({0,1,0},up);
        if (dot(side,side) > 1e-16) {
            const Vec east = unit(side);
            axis(east,"E",White);
            axis(cross(up,east),"N",Accent);
        }
        axis(up,"U",White);
        const auto degrees = 360 / distant::pi * std::atan(.5*v.w/v.focal);
        measure = std::to_string(std::lround(degrees)) + " deg across";
    } else {
        axis({1,0,0},"X",White);
        axis({0,1,0},"Y",Accent);
        axis({0,0,1},"Z",White);
        if (v.target > 0) measure = distance(v.w/v.focal*v.target) + " across at target";
    }
    const auto x = center.x-(49+6*double(measure.size()))*s;
    if (x > 8) c.text({x,v.h-23*s},measure,White);
}

// Clip in homogeneous coordinates. Dividing first loses the visible end of
// a segment that crosses the eye plane and can produce unbounded strokes.
struct Projected { double x, y, w; };
inline void segment(Canvas& c, const View& v, Projected a, Projected b, Ink color = Path) {
    double lo = 0, hi = 1;
    const auto inside = [&](double start, double end) {
        if (start >= 0 && end >= 0) return true;
        if (start < 0 && end < 0) return false;
        const double t = start / (start-end);
        if (start < 0) lo = std::max(lo,t);
        else hi = std::min(hi,t);
        return lo < hi;
    };
    if (!inside(a.x,b.x) || !inside(v.w*a.w-a.x,v.w*b.w-b.x) ||
        !inside(a.y,b.y) || !inside(v.h*a.w-a.y,v.h*b.w-b.y)) return;
    const auto at = [&](double t) {
        return Projected{a.x*(1-t)+b.x*t, a.y*(1-t)+b.y*t, a.w*(1-t)+b.w*t};
    };
    const auto p = at(lo), q = at(hi);
    if (p.w <= 0 || q.w <= 0) return;
    const auto pixel = [&](Projected pt) {
        return Point{std::clamp(pt.x/pt.w,0.,v.w),std::clamp(pt.y/pt.w,0.,v.h)};
    };
    c.stroke(pixel(p),pixel(q),color);
}
inline void track(Canvas& c, const View& v, const Ball::Track& path, const Vec& center, double radius) {
    const Vec origin = delta(path.center,v.eye);
    std::optional<Projected> prev;
    constexpr int steps = 256;
    for (int n = 0; n <= steps; ++n) {
        const double angle = n*2*distant::pi/steps;
        Vec p = origin;
        for (int i = 0; i < 3; ++i) p[i] += path.u[i]*std::cos(angle) + path.v[i]*std::sin(angle);
        if (radius && behind(p,center,radius)) { prev.reset(); continue; }
        const double w = v.depth(p);
        const Projected q{v.w*.5*w + v.focal*dot(p,v.right()), v.h*.5*w - v.focal*dot(p,v.top), w};
        if (prev) segment(c,v,*prev,q);
        prev = q;
    }
}
inline const Ball* reference(const std::vector<Ball>& bodies) {
    for (const auto& b : bodies) if (b.focus > 0) return &b;
    return nullptr;
}
inline double extent(const Ball::Track& t) {
    // Semimajor axis, including rotated or non-orthogonal parameterizations.
    const double a = dot(t.u,t.u), b = dot(t.v,t.v);
    return std::sqrt(.5*(a+b+std::hypot(a-b,2*dot(t.u,t.v))));
}
// Test the same bounded list as the far pass. Perpendicular distance
// avoids subtracting two squared astronomical ranges for a small moon.
inline std::optional<size_t> pick(const Vec& eye, const Vec& ray, const std::vector<Ball>& bodies,
                                  const std::vector<size_t>& visible, double ground) {
    const auto first = [&](const Vec& center, double radius) {
        const auto to = delta(center, eye);
        const double t = dot(to,ray);
        const auto off = cross(to,ray);
        const double disc = radius*radius - dot(off,off);
        return t > 0 && disc >= 0 ? t-std::sqrt(disc) : 1e300;
    };
    double nearest = ground ? first({},ground) : 1e300;
    std::optional<size_t> result;
    for (auto i : visible) {
        const auto depth = first(bodies[i].at,bodies[i].radius);
        if (depth < nearest) nearest = depth, result = i;
    }
    return result;
}
inline void draw(Canvas& c, const View& v, const std::vector<Ball>& bodies,
                 const std::vector<size_t>& visible, bool detail) {
    c.targets.clear();
    if (v.w < 240 || v.h < 180) return;
    const Ball* focus = reference(bodies);
    compass(c,v,focus);
    if (!detail && !c.selected) return;
    const Vec center = delta(focus ? focus->at : Vec{},v.eye);
    const double radius = focus ? focus->radius : v.surface ? v.referenceRadius : 0;
    int tracks = 0;
    for (const auto i : visible) {
        const auto& b = bodies[i];
        if (!detail || !b.track || tracks >= 12) continue;
        // In a close-up a distant orbit can look like a stray straight line.
        // Keep its context by requiring the corresponding object in frame.
        const auto ray = delta(b.at,v.eye);
        if (v.depth(ray) <= b.radius || (radius && behind(ray,center,radius))) continue;
        if (v.focal*extent(*b.track) > v.w*v.depth(ray)) continue;
        const auto p = v.project(ray);
        if (p.x < 0 || p.x >= v.w || p.y < 0 || p.y >= v.h) continue;
        track(c,v,*b.track,center,radius);
        ++tracks;
    }
    struct Label { double left, right, y; };
    std::vector<Label> taken;
    const double s = c.scale;
    auto mark = [&](const Ball& b) {
        const auto ray = delta(b.at,v.eye);
        const auto z = v.depth(ray);
        if (z <= b.radius || (&b != focus && radius && behind(ray,center,radius))) return;
        const auto p = v.project(ray);
        if (p.x < 0 || p.x >= v.w || p.y < 0 || p.y >= v.h) return;
        const auto pixels = v.focal*b.radius/std::sqrt(z*z-b.radius*b.radius);
        if (&b != focus && !b.track && pixels < .6) return;
        const auto r = std::max(8*s, pixels+5*s);
        if (r > .49*v.h) return;
        const auto label = b.name.substr(0,18);
        // Never leave a clickable target for marks that cannot be drawn.
        if (v.w < 6*s*label.size()+6. || c.items.size()+8+label.size() > limit) return;
        const auto x = std::clamp(p.x-3*s*label.size(), 3., v.w-6*s*label.size()-3.);
        const auto right = x + 6*s*label.size();
        const auto free = [&](double y) {
            if (y < 3 || y+12*s >= v.h || (right > v.w-108*s && y > v.h-112*s)) return false;
            if (y > v.h-38*s && right > v.w-320*s) return false;
            if (y < v.panelHeight && right > v.w-v.panelWidth) return false;
            for (const auto& t : taken)
                if (right+5*s > t.left && x < t.right+5*s && std::abs(y-t.y)<14*s) return false;
            return true;
        };
        double y = p.y-r-15*s;
        if (!free(y)) y = p.y+r+6*s;
        if (!free(y)) return;
        taken.push_back({x,right,y});
        const auto index = size_t(&b-bodies.data());
        c.targets.push_back({index,p,r,x,right,y});
        const auto color = (c.selected ? c.selected == index : &b == focus) ? Accent : White;
        for (int i : {-1,1}) for (int j : {-1,1}) {
            const Point at{p.x+i*r,p.y+j*r};
            c.stroke(at,{at.x-5*s*i,at.y},color);
            c.stroke(at,{at.x,at.y-5*s*j},color);
        }
        c.text({x,y},label,color);
    };
    if (!detail) {
        for (const auto i : visible) if (c.selected == i) mark(bodies[i]);
        return;
    }
    for (const auto i : visible) if (&bodies[i] == focus) mark(*focus);
    for (const auto i : visible) if (&bodies[i] != focus && taken.size()<12) mark(bodies[i]);
}
} // namespace guides
