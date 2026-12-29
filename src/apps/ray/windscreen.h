#pragma once
#include <QJsonObject>

// Copy the observer inputs with their camera. No audio device access on replay.
struct WindscreenSample {
    bool requested = false, supported = false;
    float liquidContact = 0, airSpeedMps = 0;

    QJsonObject report() const {
        return {{"requested",requested},{"supported",supported},{"enabled",requested && supported},
                {"liquidContact",liquidContact},{"airSpeedMps",airSpeedMps}};
    }
};
