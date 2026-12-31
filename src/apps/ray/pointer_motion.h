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
    void clear() { turns.clear(); history.clear(); tail.reset(); count = 0; release = false; }
    void finishGesture() { release = pending(); }

    void add(double x, double y, const Pivot& pivot) {
        if (turns.empty() || turns.back().pivot != pivot) turns.push_back({pivot});
        turns.back().x += x;
        turns.back().y += y;
        ++count;
    }

    // Average the path over the last easeMs of real time. Treat each
    // batch as uniform motion during its frame. A steady pan then has
    // the same lag in milliseconds through short and long frames.
    template<class Apply>
    unsigned sample(double intervalMs, int easeMs, Apply apply) {
        unsigned changes = 0;
        auto emitTurn = [&](const Turn& turn) {
            if (turn.x || turn.y) {
                apply(turn);
                ++changes;
            }
        };
        if (tail && !turns.empty() && turns.front().pivot != tail->pivot) {
            emitTurn(*tail);
            tail.reset();
            history.clear();
        }
        // An empty frame still advances the window until the last
        // displacement has been delivered.
        if (tail && turns.empty()) turns.push_back({tail->pivot});
        for (auto turn : turns) {
            Turn rest{turn.pivot};
            if (!release && easeMs > 0 && intervalMs > 0 && turns.size() == 1 &&
                (!tail || (easeMs == window && turn.x * tail->x + turn.y * tail->y >= 0))) {
                window = easeMs;
                if (intervalMs >= window) history.clear();
                history.push_back({turn.x, turn.y, intervalMs});
                // A delta of age t still owes (1 - t/window) of its turn.
                // Integrate this linear weight across the visible part of
                // each frame, including the partial oldest frame.
                double remaining = window;
                for (auto i = history.size(); i-- > 0;) {
                    const auto& part = history[i];
                    const double span = std::min(remaining, part.ms);
                    const double weight = (span / part.ms) * ((remaining - .5 * span) / window);
                    rest.x += weight * part.x;
                    rest.y += weight * part.y;
                    remaining -= span;
                    if (remaining <= 0) {
                        history.erase(history.begin(), history.begin() + i);
                        break;
                    }
                }
            }
            if (tail) {
                turn.x += tail->x;
                turn.y += tail->y;
                tail.reset();
            }
            turn.x -= rest.x;
            turn.y -= rest.y;
            if (rest.x || rest.y) tail = rest;
            else history.clear();
            emitTurn(turn);
        }
        turns.clear();
        count = 0;
        release = false;
        return changes;
    }

  private:
    struct Batch { double x, y, ms; };
    std::vector<Batch> history;
    int window = 0;
    std::vector<Turn> turns;
    std::optional<Turn> tail;
    unsigned count = 0;
    bool release = false;
};

} // namespace pointer
