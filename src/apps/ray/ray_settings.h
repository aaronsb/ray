#pragma once
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>

namespace ray_settings {
inline QJsonObject read() {
    auto root = qEnvironmentVariable("SPLATIVERSE_SETTINGS");
    if (root.isEmpty()) root = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/splativerse";
    QFile file(QDir(root).filePath("config.json"));
    if (!file.exists()) return {};
    if (file.open(QIODevice::ReadOnly)) {
        const auto doc = QJsonDocument::fromJson(file.readAll());
        if (doc.isObject()) return doc.object().value("ray").toObject();
    }
    qWarning("Cannot read Ray settings from %s, using defaults", qPrintable(file.fileName()));
    return {};
}

inline QString screenshotDirectory() {
    const auto path = read().value("screenshotDirectory").toString();
    if (!path.isEmpty()) return path;
    auto pictures = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    if (pictures.isEmpty()) pictures = QDir::home().filePath("Pictures");
    return QDir(pictures).filePath("Screenshots");
}
}
