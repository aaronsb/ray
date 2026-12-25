// Starts Ray and the navigator, each with a window of its own, and passes
// lines between them. One of them can end, or be ended, without the other.
// Lines are JSON. The navigator sends {"ray":["viewpoint","coast"]}, and gets
// {"running":true,"scene":"continents","viewpoints":["coast"]} and {"said":"..."}.
#include "commands.h"
#include "scene_files.h"
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QSocketNotifier>
#include <QTimer>
#include <csignal>
#include <functional>
#include <unistd.h>
#ifdef Q_OS_LINUX
#include <sys/prctl.h>
#endif

namespace {
void say(const QString& text) { printf("%s\n", qPrintable(text)), fflush(stdout); }
QByteArray line(const QJsonObject& o) { return QJsonDocument(o).toJson(QJsonDocument::Compact) + "\n"; }

// A program with a window. Each line that it prints goes to `heard`.
struct Child {
    QString name, program;
    QStringList arguments;
    std::function<void(const QByteArray&)> heard;
    std::function<void()> changed;
    QProcess process;
    bool ending = false; // by us, so nobody has to hear of it

    Child(QString n, std::function<void(const QByteArray&)> h) : name(std::move(n)), heard(std::move(h)) {
        process.setProcessChannelMode(QProcess::ForwardedErrorChannel);
#ifdef Q_OS_LINUX
        // If this program is killed, its windows go too.
        process.setChildProcessModifier([] { prctl(PR_SET_PDEATHSIG, SIGTERM); });
#endif
        QObject::connect(&process, &QProcess::readyReadStandardOutput, [this] {
            while (process.canReadLine()) heard(process.readLine());
        });
        QObject::connect(&process, &QProcess::errorOccurred, [this](QProcess::ProcessError e) {
            if (e != QProcess::FailedToStart) return;
            say(name + " could not start: " + process.errorString());
            changed();
        });
        QObject::connect(&process, &QProcess::finished, [this](int code, QProcess::ExitStatus status) {
            if (const auto rest = process.readAll(); !rest.isEmpty()) heard(rest);
            if (!ending) say(status == QProcess::CrashExit ? name + " has crashed." : code ? QString("%1 has ended with code %2.").arg(name).arg(code) : name + " has ended.");
            changed();
        });
    }
    bool running() const { return process.state() != QProcess::NotRunning; }
    void start() { process.start(program, arguments); }
    void end() {
        if (!running()) return;
        ending = true;
        process.terminate();
        if (!process.waitForFinished(10000)) process.kill(), process.waitForFinished();
    }
};

int wake[2]; // a signal arrives as a byte, since a handler may do little else
void stop(int) { [[maybe_unused]] const auto n = write(wake[1], "", 1); }
} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QCommandLineParser options;
    options.setApplicationDescription("Ray and the navigator, side by side. Type help for the commands of Ray, and windows to open again what was closed.");
    options.addHelpOption();
    const auto beside = QCoreApplication::applicationDirPath() + "/";
    options.addPositionalArgument("scene", "The scene that Ray opens.", "[scene]");
    options.addOptions({{"system", "The system that the navigator shows, one body on a line as JSON.", "file"},
                        {"navigator", "The program that draws the figure.", "file", "tools/navigator/navigator.py"},
                        {"shown", "The body that the scene in Ray stands for.", "id"},
                        {"ray", "The program of Ray.", "file", beside + "ray"},
                        {"window", "The program of the navigator's window.", "file", beside + "ray_navigator"}});
    options.process(app);
    if (options.value("system").isEmpty()) return say("Name a system with --system FILE. tools/system prints one from a seed."), 2;
    const auto named = options.positionalArguments().value(0, "continents");
    auto scene = findScene(named, QDir(QStringLiteral(RAY_SCENE_DIR)));
    if (scene.file.isEmpty()) return say(scene.problem), 2;

    std::unique_ptr<Child> ray, window;
    bool ending = false;
    const auto state = [&] {
        QJsonArray places;
        QFile file(scene.file);
        if (file.open(QIODevice::ReadOnly)) {
            static const QRegularExpression form(R"re(^\s*\(viewpoint\s+([^\s()"]+))re", QRegularExpression::MultilineOption);
            for (auto all = form.globalMatch(QString::fromUtf8(file.readAll())); all.hasNext();) places.append(all.next().captured(1));
        }
        window->process.write(line({{"running", ray->running()}, {"scene", QFileInfo(scene.file).completeBaseName()}, {"viewpoints", places}}));
    };
    const auto changed = [&] {
        if (ending) return;
        if (window->running()) state();
        if (!ray->running() && !window->running()) app.quit();
    };
    // A command that is wrong comes back with the reason. If Ray has ended, it
    // starts again, and reads what waits for it once the scene shows.
    const auto toRay = [&](const QJsonArray& args) -> QString {
        if (const auto why = commands::refusal(args); !why.isEmpty()) return why;
        if (args[0] == "scene" && args.size() > 1) {
            const auto next = findScene(args[1].toString(), QDir(QStringLiteral(RAY_SCENE_DIR)));
            if (next.file.isEmpty()) return next.problem;
            scene = next;
            ray->arguments.last() = scene.file;
            if (!ray->running()) return ray->start(), state(), QString();
            state();
        }
        if (!ray->running()) ray->start(), state();
        ray->process.write(QJsonDocument(args).toJson(QJsonDocument::Compact) + "\n");
        return {};
    };
    ray = std::make_unique<Child>("Ray", [&](const QByteArray& text) {
        fwrite(text.constData(), 1, size_t(text.size()), stdout), fflush(stdout);
        if (window->running()) window->process.write(line({{"said", QString::fromUtf8(text).trimmed()}}));
    });
    window = std::make_unique<Child>("The navigator", [&](const QByteArray& text) {
        const auto args = QJsonDocument::fromJson(text).object()["ray"].toArray();
        if (args.isEmpty()) return say("The navigator: " + QString::fromUtf8(text).trimmed());
        if (const auto why = toRay(args); !why.isEmpty()) say(why), window->process.write(line({{"said", why}}));
    });
    ray->process.setProcessChannelMode(QProcess::MergedChannels); // it refuses a command on the other one
    ray->changed = window->changed = changed;
    ray->program = options.value("ray");
    ray->arguments = {"--view", "--control-stdin", "--scene", scene.file};
    window->program = options.value("window");
    window->arguments = {"--system", options.value("system"), "--navigator", options.value("navigator"), "--shown", options.value("shown")};

    // Words from the terminal, as at Ray's own prompt.
    QByteArray typed;
    QSocketNotifier keyboard(STDIN_FILENO, QSocketNotifier::Read);
    QObject::connect(&keyboard, &QSocketNotifier::activated, [&] {
        char bytes[4096];
        const auto n = read(STDIN_FILENO, bytes, sizeof bytes);
        if (n <= 0) return keyboard.setEnabled(false);
        typed.append(bytes, n);
        for (int end; (end = int(typed.indexOf('\n'))) >= 0;) {
            const auto words = QString::fromUtf8(typed.left(end)).trimmed();
            typed.remove(0, end + 1);
            if (words == "quit") return app.quit();
            if (words == "windows") {
                if (!ray->running()) ray->start();
                if (!window->running()) window->start();
                state();
                continue;
            }
            const auto answer = commands::answer(words, 100, [&](const QString& text) {
                const auto [args, wrong] = commands::parse(text);
                return wrong.isEmpty() ? toRay(args) : wrong;
            });
            if (!answer.isEmpty()) say(answer.trimmed());
        }
    });
    if (pipe(wake)) return 1;
    QSocketNotifier signals_(wake[0], QSocketNotifier::Read);
    QObject::connect(&signals_, &QSocketNotifier::activated, &app, &QCoreApplication::quit);
    for (const int s : {SIGINT, SIGTERM, SIGHUP}) signal(s, stop);
    signal(SIGPIPE, SIG_IGN);

    ray->start();
    window->start();
    state();
    const int code = app.exec();
    ending = true;
    window->end(), ray->end();
    return code;
}
