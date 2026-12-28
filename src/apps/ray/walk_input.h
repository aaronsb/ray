#pragma once
#include "walker.h"
#include <algorithm>
#include <cstdint>
#include <vector>

// A key can be pressed and released between two rendered frames. Keep the
// duration of each held state on the same monotonic clock as the camera.
class WalkInput {
    struct Change {
        int64_t whenNs;
        Walker::Input keys;
    };
    Walker::Input held;
    std::vector<Change> changes;

  public:
    const Walker::Input& current() const { return changes.empty() ? held : changes.back().keys; }
    void set(int64_t whenNs, const Walker::Input& keys) {
        const auto& was = current();
        if (keys.forward == was.forward && keys.right == was.right && keys.up == was.up &&
            keys.jump == was.jump && keys.run == was.run) return;
        changes.push_back({whenNs, keys});
    }

    // Limit one frame as a whole, even if it contains many transitions.
    // After a long suspension integrate only the most recent interval.
    bool step(Walker& walker, const Walker::Ways& ways, int64_t endNs, double seconds, parametric::Vec3& went) {
        double left = std::clamp(seconds, 0., Walker::longest);
        went = {};
        bool busy = !changes.empty();
        const auto advance = [&](double dt) {
            if (dt <= 0) return;
            busy |= walker.step(dt, held, ways);
            if (walker.clear) {
                const auto delta = walker.went();
                went.x += delta.x;
                went.y += delta.y;
                went.z += delta.z;
            }
        };
        for (const auto& change : changes) {
            const double age = (endNs - change.whenNs) * 1e-9;
            const double next = std::clamp(age, 0., left);
            advance(left - next);
            if (change.keys.jump && !held.jump && age <= Walker::longest) walker.jump();
            held = change.keys;
            left = next;
        }
        changes.clear();
        advance(left);
        return busy;
    }
};
