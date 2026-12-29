#pragma once

#include "../../parametric/scene/distant.h"
#include <QCryptographicHash>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>

namespace distant {
struct Surface {
    uint32_t color = 0, relief = 0; // texture indices, zero when unavailable
    float range = 0;
    int width = 0, height = 0;
    QByteArray digest;
    struct SheetMap {
        uint32_t texture = 0;
        int width = 0, height = 0;
        QByteArray digest;
    } sheet, detail;

    // The same RGBA8 rows that feed colour and relief, before compression.
    // Exclude any scanline padding. Shared pictures are identified once.
    void identify(const QImage& rgba) {
        Q_ASSERT(rgba.format() == QImage::Format_RGBA8888);
        width = rgba.width(), height = rgba.height();
        QCryptographicHash hash(QCryptographicHash::Sha256);
        for (int y = 0; y < height; ++y)
            hash.addData(QByteArrayView(reinterpret_cast<const char*>(rgba.constScanLine(y)), qsizetype(width)*4));
        digest = hash.result().toHex();
    }
};

// Camera positions and these bounds share world axes and scene units.
inline void describeFocus(QJsonObject& camera, const parametric::Distant& focus) {
    camera["body"] = QString::fromStdString(focus.name);
    camera["bodyCenter"] = QJsonArray{focus.at[0],focus.at[1],focus.at[2]};
    camera["bodyRadius"] = focus.radius;
    camera["metresPerUnit"] = focus.focus;
}

// Keep the explicit focus even when it comes after many siblings. Scene
// order otherwise stays stable through camera movement and culling.
inline std::vector<size_t> reportOrder(const std::vector<parametric::Distant>& bodies, bool moving = false) {
    std::vector<size_t> order;
    for (size_t i = 0; i < bodies.size(); ++i)
        if (bodies[i].focus > 0) {
            order.push_back(i);
            break;
        }
    for (size_t i = 0; i < bodies.size() && (moving || order.size() < 16); ++i)
        if (!bodies[i].focus) order.push_back(i);
    return order;
}

inline QJsonObject report(const std::vector<parametric::Distant>& bodies, const std::vector<Surface>& maps,
                          bool moving = false, double seconds = 0) {
    const auto xyz = [](const auto& v) { return QJsonArray{v[0],v[1],v[2]}; };
    QJsonObject result{{"count",qint64(bodies.size())},{"units","scene"}};
    QJsonArray spheres;
    for (size_t i : reportOrder(bodies,moving)) {
        const auto& b = bodies[i];
        const auto id = QString::fromStdString(b.name);
        if (b.focus > 0) {
            result["focusId"] = id;
            result["metresPerUnit"] = b.focus;
        }
        QJsonObject picture{{"status",b.picture.empty() ? "absent" : "unloaded"}};
        if (i < maps.size() && maps[i].color) {
            const auto& map = maps[i];
            picture = {{"status","loaded"},{"width",map.width},{"height",map.height},
                       {"rgbaSha256",QString::fromLatin1(map.digest)},{"reliefApplied",bool(map.relief)}};
            if (map.relief) picture["reliefRange"] = map.range;
        }
        QJsonObject sphere{{"id",id},{"center",xyz(b.at)},{"radius",b.radius},
                           {"axis",xyz(b.axis)},{"turnDeg",b.turn*(180./M_PI)},{"picture",picture}};
        if (b.light) {
            sphere["lightTowardWorld"] = xyz(b.light->toward);
            sphere["lightStrength"] = b.light->strength;
        }
        if (b.veil) {
            const auto& v = *b.veil;
            sphere["veil"] = QJsonObject{{"innerRatio",v.inner},{"outerRatio",v.outer},
                                         {"depth",v.depth},{"albedo",xyz(v.albedo)}};
        }
        if (b.sheet) {
            const auto& s = *b.sheet;
            QJsonObject sheet{{"status","unloaded"},{"radiusRatio",s.ratio},{"depth",s.depth},
                              {"albedo",xyz(s.albedo)},{"driftRadPerSec",s.drift},{"phaseRad",s.phase(seconds)}};
            if (s.depth16) sheet["precision"] = 16;
            if (s.upperDrift) {
                sheet["upperDriftRadPerSec"] = *s.upperDrift;
                sheet["upperPhaseRad"] = s.upperPhase(seconds);
            }
            if (s.flow) {
                const auto f = s.flowAt(seconds);
                sheet["flow"] = QJsonObject{{"phaseRad",f.phase},{"sineRad",f.sine},{"cosineRad",f.cosine}};
            }
            if (s.thickness > 0) sheet["thicknessRatio"] = s.thickness;
            if (s.fractions) {
                QJsonArray fractions;
                for (double f : *s.fractions) fractions.append(f);
                sheet["fractions"] = fractions;
            }
            const auto describe = [](QJsonObject& into, const Surface::SheetMap& map) {
                if (!map.texture) return;
                into["status"] = "loaded";
                into["width"] = map.width;
                into["height"] = map.height;
                into["rgbaSha256"] = QString::fromLatin1(map.digest);
            };
            if (i < maps.size()) describe(sheet,maps[i].sheet);
            if (s.repeats) {
                QJsonObject detail{{"status","unloaded"},{"repeats",s.repeats}};
                if (i < maps.size()) describe(detail,maps[i].detail);
                sheet["detail"] = detail;
                if (s.taper && s.depth > 0 && i < maps.size() && maps[i].sheet.texture && maps[i].detail.texture)
                    sheet["taper"] = *s.taper;
            }
            sphere["sheet"] = sheet;
        }
        if (moving && b.track)
            sphere["track"] = QJsonObject{{"center",xyz(b.track->center)},{"u",xyz(b.track->u)},{"v",xyz(b.track->v)}};
        spheres.append(sphere);
    }
    result["spheres"] = spheres;
    return result;
}
} // namespace distant
