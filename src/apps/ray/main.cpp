// Ray's Bouncy Castle - GPU Path Tracer
// Scene-driven ray tracing with CSG primitives and Bezier patches

#include <QApplication>
#include <QTimer>
#include <QVBoxLayout>
#include <QCommandLineParser>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "viewer.h"
#include "ray_revision.h"
#include "shader_cache.h"
#include "shader_timing.h"
#include "command_palette.h"
#include "viewer_link.h"
#include "../../parametric/scene/scene_forms.h"
#include "scene_files.h"
#include "console.h"
#include <QCloseEvent>
#include <QDir>
#include <clocale>

// A direct window may close before its host asks for the final pose.
// Sample before Qt hides the Vulkan child and releases its swapchain.
class ViewerHost : public QWidget {
public:
    std::function<void()> closing;
    void closeEvent(QCloseEvent* event) override {
        QWidget::closeEvent(event);
        if (event->isAccepted() && closing) closing();
    }
};

int main(int argc, char* argv[]) {
    // A host can merge stdout with the control replies on stderr. Flush
    // every diagnostic row before a reply, even without frame logging.
    const bool controlled = std::any_of(argv + 1, argv + argc, [](const char* arg) {
        return !std::strcmp(arg, "--control-stdin");
    });
    if (controlled || std::getenv("RAY_LOG_FRAMES")) std::setvbuf(stdout,nullptr,_IOLBF,0);
    shaderTiming::now(); // Start before Qt initialization when tracing.
    // For other programs, which may have no display.
    for (int i = 1; i < argc; ++i)
        if (!strcmp(argv[i], "--forms")) {
            for (const char* form : parametric::sceneForms) puts(form);
            return 0;
        }
    QApplication app(argc, argv);
    // Qt takes over the language of the system. In German or French, printf would
    // then write 0,5 where scripts expect 0.5.
    std::setlocale(LC_NUMERIC, "C");
    app.setApplicationName("ray");
    app.setApplicationVersion("2.0 " RAY_REVISION);

    // Parse command line arguments
    QCommandLineParser parser;
    parser.setApplicationDescription("Ray's Bouncy Castle - GPU Path Tracer");
    parser.addHelpOption();
    parser.addVersionOption();

    QCommandLineOption screenshotOption(QStringList() << "screenshot",
                                        "Take screenshot on start and exit. Optionally specify filename.",
                                        "filename", "screenshot.png");
    parser.addOption(screenshotOption);
    QCommandLineOption splatOut("splat-out", "Bake a Gaussian PLY from the rendered scene.", "file.ply");
    parser.addOption(splatOut);
    parser.addOption({"splat-views", "Number of settled sweep views for --splat-out (1-64).", "count", "1"});

    QCommandLineOption framesOption(QStringList() << "frames",
                                    "Frames per capture (default 30, or 64 per view for a Gaussian sweep).",
                                    "count", "30");
    parser.addOption(framesOption);

    QCommandLineOption noExitOption(QStringList() << "no-exit",
                                    "Don't exit after taking screenshot (keep window open).");
    parser.addOption(noExitOption);

    QCommandLineOption sceneOption(QStringList() << "s" << "scene",
                                   "Scene file to load (.scene format). Use Ctrl+PgUp/PgDown to browse adjacent files.",
                                   "file");
    parser.addOption(sceneOption);

    QCommandLineOption debugOption(QStringList() << "d" << "debug",
                                   "Enable Vulkan validation layers (verbose, for debugging).");
    parser.addOption(debugOption);

    QCommandLineOption spinOption(QStringList() << "spin",
                                  "Continuously rotate the first mesh instance (object-motion test).");
    parser.addOption(spinOption);

    QCommandLineOption orbitOption(QStringList() << "orbit",
                                   "Continuously orbit the camera.");
    parser.addOption(orbitOption);

    QCommandLineOption causticGridOption(
        QStringList() << "caustic-grid",
        "Fix the caustic light grid (e.g. 512) instead of the default 384.", "size", "0");
    parser.addOption(causticGridOption);

    QCommandLineOption dispersionOption(
        "dispersion", "Override glass dispersion for all materials (0 to 0.1).", "offset", "0");
    parser.addOption(dispersionOption);
    parser.addOption({"dispenser", "Open the gumballs example."});
    QCommandLineOption secondsOption("seconds", "Optional idle refinement limit in seconds (0 = until settled).",
                                     "duration", "0");
    parser.addOption(secondsOption);
    parser.addOption({"walk", "Walk or fly from the start on a land or planet. This is so without --control-stdin."});
    parser.addOption({"view", "Open just the scene viewer without an editor."});
    parser.addOption({"viewpoint", "Start the viewer at a named viewpoint of the first scene. Home keeps the scene camera.", "name"});
    parser.addOption({"restore-view", "Apply a URL-safe base64 rendered camera sample before drawing the first scene.", "token"});
    parser.addOption({"inspect", "Display scene definitions, editable variables and actions."});
    parser.addOption({"control-stdin", "Read newline-delimited JSON commands from stdin."});
    parser.addOption({"collection", "Open the first scene in a directory.", "directory"});
    parser.addOption({"stats", "Show performance figures, keys and a prompt in the terminal: live stays in place, log adds a line of figures each time, off shows none (default live in a terminal, but off for captures and with --control-stdin).", "live|log|off"});
    parser.addOption({"commands", "List all commands and keys, then exit."});
    parser.addOption({"forms", "List the forms that a scene file can have, one in each line with the parts of some, then exit."});
    parser.addPositionalArgument("scene", "A scene file, or the name of one below the scene folder, for the viewer alone.", "[scene]");
    // The parser knows no values that may be left out.
    const QStringList modes{"live", "log", "off"};
    auto arguments = app.arguments();
    for (qsizetype i = 1; i < arguments.size(); ++i)
        if (arguments[i] == "--stats" && !modes.contains(arguments.value(i + 1))) arguments[i] = "--stats=live";
    parser.process(arguments);
    if (parser.isSet("commands")) {
        printf("%s", qPrintable(commands::everything(std::min(stats::Terminal::width(), 100))));
        return 0;
    }
    if (parser.isSet("stats") && !modes.contains(parser.value("stats"))) {
        fprintf(stderr, "Use --stats live, --stats log or --stats off.\n");
        return 2;
    }
    ShaderCache::prefetch();
    const bool bake = parser.isSet(splatOut);
    if (bake && (parser.isSet(screenshotOption) || !parser.value(splatOut).endsWith(".ply", Qt::CaseInsensitive))) {
        fprintf(stderr, "Use --splat-out file.ply separately from --screenshot.\n");
        return 2;
    }
    const int views=parser.value("splat-views").toInt();
    if ((parser.isSet("splat-views") && !bake) || views < 1 || views > 64 ||
        (bake && (parser.isSet(orbitOption) || parser.isSet(spinOption) || !parser.value(framesOption).toUInt()))) {
        fprintf(stderr, "Specify 1–64 fixed views with --splat-out and a positive --frames count.\n");
        return 2;
    }
    const bool capturing = bake || parser.isSet(screenshotOption);

    bool valid = false;
    const float dispersion = parser.value(dispersionOption).toFloat(&valid);
    if (!valid || !(dispersion >= 0 && dispersion <= 0.1f)) {
        fprintf(stderr, "--dispersion must be between 0 and 0.1.\n");
        return 2;
    }

    const double seconds = parser.value(secondsOption).toDouble(&valid);
    if (!valid || !(seconds >= 0 && seconds <= 86400)) {
        fprintf(stderr, "--seconds must be between 0 and 86400.\n");
        return 2;
    }
    const auto budgetMs = seconds == 0 ? 0 : std::max<int64_t>(1, seconds * 1000);

    QString path = parser.value(sceneOption);
    if (parser.isSet("collection")) {
        const QDir dir(parser.value("collection"));
        const auto files = playableScenes(dir);
        if (files.isEmpty() || !path.isEmpty()) {
            fprintf(stderr, "Use --collection with a nonempty scene directory and no --scene.\n");
            return 2;
        }
        path = dir.absoluteFilePath(files.first());
    }
    const auto named = parser.positionalArguments();
    if (!named.isEmpty()) {
        if (named.size() > 1 || !path.isEmpty()) {
            fprintf(stderr, "Name one scene, without --scene or --collection.\n");
            return 2;
        }
        const auto found = findScene(named[0], QDir(QStringLiteral(RAY_SCENE_DIR)));
        if (found.file.isEmpty()) {
            fprintf(stderr, "%s\n", qPrintable(found.problem));
            return 2;
        }
        path = found.file;
    }
    const bool direct = parser.isSet("view") || capturing || !named.isEmpty();
    if (parser.isSet("viewpoint") && (!direct || capturing || path.isEmpty() || parser.isSet(orbitOption) ||
            parser.values("viewpoint").size() != 1 || parser.value("viewpoint").isEmpty())) {
        fprintf(stderr, "Use --viewpoint NAME once with a scene in the viewer, without --orbit or captures.\n");
        return 2;
    }
    const auto opening = parser.value("restore-view");
    if (parser.isSet("restore-view") && (!direct || capturing || path.isEmpty() || parser.isSet(orbitOption) ||
            parser.isSet("viewpoint") || parser.values("restore-view").size() != 1 || opening.isEmpty())) {
        fprintf(stderr, "Use --restore-view TOKEN once with a scene in the viewer, without --viewpoint, --orbit or captures.\n");
        return 2;
    }
    const QString statsMode = Console::mode(parser.value("stats"), stats::Terminal::possible(), capturing || parser.isSet("control-stdin"));

    printf("=== Ray's Bouncy Castle ===\n");
    if (statsMode != "live" || !stats::Terminal::possible()) { // the display has them otherwise
        commands::Here everywhere;
        everywhere.editor = !direct, everywhere.landscape = everywhere.lampMemory = true;
        printf("%s", qPrintable(commands::keyLine(everywhere)));
    }

    std::unique_ptr<Console> console;
    if (statsMode != "off") console = std::make_unique<Console>(statsMode == "live", !parser.isSet("control-stdin") && !capturing);

    Viewer::Settings settings;
    settings.validation = parser.isSet(debugOption);
    settings.launchViewpoint = parser.value("viewpoint");
    settings.countFrames = bool(console);
    settings.budgetMs = budgetMs;
    if (parser.isSet(dispersionOption)) settings.dispersion = dispersion;
    settings.spin = parser.isSet(spinOption);
    settings.orbit = parser.isSet(orbitOption);
    // A program that steers Ray says itself whether it wants this.
    settings.walk = !capturing && (parser.isSet("walk") || (direct && !settings.spin && !settings.orbit && !parser.isSet("control-stdin")));
    settings.causticGrid = parser.value(causticGridOption).toUInt();
    if (capturing)
        settings.capture = {parser.value(bake ? splatOut : screenshotOption),
                            views > 1 && !parser.isSet(framesOption) ? 64 : parser.value(framesOption).toUInt(), views, bake, !parser.isSet(noExitOption)};
    Viewer viewer(settings);
    if (console)
        console->figures = [&](stats::Figures& to) {
            if (viewer.window() && viewer.window()->renderer()) viewer.window()->renderer()->readStats(to);
        };

    // The desktop puts a new window where it likes, also behind others. So the
    // viewer keeps one, even when a scene needs a fresh Vulkan surface.
    // A capture needs no such thing. The session goes first, since it owns them.
    std::unique_ptr<ViewerHost> outer;
    if (direct && !capturing) {
        outer = std::make_unique<ViewerHost>();
        outer->setWindowTitle("Ray's Bouncy Castle");
        outer->setStyleSheet("background: black");
        outer->resize(800, 600);
        viewer.viewHost = outer.get();
        auto* room = new QVBoxLayout(outer.get());
        room->setContentsMargins(0, 0, 0, 0), room->setSpacing(0);
    }
    SceneSession session(parser.isSet("inspect"), parser.isSet("control-stdin"), direct);
    if (console) {
        console->run = [&](const QString& line) { return session.run(line); };
        session.columns = stats::Terminal::width;
        console->waiting = [&] { return session.waiting(); };
        // This comes from inside of a frame, and a waiting line may open another
        // scene, which ends the window that draws it. So the line runs a moment later.
        session.resumed = [&] { QTimer::singleShot(0, &session, [&] { console->work(); }); };
        console->here = [&] {
            auto here = session.here ? session.here() : commands::Here{};
            here.editor = !direct;
            return here;
        };
    }
    if (path.isEmpty())
        path = QStringLiteral(RAY_SCENE_DIR "/physics/gumballs.scene");
    if (outer)
        viewer.serve(session, [&](QWidget& view) {
            QObject::connect(viewer.window(), &QWindow::windowTitleChanged, outer.get(), &QWidget::setWindowTitle);
            QObject::connect(viewer.window(), &RayWindow::closeRequested, outer.get(), &QWidget::close);
            viewer.window()->takeInputFrom(view);
            Viewer::replace(*outer->layout(), view);
            // The view before still has the focus, and goes in a moment.
            QTimer::singleShot(0, &view, [&view] { view.setFocus(); });
        });
    else if (direct) viewer.serve(session);
    else viewer.serve(session, [](QWidget&) {}); // the editor places it
    if (!session.open(path, opening))
        return 2;
    if (outer) {
        if (parser.isSet("control-stdin") && qEnvironmentVariableIntValue("SPLATIVERSE_FINAL_SAMPLE") == 1)
            outer->closing = [&] {
                auto* w = viewer.window();
                if (!w || !w->showingScene() || session.waiting()) return;
                const auto json = w->renderer()->renderedView();
                if (!json.isEmpty()) printf("Ray final view %s\n", qPrintable(json)), fflush(stdout);
            };
        outer->show();
        auto* connection = new ViewerLink(viewer,session);
        installViewerMenu(viewer,*connection);
        installPalette(*outer->windowHandle(),session,*connection);
    }
    if (!direct)
        session.show();
    return app.exec();
}
