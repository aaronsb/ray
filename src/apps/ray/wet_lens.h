#pragma once
#include <algorithm>
#include <cmath>

// Two staggered sheets of beads in units of picture height. Positive y
// points down. The shader samples a fixed grid through the inverse motion.
struct WetLens {
    struct Layer {
        float age = 0, y = 0, spread = 1;
    } layers[2]{{}, {2}};
    float wetness = 0;

    void advance(float dt, float contact, float speed, float (&flow)[2][4]) {
        wetness += (contact-wetness)*(-std::expm1(-dt*(contact>wetness ? 5.f : .56f)));
        if (wetness < .001f) return; // The push starts clear each frame.

        // Drain at rest, then switch smoothly to expansion about the centre.
        // Speed is travel in metres per second, independent of gaze and wind.
        const float t = std::clamp((speed-.5f)/1.5f,0.f,1.f);
        const float radial = t*t*(3.f-2.f*t);
        const float rate = radial*.28f*speed/(8.f+speed);
        // Renew faster during flight so that expansion never hits a hard
        // stop. Even at the limiting rate a sheet expands by less than 1.84x.
        const float clock = 1.f+3.f*rate;
        for (int i = 0; i < 2; ++i) {
            auto& layer = layers[i];
            layer.age += dt*clock;
            if (layer.age >= 4.f) layer = {layer.age-4.f};
            const float step = std::min(dt,layer.age/clock)*(i ? .7f : 1.f);
            const float factor = std::exp(rate*step);
            layer.spread *= factor;
            // Expand prior drainage too, keeping the centre fixed on a
            // fast start even when beads have already slid down the glass.
            layer.y = layer.y*factor + step*.035f*(1.f-radial);
            flow[i][0] = radial;
            flow[i][1] = layer.y;
            flow[i][2] = (i ? 15.f : 9.f)/layer.spread;
            flow[i][3] = wetness*std::min({1.f,layer.age*2.f,(4.f-layer.age)*2.f});
        }
    }
};
