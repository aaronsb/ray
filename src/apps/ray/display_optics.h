#pragma once
#include <QJsonObject>
#include <QStringList>

// Session preference, independent of exposure and spectral mapping.
struct DisplayOptics {
    int profile = 0;
    bool wetLens = false;

    // The indices also identify the profiles to the display pass.
    static QStringList profiles() { return {"clear", "eye", "lens"}; }

    QJsonObject report(bool supported) const {
        const auto names = profiles();
        return {{"requestedProfile",names.at(profile)},{"requestedWetLens",wetLens},
                {"supported",supported},{"profile",names.at(supported ? profile : 0)},
                {"wetLens",supported && wetLens}};
    }
};
