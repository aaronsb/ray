#pragma once

#include <algorithm>

// How many splats a view may draw. The time that the GPU needs decides. An eye
// that stays in its place gets more of it, also while it turns: otherwise each
// small turn would change trees and clouds, for little gain in speed.
struct SplatRoom {
    float most;             // splats, no view gets more
    float now = most / 2;   // no view has to do with less than half
    float spent = 0;        // ms of recent frames, smoothed
    int over = 0;           // recent frames that took too long, less those that did not
    int waiting = 0;        // frames until times of a new view arrive

    // Shares of a refresh. Between them nothing changes. The gap is wide, since
    // a GPU with less to do lowers its clock and takes nearly as long as before.
    static constexpr float enough = .8f, tooMuch = .92f;
    // The same in ms for an eye that stays. It gets all detail, and gives it up
    // only where a turn would stutter. The clock of a GPU may fall by a third
    // while Ray runs, so a view of 14 ms can take 22 a moment later.
    static constexpr float enoughAtRest = 28, tooMuchAtRest = 32;
    // A GPU that has rested needs a few frames to raise its clock again, and one
    // that also draws the desktop is late for up to 7 frames about twice a second.
    static constexpr int patience = 16;
    // Whether an eye that turns in its place counts as one that stays. Without
    // it a large window draws coarser splats in each turn, and is faster in it.
    static constexpr bool keepsInTurn = true;
    static constexpr int late = 8; // at least as many frames as a time is old

    // The share of the room that splats have to leave unused before they get
    // finer. `sinceTurn` counts frames since an eye in its place last turned.
    // Tiles come and go in a turn, and getting finer for each would often have
    // to be taken back at once. It can wait until the view rests.
    static float finerBelow(int sinceTurn) { return sinceTurn < 60 ? .5f : .72f; }

    // `ms` is the latest time from the GPU, or 0 without one. `standing` counts
    // frames of an eye in its place, `sinceTurn` as above. Returns whether there
    // is more or less room than before.
    bool step(float ms, float refresh, bool jumped, int standing, int sinceTurn) {
        const float before = now;
        if (jumped) { // nothing is known about the new view
            now = most / 2, spent = 0, over = 0, waiting = late;
            return now != before;
        }
        if (waiting && --waiting) return false;
        spent += (ms - spent) * (spent > 0 ? .1f : 1.f);
        // A turn keeps the room that the view had at rest. It gets more only
        // where a moving view would.
        const bool stays = standing > 15, rests = stays && sinceTurn > 15;
        const float low = rests ? std::max(enoughAtRest, enough * refresh) : enough * refresh;
        const float high = stays ? std::max(tooMuchAtRest, tooMuch * refresh) : tooMuch * refresh;
        over = std::clamp(over + (ms > high ? 1 : -1), 0, patience + 4);
        if (ms > high && over >= patience)
            now = std::max(most / 2, std::max(.95f, high / ms) * now);
        else if (ms <= high && spent < low && (spent > 0 || stays)) // slower, the less time is left
            now = std::min(most, (1 + .02f * std::clamp(10 * (1 - spent / low), .25f, 1.f)) * now);
        return now != before;
    }
};
