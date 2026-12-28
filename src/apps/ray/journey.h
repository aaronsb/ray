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
    double radius, halfView;
    Vec origin, along;
    double arc, seconds, startOffset, endOffset, elapsed = 0;

    static double ease(double t) {
        t = std::clamp(t, 0., 1.);
        return t*t*t*(10. + t*(-15. + t*6.));
    }

    Journey(const Place& a, const Place& b, double datum = parametric::Planet::radius, double filmScale = .8)
        : start(a), finish(b), radius(datum), halfView(std::atan(.5*filmScale) / place_math::degree) {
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
        const double distance = std::hypot(arc * radius, b.height - a.height);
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
        const double distance = radius * arc;
        p.height = (1-s)*start.height + s*finish.height + .22*distance*4*s*(1-s);
        // Blend toward the tangent only when there is ground to cross.
        const double enter = ease(t/.38), leave = ease((1-t)/.38);
        const double weight = enter*leave*ease(distance/250.);
        const double turn = p.heading + startOffset + ease(t)*std::remainder(endOffset-startOffset, 360.);
        const double bearing = p.heading + (1-enter)*startOffset + (1-leave)*endOffset;
        p.heading = std::fmod((distance > 50. ? bearing : turn) + 1080., 360.);
        // When both sightlines hit the body, interpolate their offsets
        // from nadir as fractions of the visible disc. Blending absolute
        // pitches can send the camera above the limb on a small moon.
        const auto disc = [this](double height) {
            return std::asin(radius / (radius + std::max(0., height))) / place_math::degree;
        };
        const auto blend = [t](double a, double b) { return a + ease(t)*(b-a); };
        const double span = disc(p.height);
        // A near-horizon composition can also include the body below
        // the central ray. Preserve the angular gap above the limb rather
        // than magnifying it with the disc. Fade to ordinary sky motion
        // as the limb reaches the lower edge of either endpoint's view.
        const double first = disc(start.height), last = disc(finish.height);
        const double a = 90. + start.pitch, b = 90. + finish.pitch;
        const double above = std::max({0., a-first, b-last});
        const auto projected = [span](double offset, double disc) {
            return offset <= disc ? span*(offset/disc) : span + (offset-disc);
        };
        const double tracked = -90. + blend(projected(a,first),projected(b,last));
        const double sky = halfView > 0 ? ease(2.*above/halfView - 1.) : 1.;
        const double pitch = tracked + sky*(blend(start.pitch,finish.pitch) - tracked);
        const double cruise = -std::clamp(90. - span + 12., 24., 90. - std::min(1., .25*span));
        p.pitch = pitch + weight*(cruise-pitch);
        return p;
    }

    double progress() const { return std::min(1., elapsed/seconds); }
    Place advance(double dt) {
        elapsed += std::clamp(dt, 0., .1);
        return sample(progress());
    }
};
