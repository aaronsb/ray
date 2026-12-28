#pragma once
#include "spatial_hud.h"
#include <QColor>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <cstring>

// A geographic overlay, supplied alongside the scene. Project the unit
// sphere through the same local basis and lens used to draw this frame.
namespace guides {
struct Standpoint {
    std::vector<std::vector<Vec>> paths;
    std::vector<Vec> lights;
    // One palette and a byte per half-degree cell, south to north.
    static constexpr size_t width = 720, height = 360, bytes = 256*4 + width*height;
    QByteArray regions;
    void readRegions(const QJsonObject& o) {
        const auto palette = o["palette"].toArray();
        if (o["width"].toInt() != int(width) || o["height"].toInt() != int(height) ||
            palette.isEmpty() || palette.size() > 256) return;
        const auto cells = QByteArray::fromBase64(o["indices"].toString().toLatin1(),QByteArray::AbortOnBase64DecodingErrors);
        if (cells.size() != qsizetype(width*height)) return;
        for (unsigned char cell : cells) if (cell >= palette.size()) return;
        QByteArray colors(256*4,0);
        for (int i=0; i<palette.size(); ++i) {
            const QColor color(palette[i].toString());
            if (!color.isValid()) return;
            colors[4*i] = char(color.red());
            colors[4*i+1] = char(color.green());
            colors[4*i+2] = char(color.blue());
        }
        regions = colors + cells;
    }
    bool read(const QString& path) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly) || file.size() > 8*1024*1024) return false;
        const auto o = QJsonDocument::fromJson(file.readAll()).object();
        readRegions(o["regions"].toObject());
        for (const auto& star : o["lights"].toArray()) {
            const auto v = star.toObject()["toward"].toArray();
            if (v.size() == 3) lights.push_back({v[0].toDouble(),v[1].toDouble(),v[2].toDouble()});
        }
        for (const auto& line : o["paths"].toArray()) {
            std::vector<Vec> points;
            for (const auto& p : line.toArray()) {
                const auto pair = p.toArray();
                if (pair.size()!=2 || !pair[0].isDouble() || !pair[1].isDouble()) return false;
                const double lon = pair[0].toDouble()*distant::pi/180, lat = pair[1].toDouble()*distant::pi/180;
                points.push_back({std::cos(lat)*std::sin(lon),std::sin(lat),std::cos(lat)*std::cos(lon)});
            }
            if (points.size()>1) paths.push_back(std::move(points));
        }
        return !paths.empty() || !regions.isEmpty();
    }

    void draw(Canvas& c, const View& view, int gap, const Vec* primary = nullptr, const Vec* secondary = nullptr) const {
        const double radius = view.referenceRadius;
        const auto right = view.right();
        const auto& eye = view.eye;
        // The tangent plane at each boundary point separates the visible
        // hemisphere from the back. Clip straddling segments at the limb.
        const auto project = [&](const Vec& n) {
            const Vec d{radius*n[0]-eye[0], radius*n[1]-eye[1], radius*n[2]-eye[2]};
            const double w = view.depth(d);
            return Projected{view.w*.5*w+view.focal*dot(d,right),view.h*.5*w-view.focal*dot(d,view.top),w};
        };
        const auto bits = [](double x) { float f = float(x); uint32_t u; std::memcpy(&u,&f,sizeof(f)); return u; };
        if (!regions.isEmpty())
            c.items.push_back({float(-dot(eye,right)/radius),float(dot(eye,view.top)/radius),
                float(-dot(eye,view.forward)/radius),float(view.focal),uint32_t(12+16*gap),0,0,0});
        // Only a matching set of ordered slots can override the authored directions.
        const bool preview = primary && lights.size() == (secondary ? 2u : 1u);
        for (size_t i=0; i<lights.size() && i<8; ++i) {
            const auto& sun = preview ? (i ? *secondary : *primary) : lights[i];
            c.items.push_back({float(-dot(eye,right)/radius),float(dot(eye,view.top)/radius),
                float(-dot(eye,view.forward)/radius),float(view.focal),
                uint32_t(4+i+16*gap),bits(dot(sun,right)),bits(-dot(sun,view.top)),bits(dot(sun,view.forward))});
        }
        const auto arc = [&](auto&& self, Vec a, Vec b, int depth) -> void {
            // Leave room for the compass, twelve orbit tracks and labels.
            if (c.items.size() >= limit-4096) return;
            const double da = dot(a,eye)-radius, db = dot(b,eye)-radius;
            const double half = std::sqrt(std::max(0.,(1.+dot(a,b))*.5));
            if (half < 1e-10) return; // no unique short arc between antipodes
            // A visible arc can have two hidden endpoints near the ground.
            // Normalizing its chord stretches by at most 1/half.
            const double sag = radius*(1.-half);
            if (std::max(da,db) < -sag) return;
            const double range = std::sqrt(std::max(0.,dot(eye,eye)-radius*radius-2*radius*std::max(da,db)));
            if (depth < 16 && sag > 1e-7 && ((da < 0 && db < 0) || sag*view.focal > .25*range)) {
                const auto m = unit(Vec{a[0]+b[0],a[1]+b[1],a[2]+b[2]});
                self(self,a,m,depth+1);
                self(self,m,b,depth+1);
                return;
            }
            if (da < 0 && db < 0) return;
            if (da < 0 || db < 0) {
                for (int j=0;j<3;++j) (da<0 ? a : b)[j] = (da*b[j]-db*a[j])/(da-db);
            }
            segment(c,view,project(a),project(b),White);
        };
        for (const auto& path : paths)
            for (size_t i=1;i<path.size();++i) arc(arc,path[i-1],path[i],0);
    }
};
} // namespace guides
