// The rule that turns the time on the GPU into room for splats, with made-up times.
#include "../src/apps/ray/splat_room.h"

#include <cmath>
#include <cstdio>
#include <deque>
#include <functional>

constexpr float million = 1e6f, refresh = 1000 / 120.f;

// A GPU that needs so much for a frame, tells it some frames later, and lowers
// its clock when it has less to do.
struct Gpu {
    float fixed, each;   // ms at full clock, and for each million splats
    bool sinks = false;  // with less to do the clock falls, to 60 % at most
    std::deque<float> told{5, 0.f};
    float clock = 1;
    float draw(float splats, float noise = 0) {
        const float work = fixed + each * splats / million;
        if (sinks) clock += .1f * (std::fmin(1.f, std::fmax(.6f, work / (.75f * refresh))) - clock);
        told.push_back(work / clock * (1 + noise));
        const float ms = told.front();
        told.pop_front();
        return ms;
    }
};

int main() {
    int bad = 0;
    const auto check = [&](bool ok, const char* what) {
        if (!ok) printf("wrong: %s\n", what), ++bad;
    };
    const auto noise = [](int i) { return .04f * std::sin(i * 2.4f); };
    // Goes on for some frames; `moving` means that the eye goes to another place, and not that it turns.
    struct Seen { float least, most, last; int changes; };
    const auto run = [&](SplatRoom& room, Gpu& gpu, int frames, bool moving, bool jump = false) {
        Seen s{room.now, room.now, room.now, 0};
        float way = 0;
        for (int i = 0; i < frames; ++i) {
            const float before = room.now;
            room.step(gpu.draw(.8f * room.now, noise(i)), refresh, jump && !i, moving ? 0 : i + 1, 1000);
            if (const float to = room.now - before; to * way < 0 || (to && !way)) way = to, ++s.changes;
            s.least = std::fmin(s.least, room.now), s.most = std::fmax(s.most, room.now);
        }
        s.last = room.now;
        return s;
    };

    for (const bool sinks : {false, true}) {
        { // What the operator had: 6.5 ms with all detail.
            SplatRoom room{4 * million};
            Gpu gpu{4.f, .7f, sinks};
            check(run(room, gpu, 600, false).last == 4 * million, "a view at rest gets all there is");
            for (int k = 0; k < 6; ++k) {
                check(run(room, gpu, 50, true).least == 4 * million, "a walk that fits keeps every splat");
                check(run(room, gpu, 40, false).least == 4 * million, "and so does the pause after it");
            }
            check(run(room, gpu, 1, true, true).last == 2 * million, "a jump starts from half");
            check(run(room, gpu, 240, true).last > 3.6f * million, "a moving view gets its detail back when there is time");
        }
        { // Too much for a moving view.
            SplatRoom room{4 * million};
            Gpu gpu{4.f, 2.6f, sinks};
            check(run(room, gpu, 900, false).last > 3.9f * million, "an eye that stays may take 12 ms");
            const auto walk = run(room, gpu, 60, true);
            check(walk.last < 2.6f * million, "a walk that does not fit gives up detail within half a second");
            const auto on = run(room, gpu, 1200, true);
            check(on.changes <= 3 && on.most - on.least < .5f * million, "and then stays, without a swing");
        }
        { // Never fits.
            SplatRoom room{4 * million};
            Gpu gpu{40.f, 4.f, sinks};
            check(run(room, gpu, 600, true).last == 2 * million, "half is the least");
            check(run(room, gpu, 600, false).last == 2 * million, "also at rest");
        }
    }
    { // A GPU wakes up: four frames at a low clock are no reason to give up detail.
        SplatRoom room{4 * million, 4 * million, 6};
        for (int i = 0; i < 4; ++i) room.step(11, refresh, false, 0, 1000);
        for (int i = 0; i < 100; ++i) room.step(6, refresh, false, 0, 1000);
        check(room.now == 4 * million, "a few slow frames change nothing");
    }
    { // The desktop or another program takes the GPU for some frames, again and again.
        SplatRoom room{4 * million, 4 * million, 7};
        const float late[] = {22, 20, 14, 15, 8, 6, 6, 6, 6, 6, 11, 14, 14, 16, 12, 14};
        for (int i = 0; i < 2000; ++i) room.step(i % 60 < 16 ? late[i % 60] : 7, refresh, false, 0, 1000);
        check(room.now == 4 * million, "nor do those that another program slows down");
    }
    { // The same in a large window, where an eye that stays takes longer than a refresh for each frame.
        SplatRoom room{4 * million, 4 * million, 11};
        const float late[] = {22, 20, 19, 24, 12, 21, 20};
        int changes = 0;
        for (int i = 0; i < 3000; ++i) changes += room.step(i % 60 < 7 ? late[i % 60] : 11, refresh, false, i + 100, 1000);
        check(!changes, "nor in a view that takes 11 ms at rest");
    }
    { // There too the GPU may have rested when a turn begins.
        SplatRoom room{4 * million, 4 * million, 11};
        for (int i = 0; i < 600; ++i) room.step(11, refresh, false, i + 100, 1000);
        for (int i = 0; i < 4; ++i) room.step(22, refresh, false, i + 700, i);
        check(room.now == 4 * million, "nor when its GPU wakes up");
    }
    { // Times of the old view say nothing about the new one.
        SplatRoom room{4 * million};
        room.step(1, refresh, true, 0, 1000);
        for (int i = 0; i < 5; ++i) check(!room.step(1, refresh, false, 0, 1000), "waits for the first time of the new view");
    }
    { // Without times a moving view keeps to half, as nothing is known.
        SplatRoom room{4 * million};
        for (int i = 0; i < 200; ++i) room.step(0, refresh, false, 0, 1000);
        check(room.now == 2 * million, "no time, no growth while moving");
        for (int i = 0; i < 200; ++i) room.step(0, refresh, false, i, 1000);
        check(room.now == 4 * million, "but at rest");
    }
    { // A forest at rest, on a GPU whose clock is low.
        SplatRoom room{4 * million};
        int standing = 0;
        const auto rest = [&](int frames, auto ms) {
            int changes = 0;
            for (int i = 0; i < frames; ++i) changes += room.step(ms(i), refresh, false, ++standing, 1000);
            return changes;
        };
        rest(300, [](int) { return 22.f; });
        check(room.now == 4 * million, "a view that takes 22 ms gets all detail at rest");
        check(!rest(2000, [](int i) { return 30 + std::sin(i * .05f); }), "from 29 to 31 ms nothing changes");
        rest(300, [](int) { return 40.f; });
        check(room.now == 2 * million, "at 40 ms it gives detail up");
        check(!rest(2000, [](int i) { return 30 + std::sin(i * .05f); }), "nor does it come back from 29 to 31 ms");
        rest(300, [](int) { return 22.f; });
        // Small turns, with a rest of half a second after each. The clock rises and falls meanwhile.
        const auto clock = [](int i) { return i / 37 % 2 ? 14.f : 22.f; };
        int changes = 0, at = 0;
        for (int k = 0; k < 6; ++k)
            for (int i = 0; i < 85; ++i) changes += room.step(clock(at++), refresh, false, ++standing, std::max(0, i - 24));
        check(room.now == 4 * million && !changes, "six small turns keep all of it, whatever the clock does");
    }
    { // A turn takes what the view has, but asks for no more than a moving one.
        SplatRoom room{4 * million};
        for (int i = 0; i < 300; ++i) room.step(14, refresh, false, i + 100, 0);
        check(room.now == 2 * million, "a turn at 14 ms gets no finer");
        for (int i = 0; i < 300; ++i) room.step(6, refresh, false, i + 400, 0);
        check(room.now == 4 * million, "one at 6 ms does");
    }
    { // A view that would take 34 ms with all detail. Its time follows the splats.
        for (const bool sinks : {false, true}) {
            SplatRoom room{4 * million};
            Gpu gpu{10.f, 7.5f, sinks};
            run(room, gpu, 1000, false);
            const auto on = run(room, gpu, 3000, false);
            check(on.changes <= 1 && on.last > 2.5f * million, "between the limits it comes to rest");
        }
    }
    return bad != 0;
}
