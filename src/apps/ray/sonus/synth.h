#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace sonus {
struct Input {
    float right = 0, up = 0, forward = 0; // observer velocity relative to air, m/s in camera axes
    float air = 0, liquid = 0;             // local strengths, 0..1
    float hardness = .22f; // 0 = soft splash, 1 = hard tick
};

// A stereo impression of air and drops at the observer. The speed response,
// resonances and arrival rates are sound design, not measured acoustics.
// One synth per stream. No device, allocation or frame clock required.
class Synth {
  public:
    static constexpr int rate = 48000;

    void render(float* stereo, int frames, Input input) {
        const auto clean = [](float x) { return std::isfinite(x) ? std::clamp(x, -1000.f, 1000.f) : 0.f; };
        const float x = clean(input.right), y = clean(input.up), z = clean(input.forward);
        const float speed = std::sqrt(x*x + y*y + z*z);
        const float motion = speed / (speed + 38);
        const float pressure = motion * std::clamp(clean(input.air), 0.f, 1.f);
        const float encounter = motion * std::clamp(clean(input.liquid), 0.f, 1.f);
        const float hardness = std::clamp(clean(input.hardness), 0.f, 1.f);
        const float pan = x / (1 + speed);
        for (int i = 0; i < frames; ++i) {
            wind += .00032f * (pressure - wind);
            wet += .00065f * (encounter - wet);
            side += .00045f * (pan - side);
            if (wind < 1.e-10f && !pressure) wind = 0;
            if (wet < 1.e-10f && !encounter) wet = 0;
            if (std::abs(side) < 1.e-10f && !pan) side = 0;
            // A common rumble under the finer, less correlated rush at each ear.
            const float noise = random() - .5f;
            low += .035f * (noise - low);
            bass += .010f * (low - bass);
            gust += .0006f * (noise - gust);
            const float level = wind * (.63f + 9.f * gust);
            float left = level * (low - bass + airy(airL)) * (1 - .37f * side);
            float right = level * (low - bass + airy(airR)) * (1 + .37f * side);

            // Independent arrivals in audio time. Each strike has a short
            // noisy contact and one high, quickly damped mode of the screen.
            if (random() < wet * (42 + 50 * wet) / rate && wet > .00001f) strike(hardness);
            for (auto& drop : drops) {
                if (drop.life <= 0) continue;
                const float tap = drop.sample(random() - .5f);
                left += tap * (1 - drop.pan);
                right += tap * (1 + drop.pan);
            }
            *stereo++ = std::clamp(left, -.9f, .9f);
            *stereo++ = std::clamp(right, -.9f, .9f);
        }
    }

  private:
    uint32_t seed = 0xbeb17a31;
    float random() {
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        return float(seed >> 8) / 16777216.f;
    }

    float wind = 0, wet = 0, side = 0;
    float low = 0, bass = 0, gust = 0, airL = 0, airR = 0;
    float airy(float& band) {
        band += (.09f + .21f * wind) * (random() - .5f - band);
        return (.16f + .28f * wind) * band;
    }

    struct Mode {
        float current = 0, last = 0, turn = 0, decay = 0;
        void set(float hz, float loss, float amplitude) {
            const float angle = 6.2831853f * hz / rate;
            current = amplitude * std::sin(angle);
            last = 0;
            turn = 2 * std::cos(angle) * loss;
            decay = loss * loss;
        }
        float sample() {
            const float out = current;
            current = turn * current - decay * last;
            last = out;
            return out;
        }
    };
    struct Drop {
        Mode tick;
        float pan, crack, spray, release, in1, in2, out1, out2, hp1, hp2;
        int life = 0;
        float sample(float noise) {
            --life;
            // Broad band-pass around 7 kHz. A brief crack rides over a
            // finer spray. Soft drops spread the same energy over more time.
            const float fizz = .286f * (noise - in2) + .869f * out1 - .428f * out2;
            in2 = in1;
            in1 = noise;
            out2 = out1;
            out1 = fizz;
            crack *= .935f;
            spray *= release;
            // Keep the impacts above the rumble with a 2.4 kHz high-pass.
            const float tap = tick.sample() + (spray + crack) * fizz;
            const float high = .8005924f * tap + hp1;
            hp1 = -1.6011848f * tap + 1.5610181f * high + hp2;
            hp2 = .8005924f * tap - .6413515f * high;
            return high;
        }
    };
    Drop drops[16]{};
    unsigned next = 0;
    void strike(float hardness) {
        auto& d = drops[next++ % 16];
        const float size = random();
        const float gain = (.019f + .103f * size * size) * (.8f + .75f * wet);
        d.life = rate / 10;
        d.pan = .95f * (random() - .5f) + .18f * side;
        d.crack = (.35f + 1.70f * hardness) * gain;
        d.spray = (2.12f + .53f * hardness) * gain;
        d.release = .9968f - .0038f * hardness;
        d.in1 = d.in2 = d.out1 = d.out2 = 0;
        d.hp1 = d.hp2 = 0;
        const float tone = 2650 + 2650 * random();
        d.tick.set(tone, .979f + .009f * random(), (.11f + .39f * hardness) * gain);
    }
};
} // namespace sonus
