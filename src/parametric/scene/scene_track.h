#pragma once
#include "physics_scene.h"
#include <map>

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
    bool loop = false, smooth = false, spline = false;
    size_t width = 0;
    double delay = 0;

    explicit SceneTrack(const SExp& form, const std::map<std::string, SceneTrack>& others = {}) {
        // Another track's motion, some seconds behind it.
        if (form.size() == 3 && form[2].head() == "follow") {
            const auto& p = form[2];
            const auto leader = p.size() == 3 ? others.find(p[1].asSymbol()) : others.end();
            if (leader == others.end())
                throw std::runtime_error("Expected (follow track seconds) with an earlier track");
            *this = leader->second;
            delay += PhysicsScene::number(p[2], 0, 1e9, "follow delay");
            return;
        }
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
            else if (op == "ease") {
                const auto ease = PhysicsScene::choice(p, {"linear", "smooth", "spline"});
                smooth = ease == "smooth";
                spline = ease == "spline";
            } else
                throw std::runtime_error("Unknown track option " + op);
        }
        if (keys.size() < 2)
            throw std::runtime_error("Track requires at least two keys");
    }

    PhysicsScene::Vec sample(double seconds) const {
        const double length = keys.back().time;
        double t = std::max(0., seconds - delay);
        if (loop) {
            t = std::fmod(seconds - delay, length);
            if (t < 0) t += length;
        }
        auto b = std::upper_bound(keys.begin(), keys.end(), t,
                                  [](double time, const Key& k) { return time < k.time; });
        if (b == keys.end())
            return keys.back().value;
        const auto& a = *(b - 1);
        double u = (t - a.time) / (b->time - a.time);
        if (smooth)
            u = u * u * (3 - 2 * u);
        auto value = a.value;
        if (spline) {
            // A cubic through every key. The velocity at a key points from
            // its earlier neighbor to its later one, around the ends of a loop.
            const size_t i = size_t(&a - keys.data()), last = keys.size() - 1;
            auto velocity = [&](size_t k, size_t j) {
                const bool first = k == 0, end = k == last;
                if ((first || end) && !loop)
                    return first ? (keys[1].value[j] - keys[0].value[j]) / keys[1].time
                                 : (keys[last].value[j] - keys[last - 1].value[j]) / (keys[last].time - keys[last - 1].time);
                const auto &from = keys[first ? last - 1 : k - 1], &to = keys[end ? 1 : k + 1];
                const double before = first ? keys[last].time - from.time : keys[k].time - from.time;
                const double after = end ? to.time : to.time - keys[k].time;
                const double slope = (to.value[j] - from.value[j]) / (before + after);
                if (width != 1) return slope;
                // A brightness or a size must not pass its keys, where it could
                // turn negative. Rest at a peak and limit steep neighbors.
                const double in = (keys[first ? last : k].value[j] - from.value[j]) / before;
                const double out = (to.value[j] - keys[k].value[j]) / after;
                if (in * out <= 0) return 0.;
                const double most = 3 * std::min(std::abs(in), std::abs(out));
                return std::clamp(slope, -most, most);
            };
            const double span = b->time - a.time, u2 = u * u, u3 = u2 * u;
            for (size_t j = 0; j < width; ++j)
                value[j] = (2*u3 - 3*u2 + 1) * a.value[j] + (u3 - 2*u2 + u) * span * velocity(i, j) +
                           (3*u2 - 2*u3) * b->value[j] + (u3 - u2) * span * velocity(i + 1, j);
            return value;
        }
        for (size_t j = 0; j < width; ++j)
            value[j] += (b->value[j] - value[j]) * u;
        return value;
    }
};
} // namespace parametric
