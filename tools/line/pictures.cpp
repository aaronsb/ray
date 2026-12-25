#include "pictures.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>
#include <unistd.h>
#ifdef Q_OS_LINUX
#include <csignal>
#include <sys/prctl.h>
#endif

namespace {
constexpr int most = 4;       // programs at once, so that Ray keeps its frames
constexpr int enough = 400;   // drawn pictures that are kept, of 150 KB each

QByteArray json(const QJsonArray& a) { return QJsonDocument(a).toJson(QJsonDocument::Compact); }

// Whether a picture of the one fits the other. What only one of them has does not count.
bool alike(const QJsonObject& now, const QJsonObject& then) {
    if (then.isEmpty()) return false;
    for (const char* name : {"class", "mass", "light", "water", "white", "temperature"}) {
        if (!now[name].isObject() || !then[name].isObject()) continue;
        const auto a = now[name].toObject().value("value"), b = then[name].toObject().value("value");
        const double wide = std::max(.01 * std::abs(b.toDouble()), QString(name) == "white" ? .005 : 1e-12);
        if (a.isDouble() && b.isDouble() ? std::abs(a.toDouble() - b.toDouble()) > wide : a != b) return false;
    }
    return true;
}

// All that tools/plate draws a body from: itself, its rings, and of its star the seed, the age and the color.
QString keyOf(const QJsonObject& body, const QJsonArray& bodies) {
    QJsonArray from{body};
    for (const auto& b : bodies) {
        const auto o = b.toObject();
        if (o["kind"] == "star") from << o["seed"] << o["age"] << o["color"];
        if (o["kind"] == "ring" && o["parent"] == body["id"]) from << o;
    }
    return QCryptographicHash::hash(json(from), QCryptographicHash::Sha1).toHex();
}
} // namespace

Pictures::Pictures(const QString& own) : own(own) { QDir(own).mkpath("plates"), QDir(own).mkpath("drawn"); }

// Either one folder, or below it one or more for a system: 190 and 190-dim for
// one with that number in its name.
QStringList Pictures::foldersOf(const QString& seed) const {
    QStringList all;
    if (given.isEmpty()) return all;
    const auto number = QRegularExpression("\\d+").match(QFileInfo(seed).completeBaseName()).captured();
    if (!number.isEmpty())
        for (const auto& name : QDir(given).entryList({number, number + "-*"}, QDir::Dirs, QDir::Name)) all << given + "/" + name;
    return all.isEmpty() ? QStringList{given} : all;
}

QString Pictures::folder(const QString& seed, const QJsonArray& bodies, const QStringList& same, const QString& at) {
    if (given.isEmpty() && program.isEmpty()) return {};
    QHash<QString, QString> files; // by id
    // A folder says in its system.jsonl how the bodies were that it shows. A
    // picture fits a body that is like that now, to 1 %. Without such a file it
    // fits the bodies of which nobody has stated anything.
    for (const auto& from : foldersOf(seed)) {
        QHash<QString, QJsonObject> shown;
        QFile data(from + "/system.jsonl");
        const bool says = data.open(QIODevice::ReadOnly);
        while (says && !data.atEnd())
            if (const auto o = QJsonDocument::fromJson(data.readLine()).object(); o.contains("id")) shown[o["id"].toString()] = o;
        for (const auto& b : bodies) {
            const auto now = b.toObject();
            const auto id = now["id"].toString();
            const QFileInfo picture(from + "/" + id + ".png");
            if (files.contains(id) || id.contains('/') || !picture.isFile() || (says ? !alike(now, shown.value(id)) : !same.contains(id))) continue;
            files[id] = picture.filePath();
        }
    }
    std::vector<Wish> wishes;
    QHash<QString, QString> parents;
    for (const auto& b : bodies) parents[b.toObject()["id"].toString()] = b.toObject()["parent"].toString();
    if (!program.isEmpty())
        for (const auto& b : bodies) {
            const auto o = b.toObject();
            const auto id = o["id"].toString();
            if (files.contains(id) || id.contains('/') || o["kind"] == "ring" || !o["class"].toObject()["value"].isString()) continue;
            const auto key = keyOf(o, bodies);
            if (kept.contains(key)) files[id] = file(key);
            else if (!failed.contains(key)) wishes.push_back({id, key});
        }
    const auto far = [&](const QString& id) { return id == at || id == first ? 0 : parents[id] == at ? 1 : parents[parents[id]] == at ? 2 : 3; };
    std::stable_sort(wishes.begin(), wishes.end(), [&](const Wish& a, const Wish& b) { return far(a.id) < far(b.id); });

    // Links that still fit stay, since somebody may be reading them.
    const QDir to(own + "/plates");
    for (const auto& old : to.entryInfoList(QDir::Files | QDir::System))
        if (const auto wanted = files.value(old.completeBaseName()); wanted.isEmpty() || old.symLinkTarget() != QFileInfo(wanted).absoluteFilePath()) QFile::remove(old.filePath());
    for (auto it = files.begin(); it != files.end(); ++it) QFile::link(QFileInfo(it.value()).absoluteFilePath(), to.filePath(it.key() + ".png"));
    draw(wishes, bodies);
    return to.path();
}

void Pictures::draw(const std::vector<Wish>& wishes, const QJsonArray& bodies) {
    // What is on the desk already goes on, if it is all that is missing.
    if (!wishes.empty() && !pending.isEmpty() && std::all_of(wishes.begin(), wishes.end(), [&](const Wish& w) { return pending.value(w.id) == w.key; })) return;
    stop();
    if (wishes.empty() || !watched()) return;
    while (kept.size() > std::max<qsizetype>(enough, 4 * bodies.size())) QFile::remove(file(kept.takeFirst()));
    desk = std::make_shared<QTemporaryDir>(own + "/desk-XXXXXX");
    QByteArray system;
    for (const auto& b : bodies) system += QJsonDocument(b.toObject()).toJson(QJsonDocument::Compact) + "\n";
    std::vector<QStringList> shares(std::min<size_t>(most, wishes.size()));
    for (size_t k = 0; k < wishes.size(); ++k) shares[k % shares.size()] << wishes[k].id, pending[wishes[k].id] = wishes[k].key;
    for (const auto& ids : shares) start(ids, system);
}

void Pictures::start(const QStringList& ids, const QByteArray& system) {
    hands.push_back(std::make_unique<QProcess>());
    auto* p = hands.back().get();
    p->setChildProcessModifier([] {
#ifdef Q_OS_LINUX
        prctl(PR_SET_PDEATHSIG, SIGTERM);
#endif
        [[maybe_unused]] const int n = nice(10);
    });
    const auto take = [this, p] {
        while (p->canReadLine()) {
            const auto id = QString::fromUtf8(p->readLine()).trimmed(), key = pending.value(id);
            if (key.isEmpty() || !QFile::rename(desk->filePath(id + ".png"), file(key))) continue;
            pending.remove(id), kept << key, arrived();
        }
    };
    QObject::connect(p, &QProcess::readyReadStandardOutput, p, take);
    // What it has not drawn by its end it cannot draw. It is not tried again.
    QObject::connect(p, &QProcess::finished, p, [this, p, ids, take] {
        take();
        for (const auto& id : ids)
            if (const auto key = pending.take(id); !key.isEmpty()) failed << key;
        if (const auto why = QString::fromUtf8(p->readAllStandardError()).trimmed(); !why.isEmpty()) trouble(why.section('\n', 0, 0));
    });
    QObject::connect(p, &QProcess::errorOccurred, p, [this, p](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart && !program.isEmpty()) program.clear(), pending.clear(), trouble("No pictures are drawn: " + p->errorString());
    });
    if (program.isEmpty()) return;
    p->start(program, QStringList{"--fill", desk->path()} + ids);
    p->write(system);
    p->closeWriteChannel();
}

void Pictures::stop() {
    // Nobody waits for them. The desk goes when the last one has let go of it.
    for (auto& p : hands) {
        p->disconnect();
        if (p->state() == QProcess::NotRunning) continue;
        p->kill();
        auto* gone = p.release();
        QObject::connect(gone, &QProcess::finished, gone, [gone, on = desk] { gone->deleteLater(); });
    }
    hands.clear(), pending.clear(), desk.reset();
}
