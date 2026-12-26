// What stays of a red ball in the history of a picture, on a box that moves too
// and in its own shadow. The rule is the one of shaders/smooth.comp.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <vector>

namespace shader {
using uint = unsigned;
float min(float a, float b) { return std::min(a, b); }
float round(float x) { return std::round(x); }
float floor(float x) { return std::floor(x); }
float fract(float x) { return x - std::floor(x); }
#include "../shaders/includes/body_history.glsl"
} // namespace shader

namespace {
struct Pixel {
    float r, g, b, a;
};
constexpr int width = 120, height = 60, radius = 12;
constexpr unsigned ball = 7, box = 38;
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) printf("FAILED: %s\n", what), ++failures;
}

// A ball crosses the picture. How much too red, of 255, the pixels are that it
// has left. `lens` is for a view through an open lens, where all bodies are 1.
float left(bool boxFirst, bool withBox, bool lens, int speed) {
    std::vector<Pixel> last(width * height, {0, 0, 0, 1}), next = last, now = last;
    std::mt19937 random(1);
    std::uniform_real_distribution<float> grain(-.02f, .02f);
    const Pixel dark{.4f, .5f, .3f, .5f}, wood{.75f, .58f, .40f, 0};
    float worst = 0;
    for (int f = 0; f < 60 + (width + 2 * radius) / speed; ++f) {
        // Either it comes from the side, or it is there before the box.
        const int middle = boxFirst ? -radius - 5 + std::max(0, f - 20) * speed : 40 + std::max(0, f - 25) * speed;
        const bool boxed = withBox && (boxFirst || f >= 12);
        const auto covers = [&](int x, int y) { return (x - middle) * (x - middle) + (y - 30) * (y - 30) < radius * radius; };
        const auto mark = [&](unsigned body) { return float(lens ? 1 : body) / 255; };
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x) {
                const float e = grain(random);
                Pixel p = dark;
                if (covers(x, y)) p = {.88f, .28f, .23f, mark(ball)};
                else if (boxed && x > 20 && x < 100 && y > 8 && y < 52) p = wood, p.a = mark(box);
                now[y * width + x] = {p.r + e, p.g + e, p.b + e, p.a};
            }
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x) {
                const Pixel& p = now[y * width + x];
                Pixel past = last[y * width + x];
                const auto bodyIn = [](float a) { return a < .45f ? unsigned(std::lround(255 * a)) : 0; };
                const unsigned here = bodyIn(p.a), shown = shader::historyBody(past.a);
                unsigned neighbor = here;
                bool near = false;
                Pixel low = p, high = p;
                for (int k = 0; k < 9; ++k) {
                    const Pixel& c = now[std::clamp(y + k / 3 - 1, 0, height - 1) * width + std::clamp(x + k % 3 - 1, 0, width - 1)];
                    low.r = std::min(low.r, c.r), low.g = std::min(low.g, c.g), high.r = std::max(high.r, c.r), high.g = std::max(high.g, c.g);
                    const unsigned body = bodyIn(c.a);
                    if (body == shown || body == 1) near = true;
                    if (!neighbor) neighbor = body;
                }
                past.r = std::clamp(past.r, low.r, high.r), past.g = std::clamp(past.g, low.g, high.g);
                const float a = shader::bodyHistory(past.a, 16, here, neighbor, near), share = 1 / shader::historyFrames(a);
                const Pixel made{past.r + (p.r - past.r) * share, past.g + (p.g - past.g) * share, 0, a};
                next[y * width + x] = made;
                const bool onBox = boxed && x > 20 && x < 100 && y > 8 && y < 52;
                const Pixel& own = onBox ? wood : dark;
                bool beside = false;
                for (int k = 0; k < 9; ++k) beside |= covers(x + k % 3 - 1, y + k / 3 - 1);
                // On the ground the edge of the ball itself is averaged, one
                // pixel wide. Behind a lens so is the one on a box.
                if (beside && (lens || !onBox)) continue;
                if (f > 25 && x < middle && !covers(x, y)) worst = std::max(worst, 255 * (made.r - made.g - (own.r - own.g)));
            }
        std::swap(last, next);
    }
    return worst;
}
} // namespace

int main() {
    // The picture holds half floats, with 11 bits for each number.
    for (int frames = 1; frames <= 4; ++frames)
        for (unsigned body = 0; body <= 100; ++body) {
            const float a = -float(frames) - float(body) / 128;
            check(shader::historyFrames(a) == float(frames) && shader::historyBody(a) == body && std::ldexp(std::round(std::ldexp(a, 8)), -8) == a, "count and body fit into the history");
        }
    check(shader::historyBody(12) == 0 && shader::historyFrames(12) == 12, "without a body it only counts");
    for (const int speed : {1, 2, 4}) {
        const float first = left(true, true, false, speed), second = left(false, true, false, speed), shadow = left(true, false, false, speed);
        printf("%d pixels a frame, too red by at most: %.0f of 255 if the box was there first, %.0f if the ball was, %.0f in the shadow. Through a lens %.0f and %.0f\n",
               speed, first, second, shadow, left(true, true, true, speed), left(true, false, true, speed));
        check(first < 8, "a ball leaves nothing on a box that it passes");
        check(second < 8, "nor on one that came later");
        check(shadow < 5, "nor in its own shadow");
    }
    if (failures) return printf("%d failed\n", failures), 1;
    printf("body history ok\n");
}
