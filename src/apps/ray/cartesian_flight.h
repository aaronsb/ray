#pragma once
#include "journey.h"
#include "ray_camera.h"

// A world-frame camera move. The session resolves coordinates and scales.
// Sample in doubles even when the local drawing origin changes midflight.
struct CartesianFlight {
    using Vec = RayCamera::Vec;
    struct Pose {
        Vec position;
        Attitude turn;
        double focalMm;
        static std::optional<Pose> from(const Vec& at, const Vec& forward, const Vec& up, double focalMm) {
            using namespace land_math;
            const auto side = cross(forward, up);
            if (!(dot(at, at) >= 1 && dot(side, side) > 1e-18)) return {};
            const auto right = unit(side), ahead = unit(forward);
            return Pose{at, Attitude::to(right, cross(right, ahead), {-ahead[0], -ahead[1], -ahead[2]}), focalMm};
        }
        void apply(RayCamera& camera) const {
            camera.stand(*camera.frame(), position, turn({0, 0, -1}), turn({1, 0, 0}));
            camera.filmScale = float(24. / focalMm);
        }
    };
    Pose start, finish;
    double seconds, elapsed = 0;
    std::optional<Attitude> cruise;

    // The current moving frame needs a well-defined radial direction.
    static std::optional<CartesianFlight> plan(Pose a, Pose b, double duration) {
        using namespace land_math;
        CartesianFlight flight{a, b, duration, 0, {}};
        Vec delta{}, closest{};
        for (int i = 0; i < 3; ++i) delta[i] = b.position[i] - a.position[i];
        if (duration <= 0 || dot(delta, delta) < 1e-12) return flight;
        const double t = std::clamp(-dot(a.position, delta) / dot(delta, delta), 0., 1.);
        for (int i = 0; i < 3; ++i) closest[i] = a.position[i] + t * delta[i];
        if (dot(closest, closest) < 1) return {};

        // Turn to face the path, then blend into the arrival orientation.
        const auto ahead = unit(delta);
        auto top = a.turn({0, 1, 0});
        if (std::abs(dot(ahead, top)) > .999) top = cross(a.turn({1, 0, 0}), ahead);
        flight.cruise = Pose::from(a.position, ahead, top, a.focalMm)->turn;
        return flight;
    }

    static Attitude between(Attitude a, Attitude b, double t) {
        // Shortest arc, including rotations through 180 degrees.
        const auto cosine = a.x*b.x + a.y*b.y + a.z*b.z + a.w*b.w;
        const auto angle = std::acos(std::min(1., std::abs(cosine)));
        const double x = angle < 1e-6 ? 1-t : std::sin((1-t)*angle);
        const double y = (cosine < 0 ? -1 : 1) * (angle < 1e-6 ? t : std::sin(t*angle));
        return Attitude{x*a.x+y*b.x, x*a.y+y*b.y, x*a.z+y*b.z, x*a.w+y*b.w}.unit();
    }
    double progress() const { return seconds > 0 ? std::min(1., elapsed/seconds) : 1.; }
    Pose advance(double dt) {
        elapsed += std::clamp(dt, 0., .1);
        const double t = progress();
        if (t >= 1) return finish;
        const double s = Journey::ease(t);
        Pose pose = start;
        for (int i = 0; i < 3; ++i)
            pose.position[i] = start.position[i] + s*(finish.position[i]-start.position[i]);
        if (!cruise) pose.turn = between(start.turn, finish.turn, s);
        else if (t < .5) pose.turn = between(start.turn, *cruise, Journey::ease(t / .4));
        else pose.turn = between(*cruise, finish.turn, Journey::ease((t - .6) / .4));
        pose.focalMm = start.focalMm + s*(finish.focalMm-start.focalMm);
        return pose;
    }
};
