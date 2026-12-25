#include "ray.h"
// All that this folder takes from Ray's sources, but for the prompt in main.cpp.
#include "../../src/apps/ray/commands.h"
#include "../../src/apps/ray/scene_files.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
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
static const QString question = "is-the-scene-there";
void Ray::probe() {
    ready = false;
    process->write(QJsonDocument(QJsonArray{question}).toJson(QJsonDocument::Compact) + "\n");
}

// Ray prints a lot while it starts. An answer is what follows a command.
void Ray::hear(const QString& text) {
    static const QString no = "Rejected scene command: ";
    if (text.startsWith(no) && text.contains(question)) {
        ready = true;
        return said("Ray shows " + QFileInfo(scene).completeBaseName() + ".");
    }
    if (text.startsWith(no)) return refused(text.mid(no.size()));
    printed(text);
    if (asked.isValid() && asked.elapsed() < 1000 && !text.isEmpty()) said(text);
}

void Ray::start() {
    asked.invalidate();
    process = child([this](const QString& text) { hear(text); }, [this](const QString& how) {
        said("Ray " + how);
        changed("running", false);
    });
    process->start(program, {"--view", "--control-stdin", "--scene", scene});
    probe();
    changed("running", true);
}

QString Ray::run(const QString& typed) {
    const auto [args, wrong] = commands::parse(typed);
    if (!wrong.isEmpty()) return wrong;
    if (const auto why = commands::refusal(args); !why.isEmpty()) return why;
    if (args[0] == "scene" && args.size() > 1) {
        const auto next = findScene(args[1].toString(), QDir(QStringLiteral(RAY_SCENE_DIR)));
        if (next.file.isEmpty()) return next.problem;
        scene = next.file;
        names.clear();
        static const QRegularExpression form(R"re(^\s*\(viewpoint\s+([^\s()"]+))re", QRegularExpression::MultilineOption);
        if (QFile file(scene); file.open(QIODevice::ReadOnly))
            for (auto all = form.globalMatch(QString::fromUtf8(file.readAll())); all.hasNext();) names << all.next().captured(1);
        names << "home";
        changed("places", QJsonArray::fromStringList(names));
        if (!running()) return start(), QString();
    }
    if (scene.isEmpty()) return "Ray is not here. scene NAME starts it.";
    // It reads what waits for it once the scene shows.
    if (!running()) start();
    const bool other = args[0] == "scene" && args.size() > 1;
    if (!ready) said("Ray is still loading, and does this once its scene shows.");
    else if (!other) asked.start();
    process->write(QJsonDocument(args).toJson(QJsonDocument::Compact) + "\n");
    if (other) probe();
    return {};
}

// A jump. A flight there would only need another word here.
QString Ray::go(const QString& place) { return run("viewpoint " + place); }

bool Ray::knows(const QString& word) { return commands::find(word); }
QStringList Ray::words() { return commands::names(); }
QString Ray::help(const QString& about) { return commands::help(about.isEmpty() ? "help" : "help " + about, 100).trimmed(); }
std::pair<std::string, std::vector<std::string>> Ray::complete(const std::string& typed) { return commands::complete(typed); }
