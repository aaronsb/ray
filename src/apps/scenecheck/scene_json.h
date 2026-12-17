#pragma once
#include "../../parametric/scene/physics_scene.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

// Resolved physics configuration for scenecheck --json.
inline QByteArray physicsJson(const parametric::PhysicsScene& scene) {
    auto str = [](const std::string& s) { return QString::fromStdString(s); };
    auto xyz = [](const auto& v) { return QJsonArray{v[0], v[1], v[2]}; };
    auto commands = [&](const auto& steps) {
        QJsonArray result;
        for (const auto& step : steps) {
            QJsonArray command{str(step.op), str(step.name)};
            if (step.op == "for-each") {
                auto effect = xyz(step.impulse);
                effect.prepend("impulse");
                command.append(effect);
            }
            if (step.op == "impulse") {
                command = xyz(step.impulse);
                command.prepend("impulse");
            }
            result.append(command);
        }
        return result;
    };
    QJsonObject bodies, emitters, actions, palettes, buffers, smoothing;
    for (const auto& [name, opt] : scene.smoothing)
        smoothing[str(name)] = QJsonObject{{"passes", int(opt.passes)}, {"limit", opt.limit}};
    for (const auto& [name, limit] : scene.buffers)
        buffers[str(name)] = QJsonObject{{"capacity", int(limit)}};
    auto namesOf = [&](const auto& group) {
        QJsonArray result;
        for (const auto& name : group)
            result.append(str(name));
        return result;
    };
    for (const auto& [id, p] : scene.palettes) {
        palettes[str(id)] = p.pick.empty()
                                ? QJsonObject{{"glass", namesOf(p.glass)}, {"metal", namesOf(p.metal)}}
                                : QJsonObject{{"pick", namesOf(p.pick)}};
        if (p.family) {
            auto resolved = palettes[str(id)].toObject();
            resolved["family"] = parametric::materialFamilyNames.at(size_t(*p.family));
            palettes[str(id)] = resolved;
        }
    }
    QJsonArray hooks;
    for (const auto& [id, b] : scene.bodies)
        bodies[str(id)] = QJsonObject{{"shape", str(b.shape)},
                                      {"material", str(b.material)},
                                      {"buffer", str(b.buffer)},
                                      {"friction", b.friction},
                                      {"restitution", b.restitution}};
    for (const auto& e : scene.emitters) {
        QJsonArray names;
        for (const auto& id : e.bodies)
            names.append(str(id));
        emitters[str(e.name)] =
            QJsonObject{{"bodies", names},  {"at", xyz(e.at)},     {"velocity", xyz(e.velocity)},
                        {"yaw", e.yaw},     {"spin", xyz(e.spin)}, {"interval", e.interval},
                        {"start", e.start}, {"count", e.count},    {"fixed", e.fixed}};
    }
    for (const auto& [id, steps] : scene.actions)
        actions[str(id)] = commands(steps);
    for (const auto& h : scene.hooks)
        hooks.append(QJsonObject{{"event", str(h.event)},
                                 {"key", str(h.key)},
                                 {"seconds", h.seconds},
                                 {"body", str(h.body)},
                                 {"ticks", qint64(h.ticks)},
                                 {"commands", commands(h.commands)}});
    QJsonObject pendulum;
    if (scene.pendulum) {
        const auto& s = *scene.pendulum;
        pendulum = {{"body", str(s.body)}, {"chain", str(s.chain)},   {"anchor", xyz(s.anchor)},
                    {"length", s.length},  {"heading", s.heading},    {"twist", s.twist},
                    {"speed", s.speed},    {"variation", s.variation}, {"damping", s.damping},
                    {"angularDamping", s.angularDamping}};
    }
    QJsonObject bounds;
    if (scene.bounds)
        bounds = {{"min", xyz(scene.bounds->min)}, {"max", xyz(scene.bounds->max)}};
    if (scene.floorY)
        bounds["floorY"] = *scene.floorY;
    return QJsonDocument(QJsonObject{{"gravity", xyz(scene.gravity)},
                                     {"metersPerUnit", scene.metersPerUnit},
                                     {"bounds", bounds},
                                     {"pendulum", pendulum},
                                     {"lightY", scene.lightY},
                                     {"lightZ", scene.lightZ},
                                     {"intensity", scene.intensity},
                                     {"spread", scene.dispersion < 0 ? QJsonValue() : QJsonValue(scene.dispersion)},
                                     {"bands", scene.bands},
                                     {"caustics", scene.caustics},
                                     {"metalPercent", scene.metalPercent},
                                     {"lightX", scene.lightX},
                                     {"source", str(scene.source)},
                                     {"sourceRadius", scene.sourceRadius},
                                     {"sourceLength", scene.sourceLength},
                                     {"pitch", scene.pitch},
                                     {"aperture", QJsonArray{scene.apertureX, scene.apertureY}},
                                     {"pattern", str(scene.pattern)},
                                     {"view", str(scene.view)},
                                     {"seed", qint64(scene.seed)},
                                     {"smoothing", smoothing},
                                     {"palettes", palettes},
                                     {"buffers", buffers},
                                     {"bodies", bodies},
                                     {"emitters", emitters},
                                     {"actions", actions},
                                     {"hooks", hooks}})
        .toJson(QJsonDocument::Compact);
}
