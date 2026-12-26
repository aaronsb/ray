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
            room.step(gpu.draw(.8f * room.now, noise(i)), refresh, jump && !i, moving ? 0 : i + 1);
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
            Gpu gpu{20.f, 4.f, sinks};
            check(run(room, gpu, 600, true).last == 2 * million, "half is the least");
            check(run(room, gpu, 600, false).last == 2 * million, "also at rest");
        }
    }
    { // A GPU wakes up: four frames at a low clock are no reason to give up detail.
        SplatRoom room{4 * million, 4 * million, 6};
        for (int i = 0; i < 4; ++i) room.step(11, refresh, false, 0);
        for (int i = 0; i < 100; ++i) room.step(6, refresh, false, 0);
        check(room.now == 4 * million, "a few slow frames change nothing");
    }
    { // The desktop or another program takes the GPU for some frames, again and again.
        SplatRoom room{4 * million, 4 * million, 7};
        const float late[] = {22, 20, 14, 15, 8, 6, 6, 6, 6, 6, 11, 14, 14, 16, 12, 14};
        for (int i = 0; i < 2000; ++i) room.step(i % 60 < 16 ? late[i % 60] : 7, refresh, false, 0);
        check(room.now == 4 * million, "nor do those that another program slows down");
    }
    { // The same in a large window, where an eye that stays takes longer than a refresh for each frame.
        SplatRoom room{4 * million, 4 * million, 11};
        const float late[] = {22, 20, 19, 24, 12, 21, 20};
        int changes = 0;
        for (int i = 0; i < 3000; ++i) changes += room.step(i % 60 < 7 ? late[i % 60] : 11, refresh, false, i + 100);
        check(!changes, "nor in a view that takes 11 ms at rest");
    }
    { // There too the GPU may have rested when a turn begins.
        SplatRoom room{4 * million, 4 * million, 11};
        for (int i = 0; i < 600; ++i) room.step(11, refresh, false, i + 100);
        for (int i = 0; i < 4; ++i) room.step(22, refresh, false, i + 700);
        check(room.now == 4 * million, "nor when its GPU wakes up");
    }
    { // Times of the old view say nothing about the new one.
        SplatRoom room{4 * million};
        room.step(1, refresh, true, 0);
        for (int i = 0; i < 5; ++i) check(!room.step(1, refresh, false, 0), "waits for the first time of the new view");
    }
    { // Without times a moving view keeps to half, as nothing is known.
        SplatRoom room{4 * million};
        for (int i = 0; i < 200; ++i) room.step(0, refresh, false, 0);
        check(room.now == 2 * million, "no time, no growth while moving");
        for (int i = 0; i < 200; ++i) room.step(0, refresh, false, i);
        check(room.now == 4 * million, "but at rest");
    }
    { // An eye at rest, while the clock of the GPU changes the time of the same work.
        SplatRoom room{4 * million};
        int standing = 0;
        const auto rest = [&](int frames, auto ms) {
            int changes = 0;
            for (int i = 0; i < frames; ++i) changes += room.step(ms(i), refresh, false, ++standing);
            return changes;
        };
        const auto between = [](int i) { return 16.5f + std::sin(i * .05f); };
        rest(400, [](int i) { return i / 37 % 2 ? 9.f : 14.f; });
        check(room.now == 4 * million, "a view that takes 9 to 14 ms gets all detail");
        check(!rest(2000, between), "from 15.5 to 17.5 ms nothing changes");
        rest(300, [](int) { return 22.f; });
        check(room.now == 2 * million, "at 22 ms it gives detail up");
        check(!rest(2000, between), "nor does it come back from 15.5 to 17.5 ms");
    }
    return bad != 0;
}
