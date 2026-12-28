#pragma once
#include "place.h"
#include <algorithm>
#include <cmath>

// A camera route on one spherical frame. The caller owns time and terrain.
// Use a tangent basis along the great circle so polar and date-line
// crossings have no discontinuity in the direction of travel.
struct Journey {
    using Vec = Place::Vec;
    Place start, finish;
    Vec origin, along;
    double arc, seconds, startOffset, endOffset, elapsed = 0;

    static double ease(double t) {
        t = std::clamp(t, 0., 1.);
        return t*t*t*(10. + t*(-15. + t*6.));
    }

    Journey(const Place& a, const Place& b) : start(a), finish(b) {
        using namespace land_math;
        origin = place_math::Axes(a).up;
        const auto end = place_math::Axes(b).up;
        const auto axis = cross(origin, end);
        const double sine = std::sqrt(dot(axis, axis));
        arc = std::atan2(sine, dot(origin, end));
        // At antipodes either direction works. Leave along the current bearing.
        along = sine < 1e-12 ? cross(origin, a.right()) : unit(cross(axis, origin));
        const auto endForward = cross(unit(cross(origin, along)), end);
        startOffset = std::remainder(a.heading - Place::of(a.body, origin, along).heading, 360.);
        endOffset = std::remainder(b.heading - Place::of(b.body, end, endForward).heading, 360.);
        const double distance = std::hypot(arc * parametric::Planet::radius, b.height - a.height);
        seconds = std::clamp(1.5 + .95 * std::log1p(distance / 500.), 2., 11.);
    }

    Place sample(double t) const {
        if (t <= 0) return start;
        if (t >= 1) return finish;
        const double s = ease((t - .06) / .88);
        const double theta = arc*s;
        Vec up, forward;
        for (int i = 0; i < 3; ++i) {
            up[i] = std::cos(theta)*origin[i] + std::sin(theta)*along[i];
            forward[i] = std::cos(theta)*along[i] - std::sin(theta)*origin[i];
        }
        Place p = Place::of(start.body, up, forward);
        const double distance = parametric::Planet::radius * arc;
        p.height = (1-s)*start.height + s*finish.height + .22*distance*4*s*(1-s);
        // Blend toward the tangent only when there is ground to cross.
        const double enter = ease(t/.38), leave = ease((1-t)/.38);
        const double weight = enter*leave*ease(distance/250.);
        const double turn = p.heading + startOffset + ease(t)*std::remainder(endOffset-startOffset, 360.);
        const double bearing = p.heading + (1-enter)*startOffset + (1-leave)*endOffset;
        p.heading = std::fmod((distance > 50. ? bearing : turn) + 1080., 360.);
        const double pitch = start.pitch + ease(t)*(finish.pitch-start.pitch);
        // The visible limb drops below the local horizontal in orbit.
        // Look into the disc while travelling, preserving both endpoint
        // attitudes and the usual low-altitude and vertical approaches.
        constexpr double radius = parametric::Planet::radius;
        const double dip = std::acos(radius / (radius + std::max(0., p.height))) / place_math::degree;
        const double cruise = -std::clamp(dip + 12., 24., 89.);
        p.pitch = pitch + weight*(cruise-pitch);
        return p;
    }

    double progress() const { return std::min(1., elapsed/seconds); }
    Place advance(double dt) {
        elapsed += std::clamp(dt, 0., .1);
        return sample(progress());
    }
};
