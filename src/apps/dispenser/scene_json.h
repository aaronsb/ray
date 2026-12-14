#pragma once
#include "../../parametric/scene/physics_scene.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

// One wire format for the embedded renderer and scenecheck --json.
inline QByteArray physicsJson(const parametric::PhysicsScene& scene) {
    auto str = [](const std::string& s) { return QString::fromStdString(s); };
    auto xyz = [](const auto& v) { return QJsonArray{v[0], v[1], v[2]}; };
    auto commands = [&](const auto& steps) {
        QJsonArray result;
        for (const auto& step : steps)
            result.append(QJsonArray{str(step.op), str(step.name)});
        return result;
    };
    QJsonObject bodies, emitters, actions;
    QJsonArray hooks;
    for (const auto& [id, b] : scene.bodies)
        bodies[str(id)] = QJsonObject{{"shape", str(b.shape)},
                                      {"material", str(b.material)},
                                      {"friction", b.friction},
                                      {"restitution", b.restitution}};
    for (const auto& e : scene.emitters) {
        QJsonArray names;
        for (const auto& id : e.bodies)
            names.append(str(id));
        emitters[str(e.name)] =
            QJsonObject{{"bodies", names},     {"at", xyz(e.at)},        {"velocity", xyz(e.velocity)},
                        {"spin", xyz(e.spin)}, {"interval", e.interval}, {"start", e.start},
                        {"count", e.count},    {"fixed", e.fixed}};
    }
    for (const auto& [id, steps] : scene.actions)
        actions[str(id)] = commands(steps);
    for (const auto& h : scene.hooks)
        hooks.append(QJsonObject{{"event", str(h.event)},
                                 {"key", str(h.key)},
                                 {"seconds", h.seconds},
                                 {"commands", commands(h.commands)}});
    return QJsonDocument(QJsonObject{{"gravity", xyz(scene.gravity)},
                                     {"ior", scene.ior},
                                     {"spread", scene.dispersion},
                                     {"bands", scene.bands},
                                     {"lightX", scene.lightX},
                                     {"pattern", str(scene.pattern)},
                                     {"view", str(scene.view)},
                                     {"bodies", bodies},
                                     {"emitters", emitters},
                                     {"actions", actions},
                                     {"hooks", hooks}})
        .toJson(QJsonDocument::Compact);
}
