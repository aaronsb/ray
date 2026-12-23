#pragma once
#include <cmath>

// Keeps the hidden cursor near the middle of the window, so that turning never
// stops at its edge. The desktop moves the cursor some time after it is asked
// to, or never. Events from before the move may still arrive meanwhile.
class PointerHold {
  public:
    struct Point {
        float x = 0, y = 0;
    };
    // Start, and return whether the caller should now ask for the cursor to move
    // to the center. An earlier refusal is not held against the desktop.
    bool enter(Point at, Point center) {
        last = at;
        waiting = false;
        works = true;
        refusals = 0;
        return recenter(at, center, near);
    }
    // Take one mouse event and return the motion since the last one.
    Point move(Point at, Point center) {
        Point from = last;
        last = at;
        if (waiting && distance(at, center) < distance(at, from)) {
            // The cursor has jumped, which nobody meant as motion.
            from = center;
            waiting = false;
            refusals = 0;
        } else if (waiting && ++stale > patience) {
            waiting = false;
            if (++refusals >= 3) works = false;
        }
        return {at.x - from.x, at.y - from.y};
    }
    // Ask again after each event. True means as for enter().
    bool stray(Point center, float limit) { return !waiting && recenter(last, center, std::fmax(limit, near)); }
    bool usable() const { return works; }

  private:
    static constexpr float near = 40; // too close to tell a jump from motion
    static constexpr int patience = 40;
    Point last;
    bool waiting = false, works = true;
    int stale = 0, refusals = 0;

    static float distance(Point a, Point b) { return std::abs(a.x - b.x) + std::abs(a.y - b.y); }
    bool recenter(Point at, Point center, float limit) {
        if (!works || distance(at, center) <= limit) return false;
        waiting = true;
        stale = 0;
        return true;
    }
};
