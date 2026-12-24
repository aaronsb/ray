#pragma once
#include <cmath>

// How far a motion goes in each picture. The time since the last picture does
// not tell how long the next one stays on the screen: one that took long to
// draw is often followed by a quick one, and both are shown for the same time.
// So a motion goes on by the usual time, and makes up for the difference a
// little at a time. None gets lost.
struct EvenTime {
    // A longer one is a hitch, which everybody sees. The motion goes on after
    // it where it would be without one.
    static constexpr double hitch = .06;
    static constexpr double share = .04; // of a difference, in each picture

    double next(double passed) {
        if (passed <= 0) return 0;
        if (passed > hitch || usual <= 0) {
            if (passed <= hitch) usual = passed;
            return passed;
        }
        usual += (passed - usual) * share;
        owed += passed - usual;
        const double back = owed * share;
        owed -= back;
        return usual + back;
    }

  private:
    double usual = 0, owed = 0; // seconds
};
