#pragma once

#include "ray_settings.h"
#include <QTimer>
#include <algorithm>
#include <string>

// The rest of the profile belongs to other modules. Missing keys inherit
// defaults independently, so one typo cannot disable the escape route.
namespace pointer {
struct Controls {
    Qt::MouseButton button = Qt::LeftButton;
    int holdMs = 2000;
    int easeMs = 0;
    bool look = true;

    static Controls read(const QJsonObject& section) {
        Controls c;
        const auto b = section.value("button").toString();
        if (b == "right") c.button = Qt::RightButton;
        else if (b == "middle") c.button = Qt::MiddleButton;
        else if (section.contains("button") && b != "left") qWarning("Invalid ray.pointer.button, using left");
        const auto ms = section.value("holdMs").toInt();
        if (ms >= 300 && ms <= 10000) c.holdMs = ms;
        else if (section.contains("holdMs")) qWarning("Invalid ray.pointer.holdMs, using 2000");
        const int ease = section.value("easeMs").toInt(-1);
        if (ease >= 0 && ease <= 20) c.easeMs = ease;
        else if (section.contains("easeMs")) qWarning("Invalid ray.pointer.easeMs, using 0");
        const auto start = section.value("start").toString();
        if (start == "picker") c.look = false;
        else if (section.contains("start") && start != "look") qWarning("Invalid ray.pointer.start, using look");
        return c;
    }
    static Controls load() {
        const auto section = ray_settings::read().value("pointer");
        if (!section.isUndefined() && !section.isObject())
            qWarning("Invalid ray.pointer, using defaults");
        return read(section.toObject());
    }
    std::string name() const { return button == Qt::LeftButton ? "Left" : button == Qt::RightButton ? "Right" : "Middle"; }
};

// A press on a target belongs to that target for its whole lifetime.
// A background press can switch modes once, even when no frames are drawn.
struct Gesture {
    Controls controls = Controls::load();
    QTimer timer;
    Gesture() {
        timer.setSingleShot(true);
        timer.setTimerType(Qt::PreciseTimer);
    }
    void cancel() { timer.stop(); }
    void begin() { timer.start(controls.holdMs); }
    std::string progress() const {
        const int ticks = std::clamp(10 - 10*timer.remainingTime()/controls.holdMs, 0, 10);
        return "[" + std::string(ticks,'#') + std::string(10-ticks,'-') + "]";
    }
};
} // namespace pointer
