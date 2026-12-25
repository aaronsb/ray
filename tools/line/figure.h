#pragma once
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStringList>
#include <algorithm>

// How the navigator (tools/navigator) is asked for a figure. The window and the
// command line both draw this way, so a snapshot is the figure of the window.
namespace figure {
constexpr int least = 960; // pixels, the narrowest one

// What the line says there is, as the file that the navigator reads.
inline QString write(const QString& path, const QJsonObject& now) {
    QFile data(path);
    if (!data.open(QIODevice::WriteOnly)) return data.errorString();
    const auto add = [&](const QJsonObject& o) { data.write(QJsonDocument(o).toJson(QJsonDocument::Compact) + "\n"); };
    // The last title counts, so a system with one of its own keeps it.
    const auto seed = now["seed"].toString();
    bool number = false;
    seed.toULongLong(&number);
    add({{"title", number ? "Seed " + seed : QFileInfo(seed).fileName()}});
    for (const char* key : {"about", "bodies"})
        for (const auto& o : now[key].toArray()) add(o.toObject());
    return data.flush() ? QString() : data.errorString();
}

// Writes NAME-dark.png or NAME-light.png, and the map if somebody wants one.
inline QStringList arguments(const QString& program, const QString& data, const QString& at, const QString& mode, int width, const QString& plates, const QString& name, const QString& map = {}) {
    QStringList all{program, data, "--at", at, "--mode", mode, "--draw", name, "--width", QString::number(std::max(least, width))};
    if (!map.isEmpty()) all << "--map" << map;
    if (QFileInfo(plates).isDir()) all << "--plates" << plates;
    return all;
}
} // namespace figure
