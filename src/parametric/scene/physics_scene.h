#pragma once
#include "sexp.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>

namespace parametric {

// A body is a reusable recipe. Each emitter owns its own sequence and clock.
struct PhysicsScene {
    using Vec = std::array<double, 3>;
    struct Body {
        std::string shape, material;
        double friction = .72, restitution = .27;
    };
    struct Emitter {
        std::string name;
        std::vector<std::string> bodies;
        Vec at{0, 1.57, -.12}, velocity{}, spin{};
        double interval = .48, start = 0;
        int count = 1;
        bool fixed = false;
    };
    struct Command {
        std::string op, name;
    };
    using Action = std::vector<Command>;
    struct Hook {
        std::string event, key;
        double seconds = 0;
        Action commands;
    };
    std::map<std::string, Action> actions;
    std::vector<Hook> hooks;
    std::map<std::string, Body> bodies;
    std::vector<Emitter> emitters;
    Vec gravity{0, -9.81, 0};
    double lightX = -.65, ior = 1.46, dispersion = .008;
    std::string pattern = "solid", view = "wide";
    int bands = 3;
    std::set<std::string> sections;

    bool active() const {
        return !actions.empty() || !hooks.empty() || !sections.empty() || !bodies.empty() ||
               !emitters.empty();
    }
    static bool handles(const std::string& key) {
        return key == "on" || key == "action" || key == "physics" || key == "body" || key == "emitter" ||
               key == "projector" || key == "view";
    }

    static std::string symbol(const SExp& v) {
        if (!v.isSymbol() || v.asSymbol().empty())
            throw std::runtime_error("Expected a name");
        return v.asSymbol();
    }
    static double number(const SExp& v, double lo, double hi, const std::string& key) {
        if (!v.isNumber() || !std::isfinite(v.asNumber()) || v.asNumber() < lo || v.asNumber() > hi)
            throw std::runtime_error("Invalid numeric value for " + key);
        return v.asNumber();
    }
    static void arity(const SExp& p, size_t args) {
        if (p.size() != args + 1)
            throw std::runtime_error("Wrong argument count for " + p.head());
    }
    static Vec vector3(const SExp& p, double bound) {
        arity(p, 3);
        Vec v;
        for (int i = 0; i < 3; i++)
            v[i] = number(p[i + 1], -bound, bound, p.head());
        return v;
    }
    static std::string choice(const SExp& p, std::initializer_list<const char*> values) {
        arity(p, 1);
        const auto value = symbol(p[1]);
        if (std::find(values.begin(), values.end(), value) == values.end())
            throw std::runtime_error("Unknown " + p.head() + " value " + value);
        return value;
    }
    static Action commands(const SExp& form) {
        if (form.size() < 3)
            throw std::runtime_error(form.head() + " requires commands");
        Action result;
        for (size_t i = 2; i < form.size(); i++) {
            const auto& p = form[i];
            const auto& op = p.head();
            if (op == "clear") {
                arity(p, 0);
                result.push_back({op, {}});
            } else if (op == "emit" || op == "call") {
                arity(p, 1);
                result.push_back({op, symbol(p[1])});
            } else
                throw std::runtime_error("Unknown action command " + op);
        }
        return result;
    }
    void parse(const SExp& form) {
        const auto& type = form.head();
        if (type == "action") {
            auto steps = commands(form);
            if (!actions.emplace(symbol(form[1]), steps).second)
                throw std::runtime_error("Duplicate action " + symbol(form[1]));
            return;
        }
        if (type == "on") {
            Hook hook;
            hook.commands = commands(form);
            const auto& trigger = form[1];
            if (trigger.isSymbol() && symbol(trigger) == "start")
                hook.event = "start";
            else {
                arity(trigger, 1);
                hook.event = trigger.head();
                if (hook.event == "after")
                    hook.seconds = number(trigger[1], 0, 3600, "after");
                else if (hook.event == "key") {
                    hook.key = symbol(trigger[1]);
                    if (hook.key != "space" &&
                        (hook.key.size() != 1 ||
                         std::string("abcdefghijklmnopqrstuvwxyz0123456789").find(hook.key) ==
                             std::string::npos))
                        throw std::runtime_error("Expected a lowercase letter, digit or space");
                } else
                    throw std::runtime_error("Unknown scene event " + hook.event);
            }
            hooks.push_back(hook);
            return;
        }
        const bool named = type == "body" || type == "emitter";
        if (named && form.size() < 2)
            throw std::runtime_error(type + " requires a name");
        const auto name = named ? symbol(form[1]) : type;
        if (!named && !sections.insert(type).second)
            throw std::runtime_error("Duplicate " + type);
        if (type == "view") {
            view = choice(form, {"wide", "close"});
            return;
        }
        Body body;
        Emitter emitter;
        emitter.name = name;
        std::set<std::string> seen;
        for (size_t i = named ? 2 : 1; i < form.size(); i++) {
            const auto& p = form[i];
            const auto& key = p.head();
            if (!seen.insert(key).second)
                throw std::runtime_error("Duplicate " + key + " in " + name);
            auto scalar = [&](double lo, double hi) {
                arity(p, 1);
                return number(p[1], lo, hi, key);
            };
            if (type == "physics" && key == "gravity")
                gravity = vector3(p, 100);
            else if (type == "physics" && key == "ior")
                ior = scalar(1.01, 1.8);
            else if (type == "physics" && key == "dispersion")
                dispersion = scalar(0, .06);
            else if (type == "physics" && key == "bands") {
                const auto n = scalar(3, 13);
                if (n != 3 && n != 13)
                    throw std::runtime_error("bands must be 3 or 13");
                bands = int(n);
            } else if (type == "projector" && key == "x")
                lightX = scalar(-1, 1);
            else if (type == "projector" && key == "pattern")
                pattern = choice(p, {"solid", "grid", "stripes"});
            else if (type == "body" && key == "shape")
                body.shape =
                    choice(p, {"sphere", "rod", "cone", "round-brilliant", "emerald", "princess",
                               "hexagonal-rose", "icosahedron", "octahedron", "teapot", "dragon", "mixed"});
            else if (type == "body" && key == "material")
                body.material = choice(p, {"glass", "steel", "gold", "copper", "mixed"});
            else if (type == "body" && key == "friction")
                body.friction = scalar(0, 2);
            else if (type == "body" && key == "restitution")
                body.restitution = scalar(0, 1);
            else if (type == "emitter" && key == "bodies") {
                for (size_t j = 1; j < p.size(); j++)
                    emitter.bodies.push_back(symbol(p[j]));
            } else if (type == "emitter" && key == "at")
                emitter.at = vector3(p, 1.6);
            else if (type == "emitter" && key == "velocity")
                emitter.velocity = vector3(p, 50);
            else if (type == "emitter" && key == "spin")
                emitter.spin = vector3(p, 100);
            else if (type == "emitter" && key == "start")
                emitter.start = scalar(0, 3600);
            else if (type == "emitter" && key == "interval")
                emitter.interval = scalar(.01, 3600);
            else if (type == "emitter" && key == "fixed")
                emitter.fixed = choice(p, {"on", "off"}) == "on";
            else if (type == "emitter" && key == "count") {
                const auto n = scalar(1, 48);
                if (std::floor(n) != n)
                    throw std::runtime_error("count must be an integer");
                emitter.count = int(n);
            } else
                throw std::runtime_error("Unknown " + type + " property " + key);
        }
        if (type == "body") {
            if (body.shape.empty() || body.material.empty())
                throw std::runtime_error(name + " requires shape and material");
            if (!bodies.emplace(name, body).second)
                throw std::runtime_error("Duplicate body " + name);
        } else if (type == "emitter") {
            if (emitter.bodies.empty())
                throw std::runtime_error(name + " requires bodies");
            if (emitter.fixed && emitter.count != 1)
                throw std::runtime_error("Fixed emitters place exactly one body");
            emitters.push_back(emitter);
        }
    }
    void validate() const {
        std::set<std::string> names;

        for (const auto& emitter : emitters) {
            if (!names.insert(emitter.name).second)
                throw std::runtime_error("Duplicate emitter " + emitter.name);
            for (const auto& name : emitter.bodies)
                if (!bodies.count(name))
                    throw std::runtime_error(emitter.name + " references unknown body " + name);
        }
        std::map<std::string, size_t> sizes;
        std::set<std::string> visiting;
        for (const auto& [name, steps] : actions)
            check(steps, names, sizes, visiting);
        for (const auto& hook : hooks)
            check(hook.commands, names, sizes, visiting);
    }

  private:
    size_t check(const Action& steps, const std::set<std::string>& names,
                 std::map<std::string, size_t>& sizes, std::set<std::string>& visiting) const {
        size_t size = 0;
        for (const auto& command : steps) {
            const auto& name = command.name;
            if (command.op == "emit" && !names.count(name))
                throw std::runtime_error("Unknown emitter " + name);
            if (command.op == "call") {
                if (!actions.count(name))
                    throw std::runtime_error("Unknown action " + name);
                if (!visiting.insert(name).second)
                    throw std::runtime_error("Recursive action " + name);
                if (!sizes.count(name))
                    sizes[name] = check(actions.at(name), names, sizes, visiting);
                size += sizes.at(name);
                visiting.erase(name);
            }
            if (++size > 256)
                throw std::runtime_error("Action exceeds 256 commands");
        }
        return size;
    }
};
} // namespace parametric
