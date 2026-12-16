#pragma once
#include <QDir>
#include <QFileInfo>
#include <algorithm>

inline QDir sceneRoot(const QString& file) {
    QDir root = QFileInfo(file).absoluteDir();
    const QDir bundled(QStringLiteral(RAY_SCENE_DIR));
    if (root.absolutePath().startsWith(bundled.absolutePath() + "/"))
        return bundled;
    return root;
}

// Same depth as Project. Exclude data-only libraries from playback.
inline QStringList playableScenes(const QDir& root) {
    QStringList files = root.entryList({"*.scene"}, QDir::Files, QDir::Name);
    for (const auto& name : root.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks)) {
        if (name == "assets" || name == "lib")
            continue;
        QDir folder(root.filePath(name));
        for (const auto& file : folder.entryList({"*.scene"}, QDir::Files, QDir::Name))
            files.append(name + "/" + file);
    }
    std::stable_sort(files.begin(), files.end(), [](const QString& a, const QString& b) {
        return QFileInfo(a).fileName() < QFileInfo(b).fileName();
    });
    return files;
}
