#pragma once
#include "sexp.h"
#include "../materials/material.h"
#include "../mesh/surface.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <set>

namespace parametric {

// A body is a reusable recipe. Each emitter owns its own sequence and clock.
struct PhysicsScene {
    using Vec = std::array<double, 3>;
    struct Palette {
        std::vector<std::string> glass, metal, pick;
        std::optional<MaterialFamily> family;
    };
    uint32_t seed = 0;
    std::map<std::string, Palette> palettes;
    std::map<std::string, Mesh::Smoothing> smoothing;
    static constexpr size_t capacity = 48;
    std::map<std::string, size_t> buffers;
    struct Body {
        std::string shape, material, buffer;
        double friction = .72, restitution = .27, scale = 1;
        bool updateProbe = false;
    };
    struct Emitter {
        std::string name;
        std::vector<std::string> bodies;
        double yaw = 0;
        Vec at{0, 1.57, -.12}, velocity{}, spin{};
        double interval = .48, start = 0;
        int count = 1;
        bool fixed = false;
    };
    struct Command {
        std::string op, name;
        Vec impulse{};
    };
    using Action = std::vector<Command>;
    struct Hook {
        std::string event, key, body;
        uint32_t ticks = 0;
        double seconds = 0;
        Action commands;
    };
    std::map<std::string, Action> actions;
    std::vector<Hook> hooks;
    std::map<std::string, Body> bodies;
    std::vector<Emitter> emitters;
    struct Collider {
        Vec center, half;
    };
    struct Box {
        Vec min, max;
        Collider collider() const {
            Collider c;
            for (int i = 0; i < 3; ++i) {
                c.center[i] = .5 * (max[i] + min[i]);
                c.half[i] = .5 * (max[i] - min[i]);
            }
            return c;
        }
        bool contains(const Vec& p) const {
            for (int i = 0; i < 3; ++i)
                if (p[i] < min[i] || p[i] > max[i]) return false;
            return true;
        }
    };
    std::vector<Collider> colliders;
    std::shared_ptr<const Mesh> surface;
    bool surfacePhotons = false;
    // Photon query primitives without camera BVH roots.
    std::map<uint32_t, uint32_t> photonMaterials;
    // Closed regions share one outer envelope for the editor and lighting
    // grids. The actual simulation also excludes gaps in the union.
    std::vector<Box> regions;
    std::optional<Box> bounds;
    std::optional<double> floorY;
    static constexpr double coordinateLimit = 1e6;
    double lower(int axis) const {
        double low = bounds ? bounds->min[axis] : -coordinateLimit;
        return axis == 1 && floorY ? std::max(low, *floorY) : low;
    }
    double upper(int axis) const { return bounds ? bounds->max[axis] : coordinateLimit; }
    Vec gravity{0, -9.81, 0}; // metres per second squared
    double metersPerUnit = 1;
    struct Pendulum {
        std::string body, chain;
        Vec anchor{0, 2, 0};
        double length = 2, speed = 1.8, variation = .12, heading = 18, twist = 0;
        double damping = .008, angularDamping = .015;
    };
    std::optional<Pendulum> pendulum;
    std::string source;
    uint32_t sourcePrimitive = UINT32_MAX, sourceMaterial = UINT32_MAX;
    double sourceRadius = 0, sourceLength = 0; // Zero length denotes a sphere.
    double pitch = 0, apertureX = .49, apertureY = .395;
    double lightY = 1.98, lightZ = .38, intensity = 12;
    double lightX = -.65, dispersion = -1; // Negative leaves each glass material in control.
    std::string pattern = "solid", view = "wide";
    int bands = 3;
    double metalPercent = 75;
    bool caustics = true;
    bool disabled = false;
    std::set<std::string> sections;

    bool active() const {
        return !buffers.empty() || !palettes.empty() || !actions.empty() || !hooks.empty() ||
               !sections.empty() || !bodies.empty() || !emitters.empty();
    }
    static bool handles(const std::string& key) {
        return key == "pendulum" || key == "bounds" || key == "buffer" || key == "palette" || key == "on" ||
               key == "action" || key == "physics" || key == "body" || key == "emitter" ||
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
    static Box parseBox(const SExp& box) {
        if (box.head() != "box" || box.size() != 3)
            throw std::runtime_error("Expected (box (at x y z) (size width height depth))");
        Box result{};
        if (box[1].head() == "min" && box[2].head() == "max") {
            result = {vector3(box[1], coordinateLimit), vector3(box[2], coordinateLimit)};
        } else if (box[1].head() == "at" && (box[2].head() == "size" || box[2].head() == "half")) {
            auto center = vector3(box[1], coordinateLimit);
            auto extent = vector3(box[2], 2 * coordinateLimit);
            for (int i = 0; i < 3; ++i) {
                double half = extent[i] * (box[2].head() == "size" ? .5 : 1.);
                result.min[i] = center[i] - half;
                result.max[i] = center[i] + half;
            }
        } else {
            throw std::runtime_error("Box needs at and size or half, or min and max");
        }
        for (int i = 0; i < 3; ++i)
            if (result.min[i] < -coordinateLimit || result.max[i] > coordinateLimit ||
                float(result.min[i]) >= float(result.max[i]))
                throw std::runtime_error("Empty or out-of-range physics box");
        return result;
    }
    static std::string choice(const SExp& p, std::initializer_list<const char*> values) {
        arity(p, 1);
        const auto value = symbol(p[1]);
        if (std::find(values.begin(), values.end(), value) == values.end())
            throw std::runtime_error("Unknown " + p.head() + " value " + value);
        return value;
    }
    static Action commands(const SExp& form, bool perBody = false) {
        if (form.size() < 3)
            throw std::runtime_error(form.head() + " requires commands");
        Action result;
        for (size_t i = 2; i < form.size(); i++) {
            const auto& p = form[i];
            const auto& op = p.head();
            if (op == "clear") {
                arity(p, 0);
                result.push_back({op, {}});
            } else if (perBody && op == "impulse") {
                result.push_back({op, {}, vector3(p, 50)});
            } else if (op == "for-each") {
                arity(p, 2);
                if (p[2].head() != "impulse")
                    throw std::runtime_error("Expected (for-each buffer (impulse x y z))");
                result.push_back({op, symbol(p[1]), vector3(p[2], 50)});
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
        if (disabled)
            throw std::runtime_error("Physics directives conflict with (physics off)");
        if (type == "physics" && form.size() > 1 && form[1].isSymbol()) {
            const auto state = symbol(form[1]);
            if (state == "off") {
                arity(form, 1);
                if (active())
                    throw std::runtime_error("Cannot disable an active physics scene");
                disabled = true;
                return;
            }
            if (state != "on")
                throw std::runtime_error("Expected (physics on ...) or (physics off)");
            if (!sections.insert("enabled").second)
                throw std::runtime_error("Duplicate physics mode");
            if (form.size() == 2)
                return;
            SExp settings = form;
            settings.asList().erase(settings.asList().begin() + 1);
            parse(settings);
            return;
        }
        if (type == "action") {
            auto steps = commands(form);
            if (!actions.emplace(symbol(form[1]), steps).second)
                throw std::runtime_error("Duplicate action " + symbol(form[1]));
            return;
        }
        if (type == "on") {
            Hook hook;
            if (form.size() < 3)
                throw std::runtime_error("Expected an event and commands");
            const auto& trigger = form[1];
            if (trigger.isSymbol() && symbol(trigger) == "start")
                hook.event = "start";
            else {
                hook.event = trigger.head();
                arity(trigger, hook.event == "delay" ? 2 : 1);
                if (hook.event == "after" || hook.event == "time")
                    hook.seconds = number(trigger[1], 0, 3600, hook.event);
                else if (hook.event == "tick") {
                    const auto period = number(trigger[1], 1, UINT32_MAX, "tick");
                    if (period != std::floor(period))
                        throw std::runtime_error("Tick period must be an integer");
                    hook.ticks = uint32_t(period);
                } else if (hook.event == "delay") {
                    hook.body = symbol(trigger[1]);
                    hook.seconds = number(trigger[2], 0, 3600, "delay");
                } else if (hook.event == "key") {
                    hook.key = symbol(trigger[1]);
                    if (hook.key != "space" &&
                        (hook.key.size() != 1 ||
                         std::string("abcdefghijklmnopqrstuvwxyz0123456789").find(hook.key) ==
                             std::string::npos))
                        throw std::runtime_error("Expected a lowercase letter, digit or space");
                } else
                    throw std::runtime_error("Unknown scene event " + hook.event);
            }
            hook.commands = commands(form, hook.event == "delay");
            hooks.push_back(hook);
            return;
        }
        if (type == "buffer") {
            arity(form, 2);
            const auto name = symbol(form[1]);
            if (form[2].head() != "capacity")
                throw std::runtime_error("Expected (buffer name (capacity count))");
            arity(form[2], 1);
            const auto limit = number(form[2][1], 1, capacity, "buffer capacity");
            if (std::floor(limit) != limit)
                throw std::runtime_error("Buffer capacity must be an integer");
            if (!buffers.emplace(name, size_t(limit)).second)
                throw std::runtime_error("Duplicate buffer " + name);
            return;
        }
        const bool named = type == "palette" || type == "body" || type == "emitter";
        if (named && form.size() < 2)
            throw std::runtime_error(type + " requires a name");
        const auto name = named ? symbol(form[1]) : type;
        // A scene can set its own scale alongside shared physics settings.
        if (!named && !sections.insert(type).second && type != "physics" && type != "bounds")
            throw std::runtime_error("Duplicate " + type);
        if (type == "bounds") {
            if (form.size() < 2) throw std::runtime_error("Bounds require at least one box");
            for (size_t j = 1; j < form.size(); ++j) {
                auto box = parseBox(form[j]);
                regions.push_back(box);
                if (!bounds) bounds = box;
                for (int i = 0; i < 3; ++i) {
                    bounds->min[i] = std::min(bounds->min[i], box.min[i]);
                    bounds->max[i] = std::max(bounds->max[i], box.max[i]);
                }
            }
            return;
        }
        if (type == "view") {
            view = choice(form, {"wide", "close"});
            return;
        }
        Pendulum swing;
        Palette palette;
        Body body;
        Emitter emitter;
        emitter.name = name;
        std::set<std::string> seen;
        for (size_t i = named ? 2 : 1; i < form.size(); i++) {
            const auto& p = form[i];
            const auto& key = p.head();
            if (!seen.insert(key).second || (type == "physics" && !sections.insert("physics." + key).second))
                throw std::runtime_error("Duplicate " + key + " in " + name);
            auto scalar = [&](double lo, double hi) {
                arity(p, 1);
                return number(p[1], lo, hi, key);
            };
            if (type == "physics" && key == "gravity")
                gravity = vector3(p, 100);
            else if (type == "physics" && key == "meters-per-unit")
                metersPerUnit = scalar(.001, 1000);
            else if (type == "physics" && key == "dispersion")
                dispersion = scalar(0, .06);
            else if (type == "physics" && key == "metal-percent")
                metalPercent = scalar(0, 100);
            else if (type == "physics" && key == "caustics")
                caustics = choice(p, {"on", "off"}) == "on";
            else if (type == "physics" && key == "bands") {
                const auto n = scalar(3, 13);
                if (n != int(n))
                    throw std::runtime_error("bands must be an integer from 3 to 13");
                bands = int(n);
            } else if (type == "pendulum" && key == "anchor")
                swing.anchor = vector3(p, coordinateLimit);
            else if (type == "pendulum" && key == "length")
                swing.length = scalar(.6, 10);
            else if (type == "pendulum" && key == "speed")
                swing.speed = scalar(-10, 10);
            else if (type == "pendulum" && key == "twist")
                swing.twist = scalar(-20, 20);
            else if (type == "pendulum" && key == "damping")
                swing.damping = swing.angularDamping = scalar(0, 1);
            else if (type == "pendulum" && key == "heading")
                swing.heading = scalar(-360, 360);
            else if (type == "pendulum" && key == "variation")
                swing.variation = scalar(0, .5);
            else if (type == "pendulum" && (key == "body" || key == "chain")) {
                arity(p, 1);
                (key == "body" ? swing.body : swing.chain) = symbol(p[1]);
            } else if (type == "projector" && key == "source") {
                arity(p, 1);
                source = symbol(p[1]);
            } else if (type == "projector" && key == "at") {
                auto point = vector3(p, coordinateLimit);
                lightX = point[0];
                lightY = point[1];
                lightZ = point[2];
            } else if (type == "projector" && key == "pitch")
                pitch = scalar(-180, 180);
            else if (type == "projector" && key == "aperture") {
                arity(p, 2);
                apertureX = number(p[1], .001, 4, key);
                apertureY = number(p[2], .001, 4, key);
            } else if (type == "projector" && key == "intensity")
                intensity = scalar(0, 10000);
            else if (type == "projector" && key == "x")
                lightX = scalar(-1, 1);
            else if (type == "projector" && key == "pattern")
                pattern = choice(p, {"solid", "grid", "stripes"});
            else if (type == "palette" && key == "family") {
                arity(p, 1);
                palette.family = parseMaterialFamily(symbol(p[1]));
            } else if (type == "palette" && (key == "metal" || key == "glass" || key == "pick")) {
                auto& list = key == "pick" ? palette.pick : key == "metal" ? palette.metal : palette.glass;
                for (size_t j = 1; j < p.size(); ++j)
                    list.push_back(symbol(p[j]));
            } else if (type == "body" && key == "shape")
                body.shape = choice(p, {"sphere", "rod", "cone", "round-brilliant", "emerald", "princess",
                                        "hexagonal-rose", "icosahedron", "octahedron", "teapot", "dragon",
                                        "prism", "step-cut", "mixed"});
            else if (type == "body" && key == "scale")
                body.scale = scalar(.1, 10);
            else if (type == "body" && key == "update-probe")
                body.updateProbe = choice(p, {"on", "off"}) == "on";
            else if (type == "body" && key == "material") {
                arity(p, 1);
                body.material = symbol(p[1]);
            } else if (type == "body" && key == "buffer") {
                arity(p, 1);
                body.buffer = symbol(p[1]);
            } else if (type == "body" && key == "friction")
                body.friction = scalar(0, 2);
            else if (type == "body" && key == "restitution")
                body.restitution = scalar(0, 1);
            else if (type == "emitter" && key == "bodies") {
                for (size_t j = 1; j < p.size(); j++)
                    emitter.bodies.push_back(symbol(p[j]));
            } else if (type == "emitter" && key == "at")
                emitter.at = vector3(p, coordinateLimit);
            else if (type == "emitter" && key == "velocity")
                emitter.velocity = vector3(p, 50);
            else if (type == "emitter" && key == "yaw")
                emitter.yaw = scalar(-360, 360);
            else if (type == "emitter" && key == "spin")
                emitter.spin = vector3(p, 100);
            else if (type == "emitter" && key == "start")
                emitter.start = scalar(0, 3600);
            else if (type == "emitter" && key == "interval")
                emitter.interval = scalar(.01, 3600);
            else if (type == "emitter" && key == "fixed")
                emitter.fixed = choice(p, {"on", "off"}) == "on";
            else if (type == "emitter" && key == "count") {
                const auto n = scalar(1, capacity);
                if (std::floor(n) != n)
                    throw std::runtime_error("count must be an integer");
                emitter.count = int(n);
            } else
                throw std::runtime_error("Unknown " + type + " property " + key);
        }
        if (type == "projector" && !source.empty() &&
            (seen.count("at") || seen.count("x") || seen.count("intensity")))
            throw std::runtime_error("Projector source supplies position and intensity");
        if (type == "pendulum") {
            if (swing.body.empty() || swing.chain.empty())
                throw std::runtime_error("Pendulum requires body and chain material");
            pendulum = swing;
        } else if (type == "palette") {
            if (palette.family) {
                if (seen.size() != 1)
                    throw std::runtime_error(name + " cannot combine family with other palette groups");
            } else if (seen.count("pick")) {
                if (seen.size() != 1 || palette.pick.empty())
                    throw std::runtime_error(name +
                                             " requires a nonempty pick list without glass or metal groups");
            } else if (palette.glass.empty() || palette.metal.empty())
                throw std::runtime_error(name + " requires glass and metal lists");
            if (!palettes.emplace(name, palette).second)
                throw std::runtime_error("Duplicate palette " + name);
        } else if (type == "body") {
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

        if (pendulum && !bodies.count(pendulum->body))
            throw std::runtime_error("Unknown pendulum body " + pendulum->body);
        if ((!colliders.empty() || surface) && !active())
            throw std::runtime_error("Colliders require physics");
        if (floorY && !active())
            throw std::runtime_error("Floor collision requires physics");
        for (int i = 0; i < 3; ++i)
            if (lower(i) >= upper(i))
                throw std::runtime_error("Empty collision volume");
        for (const auto& [name, body] : bodies)
            if (!body.buffer.empty() && !buffers.count(body.buffer))
                throw std::runtime_error(name + " references unknown buffer " + body.buffer);
        for (const auto& emitter : emitters) {
            if (!regions.empty() && std::none_of(regions.begin(), regions.end(),
                                      [&](const Box& b) { return b.contains(emitter.at); }))
                throw std::runtime_error(emitter.name + " starts outside collision bounds");
            for (int i = 0; i < 3; ++i)
                if (emitter.at[i] < lower(i) || emitter.at[i] > upper(i))
                    throw std::runtime_error(emitter.name + " starts outside collision bounds");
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
        for (const auto& hook : hooks) {
            if (hook.event == "delay" && !bodies.count(hook.body))
                throw std::runtime_error("Unknown delay body " + hook.body);
            check(hook.commands, names, sizes, visiting);
        }
    }

  private:
    size_t check(const Action& steps, const std::set<std::string>& names,
                 std::map<std::string, size_t>& sizes, std::set<std::string>& visiting) const {
        size_t size = 0;
        for (const auto& command : steps) {
            const auto& name = command.name;
            if (command.op == "for-each" && !buffers.count(name))
                throw std::runtime_error("Unknown buffer " + name);
            if (command.op == "emit" && !names.count(name))
                throw std::runtime_error("Unknown emitter " + name);
            if (command.op == "call") {
                if (!actions.count(name))
                    throw std::runtime_error("Unknown action " + name);
                if (visiting.size() >= 256)
                    throw std::runtime_error("Action exceeds 256 commands");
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
