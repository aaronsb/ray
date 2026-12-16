#pragma once
#include "physics_scene.h"

namespace parametric {

struct SceneCamera {
    PhysicsScene::Vec eye, target;
};

struct SceneTrack {
    struct Key {
        double time;
        PhysicsScene::Vec value{};
    };
    std::vector<Key> keys;
    bool loop = false, smooth = false;
    size_t width = 0;

    explicit SceneTrack(const SExp& form) {
        std::set<std::string> options;
        for (size_t i = 2; i < form.size(); ++i) {
            const auto& p = form[i];
            const auto& op = p.head();
            if (op == "key") {
                if (p.size() != 3 && p.size() != 5)
                    throw std::runtime_error("Expected (key seconds value) or (key seconds x y z)");
                if (width && width != p.size() - 2)
                    throw std::runtime_error("Track keys must have the same dimensions");
                width = p.size() - 2;
                Key key{PhysicsScene::number(p[1], 0, 1e9, "key time")};
                if (keys.empty() ? key.time != 0 : key.time <= keys.back().time)
                    throw std::runtime_error("Track times must start at zero and increase");
                for (size_t j = 0; j < width; ++j)
                    key.value[j] = PhysicsScene::number(p[j + 2], -1e9, 1e9, "key value");
                keys.push_back(key);
            } else if (!options.insert(op).second)
                throw std::runtime_error("Duplicate track option " + op);
            else if (op == "loop")
                loop = PhysicsScene::choice(p, {"on", "off"}) == "on";
            else if (op == "ease")
                smooth = PhysicsScene::choice(p, {"linear", "smooth"}) == "smooth";
            else
                throw std::runtime_error("Unknown track option " + op);
        }
        if (keys.size() < 2)
            throw std::runtime_error("Track requires at least two keys");
    }

    PhysicsScene::Vec sample(double seconds) const {
        double t = std::max(0., seconds);
        if (loop)
            t = std::fmod(t, keys.back().time);
        auto b = std::upper_bound(keys.begin(), keys.end(), t,
                                  [](double time, const Key& k) { return time < k.time; });
        if (b == keys.end())
            return keys.back().value;
        const auto& a = *(b - 1);
        double u = (t - a.time) / (b->time - a.time);
        if (smooth)
            u = u * u * (3 - 2 * u);
        auto value = a.value;
        for (size_t j = 0; j < width; ++j)
            value[j] += (b->value[j] - value[j]) * u;
        return value;
    }
};
} // namespace parametric
