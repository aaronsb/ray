#pragma once

#include "distant_report.h"
#include "texture_blocks.h"
#include <QDir>
#include <QImageReader>
#include <QJsonDocument>

// Immutable replacement for one focus. A null layer explicitly removes it.
// Keep the old image handles for matching pixels, even if only geometry changes.
struct EpochSheet {
    using Sphere = parametric::Distant;
    struct Map {
        distant::Surface::SheetMap info;
        std::vector<texture::Compressed> upload; // empty on reuse

        bool read(QJsonObject& fields, const QString& scene, std::string& path, bool depth16,
                  const std::string& previous, const distant::Surface::SheetMap& loaded) {
            const auto name = fields.take("picture").toString();
            const auto width = fields.take("width").toInt(), height = fields.take("height").toInt();
            const auto digest = fields.take("rgbaSha256").toString().toLatin1();
            if (scene.isEmpty() || !name.endsWith(".png",Qt::CaseInsensitive) || name.contains('/') ||
                name.contains('\\') || name.contains(QChar::Null) || name.contains(':') ||
                width <= 0 || height <= 0 || width > 4096 || height > 4096 || digest.size() != 64) return false;
            const QFileInfo file(QFileInfo(scene).absoluteDir(),name);
            if (file.isSymLink() || !file.isFile()) return false;
            path = file.absoluteFilePath().toStdString();
            // A fresh scene and a preview can store identical maps in
            // different directories. Check a new path once before reuse.
            const bool matches = loaded.texture && !previous.empty() && loaded.width == width &&
                                 loaded.height == height && loaded.digest == digest;
            if (matches && previous == path) {
                info = loaded;
                return true;
            }
            QImageReader reader(file.absoluteFilePath(),"PNG");
            reader.setAutoDetectImageFormat(false);
            if (reader.size() != QSize(width,height)) return false;
            const auto rgba = reader.read().convertToFormat(QImage::Format_RGBA8888);
            if (rgba.size() != QSize(width,height)) return false;
            distant::Surface map;
            map.identify(rgba);
            if (map.digest != digest) return false;
            if (matches) {
                info = loaded;
                return true;
            }
            info = {0,width,height,digest};
            upload.push_back(texture::sheetMap(width,height,rgba.constBits(),rgba.bytesPerLine(),depth16));
            return true;
        }
    };
    std::optional<Sphere::Sheet> layer;
    Map base, detail;

    bool read(const QString& token, const QString& scene, const Sphere& focus,
              const distant::Surface& loaded, double groundRadius) {
        if (token.size() > 16384) return false;
        const auto bytes = QByteArray::fromBase64(token.toLatin1(),
            QByteArray::Base64UrlEncoding | QByteArray::AbortOnBase64DecodingErrors);
        if (bytes.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals) != token.toLatin1()) return false;
        const auto root = QJsonDocument::fromJson(bytes).object();
        if (root.size() != 1 || !root.contains("sheet")) return false;
        if (root["sheet"].isNull()) return true;
        auto fields = root["sheet"].toObject();
        auto& s = layer.emplace();
        s.ratio = fields.take("radiusRatio").toDouble();
        s.thickness = fields.contains("thicknessRatio") ? fields.take("thicknessRatio").toDouble(-1) : 0;
        s.depth = fields.take("depth").toDouble(-1);
        s.drift = fields.take("driftRadPerSec").toDouble(2);
        const int bits = fields.contains("precision") ? fields.take("precision").toInt() : 8;
        if ((bits != 8 && bits != 16) || s.ratio > 2 || s.thickness < 0 || s.thickness > 1 ||
            s.depth < 0 || s.depth > 100 || std::abs(s.drift) > 1) return false;
        s.depth16 = bits == 16;
        const auto numbers = [&](const char* key, auto& result, double lo, double hi) {
            const auto values = fields.take(key).toArray();
            if (values.size() != qsizetype(result.size())) return false;
            for (int i = 0; i < values.size(); ++i) {
                result[i] = values[i].toDouble(lo-1);
                if (!(result[i] >= lo && result[i] <= hi)) return false;
            }
            return true;
        };
        if (!numbers("albedo",s.albedo,0,1)) return false;
        if (fields.contains("fractions")) {
            auto& f = s.fractions.emplace();
            if (!numbers("fractions",f,0,1)) return false;
            const double sum = f[0]+f[1]+f[2]+f[3];
            if (std::abs(sum-1) > 1e-6) return false;
            for (auto& value : f) value /= sum;
        }
        if (fields.contains("upperDriftRadPerSec")) {
            s.upperDrift = fields.take("upperDriftRadPerSec").toDouble(2);
            if (std::abs(*s.upperDrift) > 1) return false;
        }
        if (fields.contains("flow")) {
            auto& f = s.flow.emplace();
            if (!numbers("flow",f,-40,40) || std::abs(f[0]) > 1 || std::abs(f[1]) > .1 || std::abs(f[3]) > .1) return false;
        }
        if (fields.contains("taper")) s.taper = fields.take("taper").toDouble(-1);
        QJsonObject tile;
        if (fields.contains("detail")) {
            tile = fields.take("detail").toObject();
            s.repeats = tile.take("repeats").toInt();
            if (s.repeats < 2 || s.repeats > 16384 || s.repeats%2 || tile.size() != 4) return false;
        }
        const double half = s.thickness/2;
        if (fields.size() != 4 || s.invalidGeometry() ||
            (focus.veil && (focus.veil->inner < s.ratio+half || float(focus.veil->inner) < float(s.ratio)+float(half))) ||
            std::hypot(focus.at[0],focus.at[1],focus.at[2]) <= (s.ratio+half)*focus.radius + groundRadius) return false;
        const auto& old = focus.sheet;
        return base.read(fields,scene,s.picture,s.depth16,old && old->depth16 == s.depth16 ? old->picture : "",loaded.sheet) &&
            (!s.repeats || detail.read(tile,scene,s.detail,false,old ? old->detail : "",loaded.detail));
    }
};
