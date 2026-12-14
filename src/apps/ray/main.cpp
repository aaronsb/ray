// Ray's Bouncy Castle - GPU Path Tracer
// Scene-driven ray tracing with CSG primitives and Bezier patches

#include <QApplication>
#include <QVulkanInstance>
#include <QLoggingCategory>
#include <QCommandLineParser>
#include <QTimer>
#include <QFileInfo>
#include <cstdio>

#include "ray_renderer.h"
#include "scene_session.h"
#include <QDir>

#ifdef RAY_DISPENSER
void registerDispenserScheme();
SceneSession::Window createDispenser(SceneSession&, const parametric::PhysicsScene&);
#endif

int main(int argc, char* argv[]) {
#ifdef RAY_DISPENSER
    registerDispenserScheme();
#endif
    QApplication app(argc, argv);
    app.setApplicationName("ray");
    app.setApplicationVersion("2.0");

    // Parse command line arguments
    QCommandLineParser parser;
    parser.setApplicationDescription("Ray's Bouncy Castle - GPU Path Tracer");
    parser.addHelpOption();
    parser.addVersionOption();

    QCommandLineOption screenshotOption(QStringList() << "screenshot",
                                        "Take screenshot on start and exit. Optionally specify filename.",
                                        "filename", "screenshot.png");
    parser.addOption(screenshotOption);

    QCommandLineOption framesOption(QStringList() << "frames",
                                    "Number of frames to accumulate before screenshot (default: 30).",
                                    "count", "30");
    parser.addOption(framesOption);

    QCommandLineOption noExitOption(QStringList() << "no-exit",
                                    "Don't exit after taking screenshot (keep window open).");
    parser.addOption(noExitOption);

    QCommandLineOption sceneOption(QStringList() << "s" << "scene",
                                   "Scene file to load (.scene format). Use F6/F7 to browse adjacent files.",
                                   "file");
    parser.addOption(sceneOption);

    QCommandLineOption debugOption(QStringList() << "d" << "debug",
                                   "Enable Vulkan validation layers (verbose, for debugging).");
    parser.addOption(debugOption);

    QCommandLineOption spinOption(QStringList() << "spin",
                                  "Continuously rotate the first mesh instance (object-motion test).");
    parser.addOption(spinOption);

    QCommandLineOption orbitOption(QStringList() << "orbit",
                                   "Continuously orbit the camera (temporal reprojection test).");
    parser.addOption(orbitOption);

    QCommandLineOption causticGridOption(
        QStringList() << "caustic-grid",
        "Fix the caustic light grid (e.g. 512) instead of adapting it to frame time.", "size", "0");
    parser.addOption(causticGridOption);

    QCommandLineOption dispersionOption(
        "dispersion", "Caustic IOR offset for red and blue (0 to 0.1, default 0).", "offset", "0");
    parser.addOption(dispersionOption);
#ifdef RAY_DISPENSER
    QCommandLineOption dispenserOption("dispenser", "Open the interactive physics and caustics sandbox.");
    parser.addOption(dispenserOption);
#endif
    QCommandLineOption modeOption("mode", "Vulkan mode: auto, immediate or quality.", "mode", "auto");
    QCommandLineOption secondsOption("seconds", "Quality refinement time in seconds (0 = unlimited).",
                                     "duration", "5");
    parser.addOption(modeOption);
    parser.addOption(secondsOption);
    parser.addOption({"view", "Open just the scene viewer without an editor."});
    parser.addOption({"inspect", "Display scene definitions, editable variables and actions."});
    parser.addOption({"control-stdin", "Read newline-delimited JSON commands from stdin."});
    parser.addOption({"collection", "Open the first scene in a directory.", "directory"});
    parser.process(app);

    bool valid = false;
    const float dispersion = parser.value(dispersionOption).toFloat(&valid);
    if (!valid || !(dispersion >= 0 && dispersion <= 0.1f)) {
        fprintf(stderr, "--dispersion must be between 0 and 0.1.\n");
        return 2;
    }

    FramePolicy policy;
    const auto mode = parser.value(modeOption);
    if (mode == "immediate")
        policy.mode = RenderMode::Immediate;
    else if (mode == "quality")
        policy.mode = RenderMode::Quality;
    else if (mode != "auto") {
        fprintf(stderr, "--mode must be auto, immediate or quality.\n");
        return 2;
    }
    const double seconds = parser.value(secondsOption).toDouble(&valid);
    if (!valid || !(seconds >= 0 && seconds <= 86400)) {
        fprintf(stderr, "--seconds must be between 0 and 86400.\n");
        return 2;
    }
    policy.budgetMs = seconds == 0 ? 0 : std::max<int64_t>(1, seconds * 1000);

    QString path = parser.value(sceneOption);
    if (parser.isSet("collection")) {
        const QDir dir(parser.value("collection"));
        const auto files = dir.entryList({"*.scene"}, QDir::Files, QDir::Name);
        if (files.isEmpty() || !path.isEmpty()) {
            fprintf(stderr, "Use --collection with a nonempty scene directory and no --scene.\n");
            return 2;
        }
        path = dir.absoluteFilePath(files.first());
    }

    printf("=== Ray's Bouncy Castle ===\n");
    printf("Ctrl+O open, F4 collection, F5 reload, F6/F7 previous/next, F8 inspector\n");
    printf("F1 Auto, F2 Immediate, F3 Quality, S screenshot, Esc quit\n");

    // Vulkan setup
    QVulkanInstance inst;
    inst.setApiVersion(QVersionNumber(1, 2)); // Match shader target
    if (parser.isSet(debugOption)) {
        inst.setLayers({"VK_LAYER_KHRONOS_validation"});
        printf("Vulkan validation layers enabled\n");
    }

    const bool direct = parser.isSet("view") || parser.isSet(screenshotOption);
    SceneSession session(parser.isSet("inspect"), parser.isSet("control-stdin"), direct);
#ifdef RAY_DISPENSER
    if ((parser.isSet(dispenserOption) || !parser.isSet(modeOption)) && !parser.isSet(screenshotOption))
        session.untitledSource = "; Ctrl+Enter previews this scene. Ctrl+S saves it.\n"
                                 "(physics (gravity 0 -9.81 0))\n"
                                 "(projector (x -0.65) (pattern solid))\n\n"
                                 "(body marble (shape sphere) (material glass))\n"
                                 "(emitter chute (bodies marble) (count 4) (interval 0.6))\n"
                                 "(on (key space) (emit chute))\n";
#endif
    session.createWindow = [&](std::unique_ptr<parametric::SceneData> scene) -> SceneSession::Window {
#ifdef RAY_DISPENSER
        if (scene->physics.active()) {
            auto sandbox = createDispenser(session, scene->physics);
            if (direct)
                static_cast<QWidget*>(sandbox.get())->show();
            return sandbox;
        }
#endif
        if (!inst.isValid() && !inst.create()) {
            qWarning("Failed to create Vulkan instance: %d", inst.errorCode());
            return {};
        }
        auto owner = std::make_unique<RayWindow>();
        RayWindow& window = *owner;
        window.setVulkanInstance(&inst);
        // Keep device resources across unexpose. Without this, a frame that stalls
        // past the compositor's frame-callback timeout unexposes the window, Qt
        // destroys the device, and initResources() then returns early behind its
        // already-initialized guard, leaving every handle null for the rebuild.
        window.setFlags(QVulkanWindow::PersistentResources);

        // Enable ray tracing extensions for hardware-accelerated BVH traversal
        window.setDeviceExtensions({
            "VK_KHR_acceleration_structure", "VK_KHR_ray_query",
            "VK_KHR_deferred_host_operations", // Required by acceleration_structure
            "VK_KHR_buffer_device_address"     // Required by acceleration_structure
        });

        // Set scene file if specified
        window.setScene(session.path, std::move(scene));

        window.setFramePolicy(policy);
        window.setDispersion(dispersion);
        window.setSpinOnStart(parser.isSet(spinOption));
        window.setOrbitOnStart(parser.isSet(orbitOption));
        window.setCausticGrid(parser.value(causticGridOption).toUInt());
        window.setTitle("Ray's Bouncy Castle");
        window.resize(800, 600);

        // Handle screenshot on start
        if (parser.isSet(screenshotOption)) {
            QString filename = parser.value(screenshotOption);
            uint32_t frames = parser.value(framesOption).toUInt();
            bool exitAfter = !parser.isSet(noExitOption);

            printf("Screenshot mode: %s after %u frames%s\n", qPrintable(filename), frames,
                   exitAfter ? " (will exit)" : " (staying open)");

            window.setScreenshotOnStart(filename, frames, exitAfter);

            // Start checking after window is shown
            QTimer::singleShot(100, &window, &RayWindow::checkScreenshotReady);
        }

        session.dispatch = [&window, &policy](const QJsonArray& args) {
            auto* renderer = window.renderer();
            if (!renderer)
                return false;
            if (args[0] == "mode") {
                policy.mode = args[1] == "auto"        ? RenderMode::Auto
                              : args[1] == "immediate" ? RenderMode::Immediate
                                                       : RenderMode::Quality;
                renderer->setRenderMode(policy.mode);
                return true;
            }
            if (args[0] == "move")
                return renderer->moveMesh(args[1].toInt(), args[2].toDouble(), args[3].toDouble(),
                                          args[4].toDouble());
            if (args[0] == "target") {
                auto& camera = renderer->camera();
                camera.targetX = args[1].toDouble();
                camera.targetY = args[2].toDouble();
                camera.targetZ = args[3].toDouble();
                renderer->markCameraMotion();
                return true;
            }
            return false;
        };
        QObject::connect(&window, &RayWindow::firstFrame, &window, [&session] { session.ready(); });
        if (direct) {
            window.show();
            return owner;
        }
        QObject::connect(&window, &QWindow::windowTitleChanged, &session, &SceneSession::reportFrame);
        QObject::connect(&window, &RayWindow::closeRequested, &session, &QWidget::close);
        auto* container = QWidget::createWindowContainer(owner.release());
        container->setFocusPolicy(Qt::StrongFocus);
        return SceneSession::Window(container);
    };
    if (!session.open(path))
        return 2;
    if (!direct)
        session.show();
    return app.exec();
}
