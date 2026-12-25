#pragma once
#include "closest.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <algorithm>
#include <map>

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
        return QFileInfo(a).completeBaseName() < QFileInfo(b).completeBaseName(); // pendant before pendant-tour
    });
    return files;
}

// What to type for each of some files: the name, and the folder too where two
// scenes have the same name.
inline QStringList sceneNames(const QStringList& files, const QStringList& all) {
    QStringList every, names;
    for (const auto& file : all) every.append(QFileInfo(file).completeBaseName().toLower());
    for (const auto& file : files) {
        const auto last = QFileInfo(file).completeBaseName();
        names.append(every.count(last.toLower()) > 1 ? file.chopped(6) : last);
    }
    return names;
}
inline QStringList sceneNames(const QDir& root) {
    const auto files = playableScenes(root);
    return sceneNames(files, files);
}

// The scene that somebody means: a file, or the name of one below the scene
// folder, with or without its folder and ending. A whole name wins over a part
// of one, as in ./play. When nothing is like the name, the answer has all of
// them, or `list` where something else shows them.
struct FoundScene {
    QString file, problem;
};
inline FoundScene findScene(const QString& name, const QDir& root, const QString& list = {}) {
    if (QFileInfo(name).isFile()) return {name, {}};
    const auto files = playableScenes(root);
    QStringList same, parts, names;
    for (const auto& file : files) {
        const auto whole = file.chopped(6), last = QFileInfo(file).completeBaseName();
        names.append(last);
        if (QStringList{file, whole, last, last + ".scene"}.contains(name, Qt::CaseInsensitive)) same.append(file);
        else if (!name.isEmpty() && last.contains(name, Qt::CaseInsensitive)) parts.append(file);
    }
    if (same.size() > 1) return {{}, "There is more than one scene " + name + ". Use one of " + same.join(", ") + "."};
    if (same.isEmpty()) same = parts;
    if (same.size() == 1) return {root.absoluteFilePath(same[0]), {}};
    if (same.size() > 1) return {{}, name + " could be " + sceneNames(same, files).join(" or ") + ". Give more of the name."};
    const auto near = closest(QFileInfo(name).completeBaseName(), names);
    const auto start = "There is no scene file and no scene " + name + " below " + root.absolutePath() + ".";
    return {{}, near.isEmpty() ? start + " " + (list.isEmpty() ? "The scenes are " + names.join(", ") + "." : list) : start + " Did you mean " + near.join(" or ") + "?"};
}

// The scenes by folder, each with the first line of its file, and a mark at the
// one that is open.
inline QString sceneList(const QDir& root, const QString& open, int width) {
    const auto files = playableScenes(root);
    const auto names = sceneNames(files, files);
    std::map<QString, QString> folders;
    const auto current = QFileInfo(open).canonicalFilePath();
    bool marked = false;
    for (int i = 0; i < files.size(); ++i) {
        const QFileInfo info(root.absoluteFilePath(files[i]));
        const bool here = !open.isEmpty() && info.canonicalFilePath() == current;
        marked |= here;
        QString about;
        if (QFile file(info.filePath()); file.open(QIODevice::ReadOnly)) about = QString::fromUtf8(file.readLine()).trimmed();
        about = about.startsWith(';') ? about.mid(1).trimmed() : QString();
        QString line = (here ? "* " : "  ") + names[i].leftJustified(24) + " " + about;
        if (line.size() > width) line = line.left(std::max(1, width - 1)) + QChar(0x2026);
        while (line.endsWith(' ')) line.chop(1);
        folders[QFileInfo(files[i]).path()] += line + "\n";
    }
    QString out;
    for (const auto& [folder, lines] : folders) out += (out.isEmpty() ? "" : "\n") + (folder == "." ? QString() : folder + "\n") + lines;
    if (!marked && !open.isEmpty()) out += "\nOpen: " + open + "\n";
    return out;
}
