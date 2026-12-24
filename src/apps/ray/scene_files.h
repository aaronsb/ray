#pragma once
#include "closest.h"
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

// The scene that somebody means: a file, or the name of one below the scene
// folder, with or without its folder and ending.
struct FoundScene {
    QString file, problem;
};
inline FoundScene findScene(const QString& name, const QDir& root) {
    if (QFileInfo(name).isFile()) return {name, {}};
    const auto files = playableScenes(root);
    QStringList same, names;
    for (const auto& file : files) {
        const auto whole = file.chopped(6), last = QFileInfo(file).completeBaseName();
        names.append(last);
        if (QStringList{file, whole, last, last + ".scene"}.contains(name, Qt::CaseInsensitive)) same.append(file);
    }
    if (same.size() == 1) return {root.absoluteFilePath(same[0]), {}};
    if (same.size() > 1) return {{}, "There is more than one scene " + name + ". Use one of " + same.join(", ") + "."};
    const auto near = closest(QFileInfo(name).completeBaseName(), names);
    const auto start = "There is no scene file and no scene " + name + " below " + root.absolutePath() + ".";
    return {{}, near.isEmpty() ? start + " The scenes are " + names.join(", ") + "." : start + " Did you mean " + near.join(" or ") + "?"};
}
