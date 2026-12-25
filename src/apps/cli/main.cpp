// The command line over a generated system, as a program. It reads lines from
// the terminal, from a script and from a local socket, and tells everybody on
// that socket what changed, one JSON object on a line. Windows are programs of
// their own: they can end, or be ended, without this one.
#include "commands.h"
#include "line.h"
#include "scene_files.h"
#include "terminal.h"
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QJsonDocument>
#include <QLocalServer>
#include <QLocalSocket>
#include <QProcess>
#include <QRegularExpression>
#include <QSocketNotifier>
#include <QStandardPaths>
#include <QTimer>
#include <csignal>
#include <memory>
#include <termios.h>
#include <unistd.h>
#ifdef Q_OS_LINUX
#include <sys/prctl.h>
#endif

namespace {
QByteArray json(const QJsonObject& o) { return QJsonDocument(o).toJson(QJsonDocument::Compact) + "\n"; }
int wake[2]; // a signal arrives as a byte, since a handler may do little else
void stop(int) { [[maybe_unused]] const auto n = write(wake[1], "", 1); }

// Standard output, with the line that somebody types always below it.
struct Screen {
    bool typing = isatty(STDIN_FILENO) && isatty(STDOUT_FILENO);
    stats::Prompt prompt;
    std::function<QString()> asks;
    termios usual{};
    Screen() {
        typing = typing && !tcgetattr(STDIN_FILENO, &usual);
        if (!typing) return;
        auto now = usual;
        now.c_lflag &= ~tcflag_t(ICANON | ECHO);
        tcsetattr(STDIN_FILENO, TCSANOW, &now);
    }
    ~Screen() {
        if (typing) printf("\r\x1b[J"), fflush(stdout), tcsetattr(STDIN_FILENO, TCSANOW, &usual);
    }
    void say(QString text) {
        while (text.endsWith('\n')) text.chop(1);
        printf("%s%s\n", typing ? "\r\x1b[J" : "", qPrintable(text));
        draw();
    }
    void draw() {
        if (typing) printf("\r\x1b[J%s", prompt.show(std::max(20, stats::Terminal::width()), true).c_str());
        fflush(stdout);
    }
};

// A program with a window. What it prints goes to `heard`, or to the terminal.
std::unique_ptr<QProcess> child(const std::function<void(const QString&)>& heard, const std::function<void(const QString&)>& ended) {
    auto process = std::make_unique<QProcess>();
    auto* p = process.get();
    p->setProcessChannelMode(heard ? QProcess::MergedChannels : QProcess::ForwardedChannels);
#ifdef Q_OS_LINUX
    // If this program is killed, its windows go too.
    p->setChildProcessModifier([] { prctl(PR_SET_PDEATHSIG, SIGTERM); });
#endif
    if (heard) QObject::connect(p, &QProcess::readyReadStandardOutput, [p, heard] {
        while (p->canReadLine()) heard(QString::fromUtf8(p->readLine()));
    });
    QObject::connect(p, &QProcess::errorOccurred, [p, ended](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) ended("could not start: " + p->errorString());
    });
    QObject::connect(p, &QProcess::finished, [p, heard, ended](int code, QProcess::ExitStatus status) {
        if (const auto rest = heard ? QString::fromUtf8(p->readAll()) : QString(); !rest.isEmpty()) heard(rest);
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
} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QCommandLineParser options;
    options.setApplicationDescription("A command line over a generated system. Type help. It works alone, and with the navigator and Ray in windows of their own.");
    options.addHelpOption();
    options.addPositionalArgument("system", "The system to begin with: a seed, or a file.", "[system]");
    const auto beside = QCoreApplication::applicationDirPath() + "/";
    options.addOptions({{"generator", "The program that makes a system (tools/system).", "file", beside + "system"},
                        {"navigator", "Open the navigator's window at once."},
                        {"scene", "Open Ray with this scene at once.", "name"},
                        {"shown", "The body that the scene in Ray stands for.", "id"},
                        {"socket", "Where other programs can connect.", "file"},
                        {"json", "Print the lines that go to the socket, and not those for people."},
                        {"draw", "The program that draws the figure.", "file", QStringLiteral(RAY_SOURCE_DIR "/tools/navigator/navigator.py")},
                        {"window", "The program of the navigator's window.", "file", beside + "ray_navigator"},
                        {"ray", "The program of Ray.", "file", beside + "ray"}});
    options.process(app);
    if (const auto both = Line::clashes(); !both.isEmpty()) return fprintf(stderr, "Ray has the same words: %s\n", qPrintable(both.join(", "))), 2;

    Screen screen;
    Line line;
    const bool plain = options.isSet("json");
    bool refused = false, over = false; // over: nothing more comes on standard input
    line.shown = options.value("shown");
    line.generate = [&](const QStringList& arguments, const QByteArray& input) {
        QProcess run;
        run.start(options.value("generator"), arguments);
        if (!run.waitForStarted()) return Line::Ran{1, {}, run.errorString().toUtf8()};
        run.write(input);
        run.closeWriteChannel();
        if (!run.waitForFinished(20000)) return run.kill(), run.waitForFinished(), Line::Ran{1, {}, "The generator takes too long."};
        const bool good = run.exitStatus() == QProcess::NormalExit && !run.exitCode();
        return Line::Ran{good ? 0 : 1, run.readAllStandardOutput(), run.readAllStandardError()};
    };

    // Everybody on the socket gets all of it now, and each change later.
    QLocalServer server;
    std::vector<QLocalSocket*> listeners;
    const auto hear = [&](const QJsonObject& change) {
        for (auto* one : listeners) one->write(json(change));
        if (plain) printf("%s", json(change).constData()), fflush(stdout);
        if (change.contains("refused")) refused = true;
        if (plain) return;
        const auto from = change["from"].toString();
        if (change.contains("line") && (from != "terminal" || !screen.typing)) screen.say("> " + change["line"].toString() + (from == "terminal" ? QString() : "   (" + from + ")"));
        else if (change.contains("line")) screen.say("> " + change["line"].toString());
        for (const char* key : {"said", "refused", "ray"})
            if (change.contains(key)) screen.say(change[key].toString());
        if (change.contains("prompt")) !line.prompt().isEmpty() ? screen.say(line.prompt()) : screen.draw();
    };
    line.tell = hear;

    std::vector<std::unique_ptr<QProcess>> windows;
    std::unique_ptr<QProcess> ray;
    QString scene;
    bool leaving = false;
    const auto alone = [&] { // when the last window goes, and nobody can type
        const auto open = [](const auto& p) { return p && p->state() != QProcess::NotRunning; };
        return over && !open(ray) && std::none_of(windows.begin(), windows.end(), open);
    };
    const auto left = [&](const QString& who) {
        return [&, who](const QString& how) {
            if (leaving) return;
            hear({{"ray", who + " " + how}});
            if (who == "Ray") hear({{"changed", "running"}, {"to", false}});
            if (alone()) QTimer::singleShot(0, &app, &QCoreApplication::quit);
        };
    };
    line.places = [&] {
        QStringList names;
        static const QRegularExpression form(R"re(^\s*\(viewpoint\s+([^\s()"]+))re", QRegularExpression::MultilineOption);
        if (QFile file(scene); !scene.isEmpty() && file.open(QIODevice::ReadOnly)) {
            for (auto all = form.globalMatch(QString::fromUtf8(file.readAll())); all.hasNext();) names << all.next().captured(1);
            names << "home";
        }
        return names;
    };
    // Ray starts with the first scene that somebody names. If it has ended, the
    // next command starts it again, and it reads that once the scene shows.
    line.toRay = [&](const QJsonArray& args) -> QString {
        if (const auto why = commands::refusal(args); !why.isEmpty()) return why;
        const bool running = ray && ray->state() != QProcess::NotRunning, names = args[0] == "scene" && args.size() > 1;
        if (names) {
            const auto next = findScene(args[1].toString(), QDir(QStringLiteral(RAY_SCENE_DIR)));
            if (next.file.isEmpty()) return next.problem;
            scene = next.file;
            hear({{"changed", "places"}, {"to", QJsonArray::fromStringList(line.places())}});
        } else if (scene.isEmpty())
            return "Ray is not here. scene NAME starts it.";
        if (!running) {
            ray = child([&](const QString& text) { hear({{"ray", text.trimmed()}}); }, left("Ray"));
            ray->start(options.value("ray"), {"--view", "--control-stdin", "--scene", scene});
            hear({{"changed", "running"}, {"to", true}});
            if (names) return {};
        }
        ray->write(QJsonDocument(args).toJson(QJsonDocument::Compact) + "\n");
        return {};
    };
    line.openNavigator = [&]() -> QString {
        if (!server.isListening()) return "There is no socket for it: " + server.errorString();
        windows.push_back(child({}, left("The navigator")));
        windows.back()->start(options.value("window"), {"--socket", server.fullServerName(), "--draw", options.value("draw")});
        return {};
    };

    const auto folder = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    const auto name = options.isSet("socket") ? options.value("socket") : folder + QString("/ray-line-%1").arg(QCoreApplication::applicationPid());
    server.setSocketOptions(QLocalServer::UserAccessOption);
    if (!server.listen(name)) fprintf(stderr, "Nobody can connect to %s: %s\n", qPrintable(name), qPrintable(server.errorString()));
    int visitors = 0;
    QObject::connect(&server, &QLocalServer::newConnection, [&] {
        while (auto* one = server.nextPendingConnection()) {
            one->setProperty("name", QString("visitor %1").arg(++visitors));
            listeners.push_back(one);
            auto o = line.everything();
            auto now = o["now"].toObject();
            now["running"] = ray && ray->state() != QProcess::NotRunning;
            one->write(json({{"now", now}}));
            QObject::connect(one, &QLocalSocket::disconnected, [&, one] { std::erase(listeners, one), one->deleteLater(); });
            QObject::connect(one, &QLocalSocket::readyRead, [&, one] {
                while (one->canReadLine()) {
                    const auto text = QString::fromUtf8(one->readLine()).trimmed();
                    // The first line may say who is there.
                    if (!one->property("spoken").toBool() && text.startsWith("hello ")) one->setProperty("name", text.mid(6).left(40));
                    else if (text == "\x1b") line.cancel(one->property("name").toString());
                    else line.take(text, one->property("name").toString());
                    one->setProperty("spoken", true);
                }
                if (one->bytesAvailable() > 65536) one->abort();
            });
        }
    });

    if (const auto why = line.begin(options.positionalArguments().value(0, "1")); !why.isEmpty()) return fprintf(stderr, "%s\n", qPrintable(why)), 1;

    QByteArray typed;
    QSocketNotifier keyboard(STDIN_FILENO, QSocketNotifier::Read);
    screen.prompt.complete = [&](const std::string& text) { return line.complete(text); };
    const auto one = [&](const QString& text) {
        if (text.trimmed() == "quit") return app.quit();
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
    screen.draw();
    app.exec();
    leaving = true;
    for (auto& w : windows) end(*w);
    if (ray) end(*ray);
    return refused && !screen.typing ? 1 : 0;
}
