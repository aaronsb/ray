#pragma once
#include "letters.h"
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QStringList>
#include <algorithm>

// How the navigator (tools/navigator) is asked for a figure. The window and the
// command line both draw this way, so a snapshot is the figure of the window.
namespace figure {
constexpr int least = 960; // pixels, the narrowest one

// A system with a title of its own keeps it.
inline QString title(const QJsonObject& now) {
    const auto name = QFileInfo(now["seed"].toString()).fileName();
    static const QRegularExpression numbered("^(?:kept-)?(\\d+)(?:\\.jsonl)?$");
    auto title = numbered.match(name).hasMatch() ? "Seed " + numbered.match(name).captured(1) : name;
    for (const auto& o : now["about"].toArray()) // the last one counts
        if (const auto own = o.toObject().value("title").toString(); !own.isEmpty()) title = own;
    return title;
}

// What the line says there is, as the file that the navigator reads, and beside
// it the bodies that the filter lets step back. The one at the left never does.
inline QString write(const QString& path, const QJsonObject& now, const QString& at) {
    if (now["passing"].isArray()) {
        QFile back(path + ".back");
        if (!back.open(QIODevice::WriteOnly)) return back.errorString();
        const auto passing = now["passing"].toArray();
        for (const auto& b : now["bodies"].toArray())
            if (const auto id = b.toObject().value("id").toString(); id != at && !passing.contains(id)) back.write(id.toUtf8() + "\n");
    }
    QFile data(path);
    if (!data.open(QIODevice::WriteOnly)) return data.errorString();
    const auto add = [&](const QJsonObject& o) { data.write(QJsonDocument(o).toJson(QJsonDocument::Compact) + "\n"); };
    add({{"title", title(now)}});
    for (const char* key : {"about", "bodies"})
        for (const auto& o : now[key].toArray()) add(o.toObject());
    return data.flush() ? QString() : data.errorString();
}

// Writes NAME-dark.png or NAME-light.png, and the map if somebody wants one.
inline QStringList arguments(const QString& program, const QString& data, const QJsonObject& now, const QString& at, const QString& mode, int width, const QString& name, const QString& map = {}) {
    QStringList all{program, data, "--at", at, "--mode", mode, "--draw", name, "--width", QString::number(std::max(int(std::ceil(least * letters::size)), width)), "--size", QString::number(letters::size)};
    if (!map.isEmpty()) all << "--map" << map;
    if (const auto plates = now["plates"].toString(); QFileInfo(plates).isDir()) all << "--plates" << plates;
    if (now["passing"].isArray()) all << "--back" << data + ".back";
    if (const double from = now["from"].toDouble(); from > 0 && at == now["at"]) all << "--from" << QString::number(from);
    return all;
}
// The program that draws ends with its input.
inline void end(QProcess& drawing) {
    drawing.disconnect(), drawing.closeWriteChannel();
    if (drawing.state() != QProcess::NotRunning && !drawing.waitForFinished(300)) drawing.kill(), drawing.waitForFinished();
}
} // namespace figure
