#pragma once
#include "land_frame.h"
#include <algorithm>
#include <cmath>
#include <optional>

// Where the eye will be by the time that a tile asked for now can show. It goes
// on along its way over the ground and in height at its present speed. What
// the keys ask for would tell next to nothing more, since the speed follows
// them within .2 seconds. Nothing here needs a renderer.
class LookAhead {
  public:
    using Vec = land_math::Vec;
    static constexpr double least = .1, most = .6; // seconds

    // Once a frame: where the eye is and how long the last frame took. height()
    // tells how high the eye is above the ground, and is asked only when it moved.
    template <class Height> void move(const Vec& eye, double seconds, Height&& height) {
        if (!begun || eye != last) above = std::max(1., double(height()));
        const Vec step{eye[0] - last[0], eye[1] - last[1], eye[2] - last[2]};
        const double went = std::sqrt(land_math::dot(step, step));
        // A jump to another place is no movement, and neither is a long wait.
        const bool jumps = !begun || seconds <= 0 || seconds > .5 || went > 20 + above * seconds * 5;
        const double share = 1 - std::exp(-seconds / .1);
        for (int k = 0; k < 3; ++k) speed[k] = jumps ? 0 : speed[k] + (step[k] / seconds - speed[k]) * share;
        last = eye, begun = true;
        since = jumps ? 0 : since + seconds;
    }
    // Whether it has been on its way for a while. After a jump hundreds of tiles
    // wait for each other, which tells nothing about how long one takes in flight.
    bool cruises() const { return since > 1 && far(.3); }

    // The place ahead. None at rest, or when it is so close that the same tiles
    // would do. `up` leads away from the ground.
    std::optional<Vec> place(const Vec& up) const {
        if (!far(seconds)) return {};
        Vec way = speed;
        for (double& v : way) v *= seconds;
        // Nobody flies into the ground.
        const double down = -land_math::dot(way, up);
        const double share = down > .8 * above ? .8 * above / down : 1;
        return Vec{last[0] + way[0] * share, last[1] + way[1] * share, last[2] + way[2] * share};
    }

    // A tile that nobody had foreseen took this long from the first question to
    // the picture. What four of five need counts, and not the few that waited for
    // long. Tiles asked for early come last, so their time tells nothing.
    void took(double time) { seconds = std::clamp(seconds + (time > seconds ? .8 : -.2) * .02, least, most); }
    double seconds = .3;

  private:
    bool far(double time) const { return std::sqrt(land_math::dot(speed, speed)) * time >= std::max(1., .005 * above); }

    Vec last{}, speed{};
    double above = 1, since = 0; // meters, and seconds since the last jump
    bool begun = false;
};
