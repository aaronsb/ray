#include "pipeline_file.h"
#include <QCryptographicHash>
#include <QDataStream>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QLockFile>
#include <QSaveFile>
#include <QStandardPaths>

namespace {
constexpr char magic[] = "Ray pipelines 1\n";
QByteArray sumOf(const QByteArray& a) { return QCryptographicHash::hash(a, QCryptographicHash::Sha256); }
} // namespace

QByteArray PipelineFile::Key::sum() const {
    QByteArray all;
    QDataStream out(&all, QIODevice::WriteOnly);
    out << vendor << device << driver;
    out.writeRawData(reinterpret_cast<const char*>(cache.data()), int(cache.size()));
    out << shaders;
    return sumOf(all);
}

QString PipelineFile::defaultFolder() { return QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + "/ray"; }

ShaderCatalog::ShaderCatalog(const QString& folder, bool fingerprint) {
    QCryptographicHash all(QCryptographicHash::Sha256);
    for (const auto& info : QDir(folder).entryInfoList({"*.spv"}, QDir::Files, QDir::Name)) {
        QFile shader(info.filePath());
        if (!shader.open(QIODevice::ReadOnly)) continue;
        const auto bytes = shader.readAll();
        // Skip incomplete files. Some shaders are optional for a particular
        // scene, so diagnose a missing module only when the scene needs it.
        if (shader.error() != QFile::NoError || bytes.size() != info.size() ||
            bytes.size() < 20 || bytes.size() % 4 || !bytes.startsWith("\x03\x02\x23\x07")) continue;
        modules.insert(info.fileName(), bytes);
        if (fingerprint) {
            all.addData(info.fileName().toUtf8());
            all.addData(sumOf(bytes));
        }
    }
    if (fingerprint) digest = all.result();
}

PipelineFile::PipelineFile(const Key& k, const QString& folder) : folder(folder), key(k.sum()) { file = folder + "/pipelines-" + QString::fromLatin1(key.left(8).toHex()) + ".bin"; }

PipelineFile::Content PipelineFile::read() const {
    QFile in(file);
    if (!in.open(QIODevice::ReadOnly) || in.size() > roomForOld + 4096 || in.read(sizeof(magic) - 1) != magic) return {};
    const auto sum = in.read(32), rest = in.readAll();
    if (sum.size() != 32 || sumOf(rest) != sum) return {};
    QDataStream from(rest);
    from.setVersion(QDataStream::Qt_6_0);
    QByteArray whose;
    Content content;
    from >> whose >> content.names >> content.data;
    if (from.status() != QDataStream::Ok || whose != key) return {};
    content.sum = sum;
    return content;
}

PipelineFile::Hold::Hold(const QString& folder) {
    QDir().mkpath(folder);
    auto* held = new QLockFile(folder + "/pipelines.lock");
    held->setStaleLockTime(30000);
    acquired = held->tryLock(5000);
    lock = held;
}
PipelineFile::Hold::~Hold() { delete static_cast<QLockFile*>(lock); }

QByteArray PipelineFile::put(const Content& now) const {
    QByteArray rest;
    QDataStream to(&rest, QIODevice::WriteOnly);
    to.setVersion(QDataStream::Qt_6_0);
    to << key << now.names << now.data;
    QSaveFile out(file); // a new file that takes the place of the old one at once
    if (!out.open(QIODevice::WriteOnly)) return {};
    const auto sum = sumOf(rest);
    out.write(magic, sizeof(magic) - 1);
    out.write(sum);
    out.write(rest);
    if (!out.commit()) return {};
    tidy();
    return sum;
}

void PipelineFile::tidy() const {
    qint64 room = roomForOld;
    for (const auto& old : QDir(folder).entryInfoList({"pipelines-*.bin"}, QDir::Files, QDir::Time)) { // the newest first
        if (old.filePath() == file) continue;
        room -= old.size();
        if (room < 0) QFile::remove(old.filePath());
    }
}
