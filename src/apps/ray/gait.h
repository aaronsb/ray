#pragma once
#include <algorithm>
#include <cmath>

// How the head of somebody who walks or flies moves beside the straight way:
// a little up and down and from side to side with each step, a lean into a way
// to the side or around a corner, and a dip of the knees after a landing. At rest all of it is
// exactly 0, so that a still view stays still. Lengths are in meters.
struct Gait {
    struct Way {
        double speed = 0;     // along the ground, in meters a second
        double side = 0;      // to the right, -1 to 1
        double corner = 0;    // a look around a corner to the right, -1 to 1, as long as the key is down
        bool grounded = false, flying = false;
    };
    struct Pose { double up = 0, side = 0, lean = 0; }; // lean: to the right, in radians

    Pose step(double seconds, const Way& way) {
        const double dt = std::clamp(seconds, 0., .1);
        const auto near = [&](double& value, double to, double time) {
            value += (to - value) * (1 - std::exp(-dt / time));
            if (std::abs(value - to) < 1e-4) value = to;
        };
        // Steps get longer with the speed, and nobody makes more than about three a second.
        const bool walks = way.grounded && way.speed > .1;
        const double length = .75 + .12 * std::max(0., way.speed - 2.2);
        near(m_share, walks ? std::min(1., way.speed / 2.2) : 0, .2);
        near(m_run, walks ? std::clamp((way.speed - 2.2) / 3.3, 0., 1.) : 0, .3);
        if (m_share > 0) m_steps += dt * std::min(way.speed / length, 3.2);
        else m_steps = 0;
        near(m_lean, way.side * (way.flying ? .1 : .02), way.flying ? .35 : .2);
        near(m_corner, way.grounded ? way.corner : 0, .11);
        // The knees: a spring that comes to rest without swinging on.
        for (int k = 0; k < 8; ++k) {
            m_sink += (-140 * m_dip - 23 * m_sink) * dt / 8;
            m_dip += m_sink * dt / 8;
        }
        if (std::abs(m_dip) < 1e-4 && std::abs(m_sink) < 1e-3) m_dip = m_sink = 0;
        const double turn = pi * m_steps, sway = m_share * std::sin(turn); // one step is half of a turn, left and right
        return {-m_share * (.018 + .017 * m_run) * std::abs(std::sin(turn)) + m_dip - .05 * std::abs(m_corner),
                (.01 + .006 * m_run) * sway + .3 * m_corner, m_lean + .005 * sway + .24 * m_corner};
    }
    void land(double speed) { m_sink -= std::min(2.8, .4 * std::max(0., speed)); }
    bool still() const { return m_share == 0 && m_lean == 0 && m_corner == 0 && m_dip == 0 && m_sink == 0; }

  private:
    static constexpr double pi = 3.14159265358979323846;
    double m_steps = 0, m_share = 0, m_run = 0, m_lean = 0, m_corner = 0, m_dip = 0, m_sink = 0;
};
