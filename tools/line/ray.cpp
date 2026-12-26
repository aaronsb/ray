#include "ray.h"
// All that this folder takes from Ray's sources, but for the prompt in main.cpp.
#include "../../src/apps/ray/commands.h"
#include "../../src/apps/ray/scene_files.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QFile>
#include <QRegularExpression>
#include <algorithm>
#include <csignal>
#ifdef Q_OS_LINUX
#include <sys/prctl.h>
#endif

std::unique_ptr<QProcess> child(std::function<void(const QString&)> heard, std::function<void(const QString&)> ended) {
    auto process = std::make_unique<QProcess>();
    auto* p = process.get();
    p->setProcessChannelMode(heard ? QProcess::MergedChannels : QProcess::ForwardedChannels);
#ifdef Q_OS_LINUX
    p->setChildProcessModifier([] { prctl(PR_SET_PDEATHSIG, SIGTERM); });
#endif
    if (heard) QObject::connect(p, &QProcess::readyReadStandardOutput, [p, heard] {
        while (p->canReadLine()) heard(QString::fromUtf8(p->readLine()).trimmed());
    });
    QObject::connect(p, &QProcess::errorOccurred, [p, ended](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) ended("could not start: " + p->errorString());
    });
    QObject::connect(p, &QProcess::finished, [p, heard, ended](int code, QProcess::ExitStatus status) {
        if (const auto rest = heard ? QString::fromUtf8(p->readAll()).trimmed() : QString(); !rest.isEmpty()) heard(rest);
        ended(status == QProcess::CrashExit ? "has crashed." : code ? QString("has ended with code %1.").arg(code) : "has ended.");
    });
    return process;
}

void end(QProcess& p) {
    if (p.state() == QProcess::NotRunning) return;
    p.disconnect();
    p.terminate();
    if (!p.waitForFinished(10000)) p.kill(), p.waitForFinished();
}

Ray::~Ray() { leave(); }
void Ray::leave() {
    if (process) end(*process);
}

// Ray reads commands only once its scene shows. So the first one is a word that
// it does not know, and when it says so, the scene is there.
static const QString question = "is-the-scene-there", no = "Rejected scene command: ";
void Ray::probe() {
    ready = false, ++unanswered;
    process->write(QJsonDocument(QJsonArray{question}).toJson(QJsonDocument::Compact) + "\n");
    expose();
}

void Ray::expose(bool asked) {
    said_ = Nothing, aloud = asked;
    const auto wanted = running() && exposure ? exposure() : QString();
    if (wanted.isEmpty()) return;
    QJsonArray command{"exposure", wanted.section(' ', 0, 0)};
    command << (wanted.contains(' ') ? wanted.section(' ', 1).toDouble() : 0.);
    said_ = Modes, tell(command);
}

// Ray's own answer decides what it can do. In a room there is no exposure at all.
bool Ray::exposed(const QString& text) {
    if (said_ == Nothing) return false;
    if (text.startsWith("The exposure is ")) return said_ = Nothing, true;
    if (!text.startsWith(no) || text.contains(question)) return false;
    const auto wanted = exposure ? exposure() : QString();
    if (text.contains(" works only ")) {
        said_ = Nothing;
        if (aloud) said("Ray keeps it for a scene with a sky: " + text.mid(no.size()));
    } else if (said_ == Modes && !wanted.isEmpty()) {
        said_ = Older, tell(QJsonArray{"exposure", wanted.contains(' ') ? wanted.section(' ', 1).toDouble() : 0., !wanted.startsWith("fixed")});
        if (wanted.startsWith("camera")) said("This Ray has no camera of its own, and adapts like the eye.");
    } else return said_ = Nothing, false;
    return true;
}
QString Ray::lacks(const QString& setting, const QString& value) {
    return setting == "mapping" && !value.isEmpty() && value != "eye" ? "Ray cannot draw other light yet, and shows what an eye sees." : QString();
}

// Ray prints a lot while it starts. An answer is what follows a command.
void Ray::hear(const QString& text) {
    if (text.startsWith(no) && text.contains(question)) {
        if (--unanswered > 0) return; // another scene comes after this one
        ready = true;
        if (!stays) said("Ray shows " + QFileInfo(scene).completeBaseName() + ".");
        if (!next.file.isEmpty()) show(next.file, next.to, next.stay);
        else finish(stays ? "refused" : "shows");
        return;
    }
    if (locating) {
        static const QRegularExpression address("^(?:Copied|The address is) (.+)$");
        const auto found = address.match(text);
        if (found.hasMatch() || text.startsWith(no)) return open(found.captured(1));
    }
    if (felt(text)) return;
    if (exposed(text)) return printed(text);
    if (text.startsWith(no)) {
        if (!ready && text.contains(scene)) stays = true;
        if (text.contains("address") || text.contains("planet")) landing.reset(); // the spot itself was refused
        return refused(text.mid(no.size()));
    }
    if (text.contains("error", Qt::CaseInsensitive)) trouble = text;
    printed(text);
    if (asked.isValid() && asked.elapsed() < 1000 && !text.isEmpty()) said(text);
}

void Ray::tell(const QJsonArray& command) { process->write(QJsonDocument(command).toJson(QJsonDocument::Compact) + "\n"); }
void Ray::write(const QStringList& words) { tell(QJsonArray::fromStringList(words)); }

void Ray::show(const QString& file, const Goal& to, bool stay) {
    // Once it is lost where somebody stands, it stays lost.
    next = {file, to, stay && !landing && (next.file.isEmpty() || next.stay)};
    if (!running()) return open();
    if (!ready || locating) return;
    if (!next.stay) return open();
    locating = true;
    write({"copy-address"});
}

QJsonObject Ray::loading() const {
    return since.isValid() ? QJsonObject{{"of", QFileInfo(scene).completeBaseName()}, {"for", since.elapsed()}} : QJsonObject();
}
void Ray::begin(const QString& file) {
    if (!since.isValid()) since.start();
    scene = file, stays = false;
    loads(loading());
}
void Ray::finish(const QString& how) {
    if (!since.isValid()) return;
    auto end = loading();
    end.remove("for"), end["done"] = how;
    since.invalidate();
    loads(end);
}

// Without an address the camera goes to the named place.
void Ray::open(const QString& address) {
    const auto [file, to, stay] = std::exchange(next, {});
    locating = false, landing.reset();
    begin(file);
    if (running()) write({"scene", scene}), probe();
    else start();
    address.isEmpty() ? arrive(to) : write({"goto", address});
}

QStringList Ray::places(const QString& text) {
    static const QRegularExpression form(R"re(^\s*\(viewpoint\s+([^\s()"]+))re", QRegularExpression::MultilineOption);
    QStringList names;
    for (auto all = form.globalMatch(text); all.hasNext();) names << all.next().captured(1);
    return names << "home";
}

void Ray::start() {
    asked.invalidate(), locating = false, landing.reset(), trouble.clear(), unanswered = probing = 0;
    process = child([this](const QString& text) { hear(text); }, [this](const QString& how) {
        said("Ray " + how + (how.contains("code") && !trouble.isEmpty() ? " It said: " + trouble : QString()));
        next = {}, locating = false;
        finish(how);
        runs(false);
    });
    if (!walking) walking = walks(program);
    process->start(program, QStringList{"--view", "--control-stdin"} << (*walking ? QStringList{"--walk"} : QStringList()) << "--scene" << scene);
    probe();
    said("Ray starts.");
    runs(true);
}

QString Ray::run(const QString& typed) {
    said_ = Nothing; // what comes now answers this
    const auto [args, wrong] = commands::parse(typed);
    if (!wrong.isEmpty()) return wrong;
    if (const auto why = commands::refusal(args); !why.isEmpty()) return why;
    if (args[0] == "goto" || args[0] == "viewpoint" || args[0] == "scene") landing.reset(); // somebody wants to be elsewhere
    if (args[0] == "scene" && args.size() > 1) {
        const auto found = findScene(args[1].toString(), QDir(QStringLiteral(RAY_SCENE_DIR)));
        if (found.file.isEmpty()) return found.problem;
        next = {}, locating = false;
        begin(found.file);
        if (!running()) return start(), QString();
    }
    if (scene.isEmpty()) return "Ray is not here. scene NAME starts it.";
    // It reads what waits for it once the scene shows.
    const bool here = running();
    if (!here) begin(scene), start();
    const bool other = args[0] == "scene" && args.size() > 1;
    if (here && !ready) said("Ray does this once it has loaded.");
    else if (!other) asked.start();
    process->write(QJsonDocument(args).toJson(QJsonDocument::Compact) + "\n");
    if (other) probe();
    return {};
}

// A jump. A flight there would only need another word here.
QString Ray::go(const Goal& to) {
    if (!next.file.isEmpty()) next.to = to;
    if (!to.spot) return run("viewpoint " + to.name);
    if (!next.file.isEmpty()) return {};
    if (!ready) said("Ray does this once it has loaded.");
    said_ = Nothing, arrive(to);
    return {};
}

void Ray::arrive(const Goal& to) {
    landing.reset();
    write({"viewpoint", to.name});
    if (!to.spot) return;
    landing = Landing{*to.spot};
    if (to.spot->height) return landing->surface = to.spot->height, land();
    feel(-1000); // the deepest that an address can be
}

static const QString ground = "is-this-the-ground";
constexpr double eye = 2, overSea = 30, sure = .2; // meters
static QString addressOf(const Ray::Goal::Spot& at, double height) {
    return at.planet + QString("@%1,%2,%3,%4,%5").arg(at.latitude, 0, 'f', 7).arg(at.longitude, 0, 'f', 7).arg(height, 0, 'f', 2).arg(at.heading, 0, 'f', 2).arg(at.pitch, 0, 'f', 2);
}
void Ray::feel(double height) {
    landing->probe = height, landing->surface.reset(), ++probing;
    write({"goto", addressOf(landing->at, height)}), write({ground});
}

bool Ray::felt(const QString& text) {
    static const QRegularExpression deep("^This address is ([\\d.]+) (m|km) below the (ground|surface of the sea)");
    if (text.startsWith(no) && text.contains(ground)) {
        const bool last = --probing == 0;
        if (landing) last ? land() : landing->surface.reset(); // what was said before was about another spot
        return true;
    }
    const auto m = deep.match(text);
    if (!m.hasMatch() || !probing) return false;
    if (!landing) return true; // somebody went elsewhere meanwhile
    const double unit = m.captured(2) == "km" ? 1000 : 1;
    landing->surface = landing->probe + m.captured(1).toDouble() * unit, landing->sea = m.captured(3) != "ground";
    landing->rough = m.captured(1).contains('.') ? unit / 10 : unit;
    return true;
}

void Ray::land() {
    const auto at = landing->at;
    const auto surface = landing->surface;
    if (at.height) return landing.reset(), write({"goto", addressOf(at, *at.height)});
    if (!surface) {
        landing.reset(), write({"goto", addressOf(at, 9000)});
        return said("Ray does not say how high the ground is there, so the camera stands above all mountains.");
    }
    if (landing->rough > sure) return feel(std::max(-1000., *surface - 500)); // from nearby it says more digits
    const bool sea = landing->sea;
    landing.reset(), write({"goto", addressOf(at, *surface + (sea ? overSea : eye))});
    if (sea) said(QString("There is sea. The camera is %1 m above the water.").arg(overSea));
}

Ray::Forms Ray::forms(const QString& program) {
    QProcess ask;
    ask.start(program, {"--forms"});
    if (!ask.waitForStarted(2000)) return {};
    ask.closeWriteChannel();
    if (!ask.waitForFinished(3000)) return ask.kill(), ask.waitForFinished(), Forms{};
    bool light = false, far = false, bare = false, toward = false, air = false;
    for (const auto& line : QString::fromUtf8(ask.readAllStandardOutput()).split('\n')) {
        const auto words = line.split(' ', Qt::SkipEmptyParts);
        light |= words.value(0) == "distant" && words.contains("light"), far |= words.value(0) == "far-lights";
        toward |= words.value(0) == "sun" && words.contains("toward");
        air |= words.value(0) == "planet" && words.contains("air");
        bare |= words.value(0) == "planet" && words.contains("bare") && words.contains("ice");
    }
    return ask.exitCode() ? Forms{} : Forms{light && far, toward, bare, air};
}

bool Ray::walks(const QString& program) {
    QProcess ask;
    ask.start(program, {"--help"});
    if (!ask.waitForStarted(2000)) return false;
    ask.closeWriteChannel();
    if (!ask.waitForFinished(3000)) return ask.kill(), ask.waitForFinished(), false;
    static const QRegularExpression option("^\\s*--walk\\b", QRegularExpression::MultilineOption);
    return !ask.exitCode() && option.match(QString::fromUtf8(ask.readAllStandardOutput())).hasMatch();
}

QString Ray::scenes() { return QStringLiteral(RAY_SCENE_DIR); }
QStringList Ray::scenesHere() {
    QStringList all;
    for (const auto& name : commands::complete("scene ").second) all << QString::fromStdString(name);
    return all;
}
bool Ray::knows(const QString& word) { return commands::find(word); }
QStringList Ray::words() { return commands::names(); }
QString Ray::help(const QString& about) { return commands::help(about.isEmpty() ? "help" : "help " + about, 100).trimmed(); }
std::pair<std::string, std::vector<std::string>> Ray::complete(const std::string& typed) { return commands::complete(typed); }
