#pragma once
#include "land_frame.h"
#include "walker.h"
#include <algorithm>
#include <map>
#include <vector>

// The ground and the trunks around a walker on a land. Only what is near is
// solid. From higher up nothing is, or a piece would stay where it was when the
// scene moves on, and be in the way at another place.
class WalkerGround {
  public:
    static constexpr float highest = 100; // above the ground, in meters

    // Before each step, with the walker's height above the ground. False while
    // pieces are being made, and from high up.
    bool follow(Walker& walker, const Solids& solids, const LandFrame& frame, float above, bool wait = false) {
        if (above >= highest) return forget(walker), false;
        if (walks != &walker) pieces.clear(), walks = &walker; // the last one has taken its pieces along
        if (placed != frame.at)
            for (const auto& [key, piece] : pieces) walker.moveGround(key, inScene(frame, *piece));
        placed = frame.at;
        const auto eye = walker.eye();
        std::vector<Solids::Key> keys;
        solids.near(frame.toWorld({eye.x, eye.y, eye.z}), above < 10 ? 6 : 20, .5, keys);
        bool all = !keys.empty();
        for (const auto key : keys) {
            if (auto it = pieces.find(key); it != pieces.end()) {
                if (!it->second->pendingPosts) continue;
                const auto next = solids.piece(key, false, 0);
                if (!next || next->pendingPosts) continue;
                if (!next->posts.empty()) walker.addGround(key, *next, inScene(frame, *next));
                it->second = next;
                continue;
            }
            if (const auto piece = solids.piece(key, wait, 0)) walker.addGround(key, *piece, inScene(frame, *piece)), pieces.emplace(key, piece);
            else all = false;
        }
        for (auto it = pieces.begin(); it != pieces.end();)
            if (std::find(keys.begin(), keys.end(), it->first) == keys.end()) walker.removeGround(it->first), it = pieces.erase(it);
            else ++it;
        return all;
    }
    // Also before the walker starts at another place.
    void forget(Walker& walker) {
        if (walks == &walker)
            for (const auto& [key, piece] : pieces) walker.removeGround(key);
        pieces.clear();
    }

  private:
    std::map<Solids::Key, std::shared_ptr<const Solids::Piece>> pieces;
    const Walker* walks = nullptr;
    Solids::Vec placed{}; // the frame of the scene then
    static parametric::Transform inScene(const LandFrame& frame, const Solids::Piece& piece) {
        const auto p = frame.toScene(piece.origin);
        return {p.x(), p.y(), p.z(), 1, frame.turn};
    }
};
