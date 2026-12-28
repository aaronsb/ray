// The file with what the driver has made of Ray's shaders: it comes back as it
// was, and anything foreign or damaged counts as not there.
#include "../src/apps/ray/pipeline_file.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <atomic>
#include <cstdio>
#include <thread>

static int wrong = 0;
static void check(bool good, const char* what) {
    if (!good) ++wrong, printf("WRONG: %s\n", what);
}
static const auto apart = [](const QByteArray&) -> QByteArray { check(false, "joined with nobody"); return {}; };

static QByteArray bytes(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}
static void put(const QString& path, const QByteArray& all) {
    QFile f(path);
    if (f.open(QIODevice::WriteOnly)) f.write(all);
}

int main() {
    QTemporaryDir home;
    const auto folder = home.path() + "/cache/ray"; // which is not there yet
    PipelineFile::Key key{0x1002, 0x744c, 7, {1, 2, 3}, "shaders"};
    const PipelineFile file(key, folder);
    check(file.read().data.isEmpty(), "no file yet");

    const QByteArray data(100000, 'x');
    const auto sum = file.write({data, {"a", "b"}, {}}, {}, apart);
    check(!sum.isEmpty(), "written");
    const auto back = file.read();
    check(back.data == data && back.names == QSet<QString>{"a", "b"} && back.sum == sum, "it comes back as it was");
    check(QDir(folder).entryList({"pipelines-*"}, QDir::Files).size() == 1, "no second file stays");

    // Another card, driver or set of shaders.
    for (int i = 0; i < 5; ++i) {
        auto other = key;
        if (i == 0) other.vendor = 1;
        if (i == 1) other.device = 1;
        if (i == 2) other.driver = 8;
        if (i == 3) other.cache[15] = 1;
        if (i == 4) other.shaders = "others";
        const PipelineFile theirs(other, folder);
        check(theirs.path() != file.path() && theirs.read().data.isEmpty(), "another key has a file of its own");
        put(theirs.path(), bytes(file.path()));
        check(theirs.read().data.isEmpty(), "a file under a wrong name does not count");
        QFile::remove(theirs.path());
    }

    // Each byte of the head, some of the rest, and every kind of cut.
    const auto good = bytes(file.path());
    int taken = 0;
    for (qsizetype at = 0; at < good.size(); at += at < 400 ? 1 : 997) {
        auto bad = good;
        bad[at] = char(bad[at] ^ 1);
        put(file.path(), bad);
        taken += !file.read().data.isEmpty();
    }
    for (qsizetype size : {qsizetype(0), qsizetype(5), qsizetype(20), qsizetype(60), good.size() / 2, good.size() - 1}) {
        put(file.path(), good.left(size));
        taken += !file.read().data.isEmpty();
    }
    check(!taken, "a damaged file is taken");
    check(!file.write({data, {"a"}, {}}, {}, apart).isEmpty() && file.read().data == data, "a damaged file is replaced");

    // Two Rays: the second adds to what the first has written.
    const auto join = [](const QByteArray& theirs) { return theirs + "+mine"; };
    const auto first = file.write({"first", {"a"}, {}}, file.read().sum, apart);
    const auto seen = file.write({"second", {"b"}, {}}, "older", join);
    check(file.read().data == "first+mine" && file.read().names == QSet<QString>{"a", "b"}, "both together");
    check(seen == file.read().sum && seen != first, "return the committed checksum after merging");

    check(file.write({"lost", {}, {}}, first, [](const auto&) { return QByteArray{}; }).isEmpty() &&
          file.read().sum == seen, "a failed merge leaves the previous snapshot intact");

    // Many at once, and nobody sees half a file.
    std::atomic<int> broken{0};
    std::vector<std::thread> crowd;
    for (int t = 0; t < 8; ++t)
        crowd.emplace_back([&, t] {
            for (int i = 0; i < 25; ++i) {
                if (t % 2) file.write({QByteArray(50000, char('a' + t)), {QString::number(t)}, {}}, "unknown", [&](const QByteArray& d) { return d; });
                else broken += file.read().data.isEmpty();
            }
        });
    for (auto& t : crowd) t.join();
    check(!broken, "half a file was read");

    // Files of other keys stay as long as there is room, the newest ones.
    const auto old = [&](int i) { return folder + QString("/pipelines-old%1.bin").arg(i); };
    for (int i = 0; i < 4; ++i) {
        QFile f(old(i));
        f.open(QIODevice::WriteOnly);
        f.resize(PipelineFile::roomForOld * 2 / 5); // two have room
        f.setFileTime(QDateTime::currentDateTime().addDays(-10 + i), QFileDevice::FileModificationTime);
    }
    file.write({"new", {}, {}}, file.read().sum, apart);
    check(!QFile::exists(old(0)) && !QFile::exists(old(1)) && QFile::exists(old(2)) && QFile::exists(old(3)), "the oldest go first");
    check(file.read().data == "new", "its own file stays");

    // The sum of the shaders follows their names and their content.
    const auto shaders = home.path() + "/shaders";
    QDir().mkpath(shaders);
    const auto firstShader = QByteArray::fromHex("0302230700000100000000000100000000000000");
    const auto nextShader = QByteArray::fromHex("0302230700000100000000000200000000000000");
    put(shaders + "/a.spv", firstShader), put(shaders + "/b.spv", firstShader), put(shaders + "/note.txt", "x");
    const ShaderCatalog started(shaders);
    const auto saved = started.code("a.spv");
    check(saved == firstShader && saved.constData() == started.code("a.spv").constData(), "shared module storage");
    put(shaders + "/note.txt", "y");
    check(ShaderCatalog(shaders).sum() == started.sum(), "only shaders count");
    put(shaders + "/b.spv", nextShader);
    check(ShaderCatalog(shaders).sum() != started.sum(), "a changed shader changes the sum");

    // Rebuild in place before a later scene needs b for the first time.
    QFile::remove(shaders + "/a.spv");
    put(shaders + "/new.spv", nextShader);
    check(started.code("a.spv") == saved && started.code("b.spv") == firstShader &&
          started.code("new.spv").isEmpty(), "an active renderer keeps one complete generation");
    put(shaders + "/short.spv", firstShader.left(8));
    put(shaders + "/partial.spv", firstShader + "x");
    put(shaders + "/invalid.spv", QByteArray(20, 'x'));
    const ShaderCatalog noDiskCache(shaders, false);
    check(noDiskCache.sum().isEmpty() && noDiskCache.code("b.spv") == nextShader &&
          noDiskCache.code("a.spv").isEmpty(), "a new renderer reads the new generation with caching off");
    check(noDiskCache.code("short.spv").isEmpty() && noDiskCache.code("partial.spv").isEmpty() &&
          noDiskCache.code("invalid.spv").isEmpty(), "incomplete SPIR-V never reaches Vulkan");

    printf("%d wrong\n", wrong);
    return wrong ? 1 : 0;
}
