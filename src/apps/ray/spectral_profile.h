#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <array>
#include <cmath>

// Numeric samples in display channel order, independent of profile names.
// A mapping editor can offer a much richer set of filters than this viewer.
struct SpectralRequest {
    QString name;
    std::array<float,3> nm{};
    bool invalid = false;
    bool operator==(const SpectralRequest& other) const {
        return name == other.name && nm == other.nm && invalid == other.invalid;
    }

    static SpectralRequest read(const QJsonObject& profile) {
        SpectralRequest request{profile["name"].toString()};
        if (request.name == "eye" && profile["own"].toBool()) request.name = QStringLiteral("eye (custom)");
        if (!profile.contains("emissionWavelengthNm")) return request;
        const auto channels = profile["emissionWavelengthNm"].toArray();
        request.invalid = request.name.trimmed().isEmpty() || channels.size() != 3;
        if (request.invalid) return request;
        for (int i = 0; i < 3; ++i) {
            const double nm = channels.at(i).toDouble();
            if (!(std::isfinite(nm) && nm >= 300 && nm <= 2500)) {
                request.invalid = true;
                return request;
            }
            request.nm[i] = float(nm);
        }
        return request;
    }
};

struct SpectralView {
    SpectralRequest request;
    QString fallback;
    bool emission() const { return request.nm[0] > 0 && !request.invalid && fallback.isEmpty(); }
    QString name() const { return emission() ? request.name : QStringLiteral("eye"); }
    QJsonArray channels() const { return {request.nm[0], request.nm[1], request.nm[2]}; }
};
