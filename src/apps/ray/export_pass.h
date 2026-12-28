#pragma once
#include <functional>
#include <utility>

// A combined pipeline can always sample appearance. A standalone view
// retains the recipe until its separate pipeline has actually succeeded.
// The renderer owns all state transitions, including after cancellation.
class ExportPass {
    std::function<bool()> enqueue;
    bool pending = false;
public:
    void defer(std::function<bool()> recipe) { enqueue = std::move(recipe); }
    bool ready() const { return !enqueue; }
    bool request() {
        if (ready() || pending) return true;
        pending = enqueue();
        return pending;
    }
    void finish(bool success) {
        pending = false;
        if (success) enqueue = {};
    }
};
