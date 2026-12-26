// The command line over a generated system, as a program. It reads lines from
// the terminal, from a script and from a local socket, and tells everybody on
// that socket what changed, one JSON object on a line. Windows are programs of
// their own: they can end, or be ended, without this one.
#include "figure.h"
#include "line.h"
#include "looks.h"
#include "ray.h"
#include "screen.h"
#include "settings.h"
#include "coordinates.h"
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFileSystemWatcher>
#include <QJsonDocument>
#include <QLocalServer>
#include <QLocalSocket>
#include <QProcess>
#include <QRegularExpression>
#include <QSocketNotifier>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <cmath>
#include <csignal>
#include <memory>
#include <optional>
#include <unistd.h>

namespace {
QByteArray json(const QJsonObject& o) { return QJsonDocument(o).toJson(QJsonDocument::Compact) + "\n"; }
int wake[2]; // a signal arrives as a byte, since a handler may do little else
void stop(int) { [[maybe_unused]] const auto n = write(wake[1], "", 1); }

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

} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QCommandLineParser options;
    options.setApplicationDescription("A command line over a generated system. Type help. It works alone, and with the navigator and Ray in windows of their own.");
    options.addHelpOption();
    options.addPositionalArgument("system", "The system to begin with: a seed, or a file.", "[system]");
    const auto beside = QCoreApplication::applicationDirPath() + "/";
    options.addOptions({{"generator", "The program that makes a system (tools/system).", "file", beside + "system"},
                        {"neighborhood", "The program that makes up the stars around one (tools/neighborhood). Without it there are none.", "file", beside + "neighborhood"},
                        {"navigator", "Open the navigator's window at once."},
                        {"scene", "Open Ray with this scene at once.", "name"},
                        {"shown", "The body that Ray will show first. What changes there is told from the beginning.", "id"},
                        {"plates", "A folder with pictures of the bodies, as ID.png, or with one such folder for each system, named by its number.", "folder"},
                        {"settings", "The folder with what lasts from one time to the next: the file navigator, and mappings.", "folder", Settings::usual()},
                        {"plate", "The program that draws a picture of a body that has none (tools/plate).", "file"},
                        {"socket", "Where other programs can connect.", "file"},
                        {"json", "Print the lines that go to the socket, and not those for people."},
                        {"draw", "The program that draws the figure.", "file", QStringLiteral(LINE_ROOT "/tools/navigator/navigator.py")},
                        {"letters", "How large the letters in the navigator's history and line are.", "small,large", "1,2"},
                        {"window", "The program of the navigator's window.", "file", beside + "ray_navigator"},
                        {"ray", "The program of Ray.", "file", QStringLiteral(LINE_ROOT "/build/ray")}});
    options.process(app);

    Screen screen;
    Line line;
    const bool plain = options.isSet("json");
    bool refused = false, over = false; // over: nothing more comes on standard input
    line.shown = options.value("shown");
    Settings settings(options.value("settings"));
    line.settings = &settings;
    line.systems = QStringLiteral(LINE_ROOT "/tools/system");
    line.keepMappings(settings.folder() + "/mappings");
    line.readMappings = [&] { return Mappings(QStringLiteral(LINE_ROOT "/tools/line/mappings"), settings.folder() + "/mappings"); };
    // Soon after a change, and at the end.
    QTimer writing;
    writing.setSingleShot(true), writing.setInterval(400);
    const auto write = [&] {
        const auto was = settings.all();
        if (const auto why = settings.write(); !why.isEmpty() && line.tell) line.tell({{"said", "The settings are not kept: " + why}, {"from", "settings"}});
        if (settings.all() == was) return;
        // Somebody has edited the file meanwhile, and that counts from now on.
        if (line.tell) line.tell({{"changed", "settings"}, {"to", line.remembered()}});
        if (line.ray && settings.value("exposure") != was.value("exposure")) line.ray->expose();
    };
    writing.callOnTimeout(write);
    line.keep = [&] { writing.start(); };
    // The nearest stars, the brightest ones, and the center of the galaxy, from what the program prints.
    line.beyond = [&](quint64 seed) {
        QProcess run;
        run.start(options.value("neighborhood"), {QString::number(seed)});
        if (!run.waitForFinished(5000) || run.exitStatus() != QProcess::NormalExit || run.exitCode()) return run.kill(), run.waitForFinished(), QJsonArray();
        std::vector<QJsonObject> stars, chosen;
        QJsonArray signs;
        const auto sign = [&](const QString& name, const char* kind, const QJsonObject& of) { signs << QJsonObject{{"name", name}, {"kind", kind}, {"toward", of["toward"]}, {"distance", of["distance"]}, {"unit", "pc"}, {"origin", "made up"}}; };
        for (const auto& text : run.readAllStandardOutput().split('\n')) {
            const auto o = QJsonDocument::fromJson(text).object();
            if (o["kind"] == "galaxy center") sign("center of the galaxy", "galaxy", o);
            else if (o["kind"] == "star") stars.push_back(o);
        }
        const auto first = [&](const char* by) { // the three with the least of it
            const auto end = stars.begin() + std::min<std::ptrdiff_t>(3, std::ssize(stars));
            std::partial_sort(stars.begin(), end, stars.end(), [&](const auto& a, const auto& b) { return a[by].toDouble() < b[by].toDouble(); });
            for (auto s = stars.begin(); s != end; ++s)
                if (std::none_of(chosen.begin(), chosen.end(), [&](const auto& c) { return c["id"] == (*s)["id"]; })) chosen.push_back(*s);
        };
        first("magnitude"), first("distance");
        for (const auto& s : chosen) sign(s["class"].toString() + (s["giant"].toBool() ? " giant " : " star ") + s["id"].toString(), "star", s);
        return signs;
    };
    line.generate = [&](const QStringList& arguments, const QByteArray& input) {
        QProcess run;
        run.start(options.value("generator"), arguments + (arguments.contains("--rules") ? QStringList() : QStringList{"--with", "climate", "--with", "places"}));
        if (!run.waitForStarted()) return Line::Ran{1, {}, run.errorString().toUtf8()};
        run.write(input);
        run.closeWriteChannel();
        if (!run.waitForFinished(20000)) return run.kill(), run.waitForFinished(), Line::Ran{1, {}, "The generator takes too long."};
        const bool good = run.exitStatus() == QProcess::NormalExit && !run.exitCode();
        return Line::Ran{good ? 0 : 1, run.readAllStandardOutput(), run.readAllStandardError()};
    };

    QTemporaryDir own; // figures, and what belongs to them
    QDir(own.path()).mkdir("plates");
    const auto pictures = options.isSet("plates") ? QDir(options.value("plates")).absolutePath() : QString();
    // Either one folder, or below it one or more for a system: 190 and 190-dim
    // for one with that number in its name.
    const auto foldersOf = [&](const QString& seed) {
        QStringList all;
        const auto number = QRegularExpression("\\d+").match(QFileInfo(seed).completeBaseName()).captured();
        if (!number.isEmpty())
            for (const auto& name : QDir(pictures).entryList({number, number + "-*"}, QDir::Dirs, QDir::Name)) all << pictures + "/" + name;
        return all.isEmpty() ? QStringList{pictures} : all;
    };
    // A folder says in its system.jsonl how the bodies were that it shows. A
    // picture fits a body that is like that now, to 1 %. Without such a file it
    // fits the bodies of which nobody has stated anything.
    // The others are drawn one after another, the body that Ray shows first.
    QProcess drawer;
    QByteArray before; // the bodies of the last time. Looking elsewhere changes none
    QObject::connect(&drawer, &QProcess::readyReadStandardOutput, [&] {
        drawer.readAllStandardOutput();
        line.tell({{"changed", "plates"}, {"to", own.filePath("plates")}});
    });
    line.pictures = [&](const QString& seed, const QJsonArray& bodies, const QStringList& same) {
        if (pictures.isEmpty() && !options.isSet("plate")) return QString();
        const QDir to(own.filePath("plates"));
        QByteArray data;
        for (const auto& b : bodies) data += json(b.toObject());
        if (std::exchange(before, data) == data) return to.path();
        if (drawer.state() != QProcess::NotRunning) { // or it puts old pictures among the new ones
            drawer.blockSignals(true), drawer.kill(), drawer.waitForFinished();
            drawer.readAllStandardOutput(), drawer.blockSignals(false);
        }
        for (const auto& old : to.entryList(QDir::Files | QDir::System)) QFile::remove(to.filePath(old));
        for (const auto& from : pictures.isEmpty() ? QStringList() : foldersOf(seed)) {
            QMap<QString, QJsonObject> shown;
            QFile file(from + "/system.jsonl");
            const bool says = file.open(QIODevice::ReadOnly);
            while (says && !file.atEnd())
                if (const auto o = QJsonDocument::fromJson(file.readLine()).object(); o.contains("id")) shown[o["id"].toString()] = o;
            for (const auto& b : bodies) {
                const auto now = b.toObject();
                const auto id = now["id"].toString();
                const QFileInfo picture(from + "/" + id + ".png");
                if (id.contains('/') || !picture.isFile() || (says ? !alike(now, shown.value(id)) : !same.contains(id))) continue;
                QFile::link(picture.filePath(), to.filePath(id + ".png")); // the first one stays
            }
        }
        QStringList missing;
        for (const auto& b : bodies)
            if (const auto id = b.toObject().value("id").toString(); b.toObject().value("kind") != "ring" && !id.contains('/') && !to.exists(id + ".png")) id == line.shown ? missing.prepend(id) : missing.append(id);
        if (options.isSet("plate") && !missing.isEmpty()) {
            drawer.start(options.value("plate"), QStringList{"--fill", to.path()} + missing);
            drawer.write(data), drawer.closeWriteChannel();
        }
        return to.path();
    };
    // tools/looks says what a body looks like, in the words of a scene file.
    std::optional<Ray::Forms> known;
    const auto forms = [&] { return known ? *known : *(known = Ray::forms(options.value("ray"))); };
    // The bodies in its sky get their faces from tools/plate. A map has its name from what is in it, so
    // the scene is another one only if the map is.
    QHash<QByteArray, QString> maps;
    const auto unrolled = [&](const QJsonArray& bodies, const QString& of, int wide) {
        QByteArray data; // of the body, of what it circles, of its rings and of the star
        QString around;
        for (const auto& b : bodies) if (b.toObject()["id"] == of) around = b.toObject()["parent"].toString();
        for (const auto& v : bodies) {
            const auto b = v.toObject();
            if (b["id"] == of || b["kind"] == "star" || (b["kind"] == "ring" && (b["parent"] == of || b["parent"] == around)) || b["id"] == around) data += json(b);
        }
        const auto key = data + of.toUtf8() + QByteArray::number(wide);
        if (const auto known = maps.constFind(key); known != maps.constEnd()) return *known;
        QProcess run;
        run.start(options.value("plate"), {"--map", of, QString::number(wide)});
        run.write(data), run.closeWriteChannel();
        QString file;
        if (run.waitForFinished(10000) && run.exitStatus() == QProcess::NormalExit && !run.exitCode()) {
            const auto png = run.readAllStandardOutput();
            file = own.filePath("map-" + QCryptographicHash::hash(png, QCryptographicHash::Sha1).toHex().left(12) + ".png");
            if (QFile to(file); !to.exists() && !(to.open(QIODevice::WriteOnly) && to.write(png) == png.size() && to.flush())) file.clear();
        } else run.kill(), run.waitForFinished(); // an older plate knows no maps, and the body has one color
        return *maps.insert(key, file);
    };
    const auto placesOf = [](const looks::Scene& made) {
        auto all = Ray::places(made.text);
        if (!made.home) all.removeAll("home");
        return all;
    };
    line.places = [&](const QJsonArray& bodies, const QString& of) {
        const auto made = looks::scene(bodies, of, Ray::scenes(), {.names = true, .sky = forms().sky});
        return made.refused.isEmpty() ? placesOf(made) : QStringList();
    };
    int scenes = 0;
    QHash<QString, QString> written; // the file with this text and this snow
    line.scene = [&](const QJsonArray& bodies, const QString& of, const QString& place) -> Line::Scene {
        looks::Wish wish{.sky = forms().sky, .bare = forms().bare, .air = forms().air, .toward = forms().toward, .place = place};
        if (options.isSet("plate")) wish.map = [&](const QString& id, int wide) { return unrolled(bodies, id, wide); };
        if (const auto at = Coordinates::read(place)) wish.at = looks::Wish::At{at->latitude, at->longitude, at->orbit};
        const auto made = looks::scene(bodies, of, Ray::scenes(), wish);
        if (!made.refused.isEmpty()) return {{}, {}, {}, {}, made.refused};
        auto& file = written[made.text + made.snow + made.lights];
        if (file.isEmpty()) {
            const QDir to(own.filePath(QString("scene-%1").arg(++scenes)));
            QFile next(to.filePath(of + ".scene")), snow(to.filePath(looks::snowFile)), lights(to.filePath(looks::lightsFile));
            const auto write = [](QFile& f, const QString& text) { return f.open(QIODevice::WriteOnly) && f.write(text.toUtf8()) >= 0 && f.flush(); };
            if (!to.mkpath(".") || !write(next, made.text)) return {{}, {}, {}, {}, next.fileName() + ": " + next.errorString()};
            if (!made.snow.isEmpty() && !write(snow, made.snow)) return {{}, {}, {}, {}, snow.fileName() + ": " + snow.errorString()};
            if (!made.lights.isEmpty() && !write(lights, made.lights)) return {{}, {}, {}, {}, lights.fileName() + ": " + lights.errorString()};
            file = next.fileName();
        }
        Line::Scene out{file, made.ground, placesOf(made), made.said, {}};
        if (const auto& s = made.stand) out.spot = Ray::Goal{"there", Ray::Goal::Spot{s->planet, s->latitude, s->longitude, s->heading, s->pitch, s->height}};
        return out;
    };
    // What the words under a map say in short.
    line.surface = [&](const QJsonArray& bodies, const QString& of, QString& said) -> QString {
        QProcess run;
        run.start(QCoreApplication::applicationDirPath() + "/regions", {of});
        for (const auto& b : bodies) run.write(json(b.toObject()));
        run.closeWriteChannel();
        if (!run.waitForFinished(20000)) return run.kill(), run.waitForFinished(), "The map cannot be read: " + run.errorString() + ".";
        const auto o = QJsonDocument::fromJson(run.readAllStandardOutput()).object();
        if (o.isEmpty()) return "The map cannot be read: " + QString::fromUtf8(run.readAllStandardError()).trimmed();
        QStringList rows;
        for (const auto& r : o[o["reasons"].toArray().isEmpty() ? "says" : "reasons"].toArray()) rows << r.toString();
        said = rows.join('\n');
        return {};
    };
    int snapshots = 0;
    line.snapshot = [&](const QJsonObject& now, const QString& of, QString& png) -> QString {
        const auto name = own.filePath(QString("%1-%2").arg(++snapshots).arg(QString(of).replace('/', '_')));
        if (const auto why = figure::write(name + ".jsonl", now, of); !why.isEmpty()) return why;
        QProcess run;
        run.start("python3", figure::arguments(options.value("draw"), name + ".jsonl", now, of, "dark", screen.pictures ? screen.width() : 1280, name));
        if (!run.waitForFinished(20000)) return run.kill(), run.waitForFinished(), "The figure cannot be drawn: " + run.errorString();
        QFile::remove(name + ".jsonl"), QFile::remove(name + ".jsonl.back");
        if (run.exitCode()) return QString::fromUtf8(run.readAllStandardError()).trimmed().section('\n', -1);
        png = name + "-dark.png";
        return {};
    };

    // A body drawn large takes some seconds, and nobody waits for it.
    int paintings = 0;
    std::vector<std::unique_ptr<QProcess>> painters; // they end with this program
    if (options.isSet("plate")) line.paint = [&](const QJsonArray& bodies, const QString& of) -> QString {
        const auto png = own.filePath(QString("picture-%1.png").arg(++paintings));
        std::erase_if(painters, [](const auto& p) { return p->state() == QProcess::NotRunning; });
        auto* run = painters.emplace_back(std::make_unique<QProcess>()).get();
        run->setStandardOutputFile(png);
        QObject::connect(run, &QProcess::finished, [&line, run, png, of](int code, QProcess::ExitStatus how) {
            const auto words = QString::fromUtf8(run->readAllStandardError()).trimmed();
            if (code || how != QProcess::NormalExit) line.tell({{"refused", "The picture of " + of + " cannot be drawn. " + words.section('\n', -1)}, {"from", "picture"}});
            else line.tell({{"picture", png}, {"of", of}, {"plate", true}, {"text", (of + " " + words).trimmed()}});
        });
        run->start(options.value("plate"), {of, "900"});
        if (!run->waitForStarted()) return "The picture cannot be drawn: " + run->errorString();
        for (const auto& b : bodies) run->write(json(b.toObject()));
        run->closeWriteChannel();
        return {};
    };

    // Everybody on the socket gets all of it now, and each change later.
    QLocalServer server;
    std::vector<QLocalSocket*> listeners;
    const auto amount = [&] { return settings.value("lines").isEmpty() ? QString("summary") : settings.value("lines"); };
    // What a pane does shows once the hand rests, since a line that stands here stays.
    QTimer rests;
    rests.setSingleShot(true), rests.setInterval(700);
    QJsonObject moving;
    QString wrote;  // what somebody typed for the entry that begins, if it says something shorter
    QString inside; // the entry whose command speaks now: typed, or of a pane
    const auto print = [&](const QJsonObject& e) {
        const auto by = e["by"].toString();
        const bool faulty = e.contains("refused");
        if (!by.isEmpty() && !faulty && (amount() == "quiet" || (e["view"].toBool() && amount() != "all"))) return;
        auto text = !faulty && (e["open"].toBool() || amount() == "all") && e.contains("details") ? Entries::text(e) : Entries::line(e);
        if (!faulty && e.contains("details") && !e["open"].toBool() && amount() != "all") text += QString("   show %1").arg(e["id"].toInt());
        if (!by.isEmpty()) text = by + ": " + text;
        for (const auto& n : e["notes"].toArray()) text += (text.isEmpty() ? "" : "\n") + n.toString();
        if (!text.isEmpty()) screen.say(text);
    };
    rests.callOnTimeout([&] { print(std::exchange(moving, {})); });
    const auto answers = [&](const QJsonObject& e) {
        if (!e["done"].toBool()) return;
        if (!moving.isEmpty() && moving["id"] != e["id"]) rests.stop(), print(std::exchange(moving, {}));
        if (e["by"].toString().isEmpty()) return print(e);
        moving = e, rests.start();
    };
    const auto hear = [&](const QJsonObject& change) {
        for (auto* one : listeners) one->write(json(change));
        if (plain) printf("%s", json(change).constData()), fflush(stdout);
        if (change.contains("refused")) refused = true;
        if (change["changed"] == "at" || change["changed"] == "bodies") screen.where = line.here(); // before all that is printed below
        if (plain) return;
        const auto from = change["from"].toString();
        // At a terminal, entries stand for all that commands say. A script gets every answer whole.
        if (screen.typing && change.contains("entry")) {
            const auto e = change["entry"].toObject();
            wrote = e["typed"].toString();
            inside = e["done"].toBool() ? QString() : e["by"].toString().isEmpty() ? "typed" : "pane";
            return answers(e);
        }
        if (screen.typing && (change.contains("said") || change.contains("refused")) && (!inside.isEmpty() || (amount() == "quiet" && !change.contains("refused")))) return;
        if (screen.typing && change.contains("line") && inside == "pane") return;
        if (change.contains("line") && (from != "terminal" || !screen.typing)) screen.say("> " + change["line"].toString() + (from == "terminal" ? QString() : "   (" + from + ")"));
        else if (change.contains("line")) screen.say("> " + (wrote.isEmpty() ? change["line"].toString() : wrote));
        for (const char* key : {"said", "refused"})
            if (change.contains(key)) screen.say(change[key].toString());
        if (change.contains("picture")) {
            const auto png = change["picture"].toString();
            if (screen.pictures) screen.show(png);
            else screen.say(change["text"].toString() + "\n" + png);
        }
        if (change.contains("prompt")) !line.prompt().isEmpty() ? screen.say(line.prompt()) : screen.draw();
    };
    line.tell = hear;

    std::vector<std::unique_ptr<QProcess>> windows;
    Ray ray;
    line.ray = &ray;
    ray.program = options.value("ray");
    ray.exposure = [&] { return settings.value("exposure"); };
    const auto alone = [&] { // when the last window goes, and nobody can type
        const auto open = [](const auto& p) { return p && p->state() != QProcess::NotRunning; };
        return over && !ray.running() && std::none_of(windows.begin(), windows.end(), open);
    };
    const auto done = [&] {
        if (alone()) QTimer::singleShot(0, &app, &QCoreApplication::quit);
    };
    ray.printed = [&](const QString& text) { hear({{"ray", text}}); };
    ray.said = [&](const QString& text) { line.aside(text), hear({{"said", text}, {"from", "ray"}}), done(); };
    ray.refused = [&](const QString& why) { line.aside(why), hear({{"refused", why}, {"from", "ray"}}); };
    ray.loads = [&](const QJsonObject& how) { hear({{"changed", "loading"}, {"to", how}}), line.showing(); };
    ray.runs = [&](bool now) { hear({{"changed", "running"}, {"to", now}}), line.showing(); };
    line.watched = [&] { return std::any_of(listeners.begin(), listeners.end(), [](const auto* one) { return one->property("name") == "navigator"; }); };
    line.quit = [&] { QTimer::singleShot(0, &app, &QCoreApplication::quit); }; // once everybody has heard of it
    line.openNavigator = [&]() -> QString {
        if (!server.isListening()) return "There is no socket for it: " + server.errorString();
        windows.push_back(child({}, [&](const QString& how) { hear({{"said", "The navigator " + how}, {"from", "navigator"}}), done(); }));
        windows.back()->start(options.value("window"), {"--socket", server.fullServerName(), "--draw", options.value("draw"), "--letters", options.value("letters")});
        return {};
    };
    QFileSystemWatcher arrivals; // pictures may come one after another
    QTimer soon;
    soon.setSingleShot(true), soon.setInterval(150);
    soon.callOnTimeout([&] { before.clear(), line.renew(); });
    if (!pictures.isEmpty()) {
        arrivals.addPath(pictures);
        for (const auto& one : QDir(pictures).entryList(QDir::Dirs | QDir::NoDotAndDotDot)) arrivals.addPath(pictures + "/" + one);
    }
    QObject::connect(&arrivals, &QFileSystemWatcher::directoryChanged, &soon, [&] { soon.start(); });

    const auto folder = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    const auto name = options.isSet("socket") ? options.value("socket") : folder + QString("/ray-line-%1").arg(QCoreApplication::applicationPid());
    server.setSocketOptions(QLocalServer::UserAccessOption);
    if (!server.listen(name)) fprintf(stderr, "Nobody can connect to %s: %s\n", qPrintable(name), qPrintable(server.errorString()));
    int visitors = 0;
    QObject::connect(&server, &QLocalServer::newConnection, [&] {
        while (auto* one = server.nextPendingConnection()) {
            one->setProperty("name", QString("visitor %1").arg(++visitors));
            listeners.push_back(one);
            one->write(json(line.everything()));
            QObject::connect(one, &QLocalSocket::disconnected, [&, one] { std::erase(listeners, one), one->deleteLater(); });
            QObject::connect(one, &QLocalSocket::readyRead, [&, one] {
                while (one->canReadLine()) {
                    const auto raw = QString::fromUtf8(one->readLine());
                    const auto text = raw.trimmed();
                    if (raw.startsWith('\t')) { // Tab after this text. Only who asked hears the answer
                        auto to = raw.mid(1);
                        while (to.endsWith('\n') || to.endsWith('\r')) to.chop(1);
                        const auto [completed, offers] = line.complete(to.toStdString());
                        QJsonArray names;
                        for (const auto& name : offers) names << QString::fromStdString(name);
                        one->write(json({{"completed", QString::fromStdString(completed)}, {"of", to}, {"offers", names}}));
                        continue;
                    }
                    // The first line may say who is there.
                    if (!one->property("spoken").toBool() && text.startsWith("hello ")) one->setProperty("name", text.mid(6).left(40));
                    else if (text == "\x1b") line.cancel(one->property("name").toString());
                    else if (text.startsWith('@')) line.take(text.section(' ', 1), one->property("name").toString(), text.section(' ', 0, 0).mid(1));
                    else line.take(text, one->property("name").toString());
                    one->setProperty("spoken", true);
                }
                if (one->bytesAvailable() > 65536) one->abort();
            });
        }
    });

    line.remember(settings.read());
    if (const auto why = line.begin(options.positionalArguments().value(0, "1")); !why.isEmpty()) return fprintf(stderr, "%s\n", qPrintable(why)), 1;

    QByteArray typed;
    QSocketNotifier keyboard(STDIN_FILENO, QSocketNotifier::Read);
    screen.prompt.complete = [&](const std::string& text) { return line.complete(text); };
    const auto one = [&](const QString& text) {
        if (!text.trimmed().startsWith('#')) line.take(text, "terminal");
    };
    QObject::connect(&keyboard, &QSocketNotifier::activated, [&] {
        char bytes[4096];
        const auto n = read(STDIN_FILENO, bytes, sizeof bytes);
        if (n <= 0 || (screen.typing && n == 1 && bytes[0] == 4)) { // the end, or Ctrl+D
            keyboard.setEnabled(false), over = true;
            if (screen.typing || alone()) app.quit();
            return;
        }
        if (screen.typing) {
            if (n == 1 && bytes[0] == 27) return line.cancel("terminal");
            if (n == 1 && bytes[0] == 12) return printf("\x1b[H\x1b[2J"), screen.draw(); // Ctrl+L
            for (const auto& text : screen.prompt.type({bytes, size_t(n)})) one(QString::fromStdString(text));
            if (!screen.prompt.offers.empty()) {
                QStringList names;
                for (const auto& o : screen.prompt.offers) names << QString::fromStdString(o);
                screen.say(names.join("  "));
            }
            return screen.draw();
        }
        typed.append(bytes, n);
        for (int end; (end = int(typed.indexOf('\n'))) >= 0;) {
            const auto text = QString::fromUtf8(typed.left(end));
            typed.remove(0, end + 1);
            one(text);
        }
    });
    if (pipe(wake)) return 1;
    QSocketNotifier signals_(wake[0], QSocketNotifier::Read);
    QObject::connect(&signals_, &QSocketNotifier::activated, &app, &QCoreApplication::quit);
    for (const int s : {SIGINT, SIGTERM, SIGHUP}) signal(s, stop);
    signal(SIGPIPE, SIG_IGN);

    if (options.isSet("scene") && !line.take("scene " + options.value("scene"), "start")) return 1;
    if (options.isSet("navigator")) line.take("navigator", "start");
    if (!screen.early.isEmpty())
        for (const auto& text : screen.prompt.type(screen.early.toStdString())) one(QString::fromStdString(text));
    screen.draw();
    app.exec();
    for (auto& w : windows) end(*w);
    for (auto& p : painters) p->blockSignals(true), p->kill(), p->waitForFinished(); // nobody hears of them any more
    ray.leave();
    write();
    return refused && !screen.typing ? 1 : 0;
}
