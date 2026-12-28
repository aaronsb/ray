#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <vector>

namespace pointer {

// A press and release can both fall between frames. Keep the pivot with its
// motion, in order, even if the next event is an ordinary look.
class Motion {
  public:
    using Pivot = std::optional<std::array<double, 3>>;
    struct Turn {
        Pivot pivot;
        double x = 0, y = 0;
    };

    bool pending() const { return !turns.empty() || tail.has_value(); }
    unsigned events() const { return count; }
    void clear() { turns.clear(); tail.reset(); count = 0; release = false; }
    void finishGesture() { release = pending(); }

    void add(double x, double y, const Pivot& pivot) {
        if (turns.empty() || turns.back().pivot != pivot) turns.push_back({pivot});
        turns.back().x += x;
        turns.back().y += y;
        ++count;
    }

    // Defer a fraction of fresh input for one frame at most. Never filter
    // the remainder again, even at high frame rates. Flush it on reversal.
    template<class Apply>
    unsigned sample(double intervalMs, int easeMs, Apply apply) {
        unsigned changes = 0;
        auto emitTurn = [&](const Turn& turn) {
            if (turn.x || turn.y) {
                apply(turn);
                ++changes;
            }
        };
        if (tail && (turns.empty() || turns.front().pivot != tail->pivot)) {
            emitTurn(*tail);
            tail.reset();
        }
        for (auto turn : turns) {
            Turn rest{turn.pivot};
            if (!release && easeMs > 0 && intervalMs > 0 && turns.size() == 1 &&
                (!tail || turn.x * tail->x + turn.y * tail->y >= 0)) {
                const double share = std::min(.5, std::exp(-intervalMs / easeMs));
                rest.x = turn.x * share;
                rest.y = turn.y * share;
                turn.x -= rest.x;
                turn.y -= rest.y;
            }
            if (tail) {
                turn.x += tail->x;
                turn.y += tail->y;
                tail.reset();
            }
            emitTurn(turn);
            if (rest.x || rest.y) tail = rest;
        }
        turns.clear();
        count = 0;
        release = false;
        return changes;
    }

  private:
    std::vector<Turn> turns;
    std::optional<Turn> tail;
    unsigned count = 0;
    bool release = false;
};

} // namespace pointer
