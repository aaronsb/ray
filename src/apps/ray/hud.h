#pragma once
#include "journey.h"
#include "stats_plate.h"
#include <cstdio>

// Presentation only. The viewer supplies a snapshot in the active frame.
namespace hud {
enum Mode { Off, Minimal, Full, Maximum };
inline std::string number(double value, int digits = 1) {
    char text[40];
    std::snprintf(text, sizeof(text), "%.*f", digits, value);
    return text;
}
inline std::vector<stats::Row> rows(Mode mode, const std::optional<Place>& at, const Place::Vec& eye,
                                    const Journey* route, bool walking, bool room,
                                    const std::vector<stats::Row>& location = {}, std::optional<double> progress = {}) {
    std::vector<stats::Row> out;
    if (mode == Off) return out;
    if (route) progress = route->progress();
    if (progress) {
        out.push_back({"Flight", number(*progress*100, 0) + "%"});
        out.push_back({"Stop here", "Esc", true});
    }
    if (!location.empty()) out.insert(out.end(),location.begin(),location.end());
    else if (at) {
        out.push_back({"Lat / lon", number(at->latitude, 3) + " " + number(at->longitude, 3)});
        out.push_back({"Height", number(at->height) + " m"});
        out.push_back({"Heading", number(at->heading) + " deg"});
    } else {
        for (int i = 0; i < 3; ++i) out.push_back({std::string(1, "XYZ"[i]), number(eye[i], 2)});
    }
    if (mode >= Full) {
        out.push_back({"Change HUD", "F11", false, true});
        if (!room && !walking) out.push_back({"Walk", "F7"});
        if (walking && !progress) out.push_back({"Move", "W A S D"});
        if (at) out.push_back({"Copy address", "F3"});
    }
    if (mode == Maximum) {
        out.push_back({"Frame stats", "F2", false, true});
        if (at) out.push_back({"Pitch", number(at->pitch) + " deg"});
        if (route) {
            out.push_back({"To", number(route->finish.latitude, 3) + " " + number(route->finish.longitude, 3)});
            out.push_back({"Camera time left", number(std::max(0., route->seconds - route->elapsed)) + " s"});
        }
    }
    return out;
}
} // namespace hud
