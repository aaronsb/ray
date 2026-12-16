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
#include "scene_files.h"
#include <QDir>
#include <QDateTime>

int main(int argc, char* argv[]) {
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
                                   "Continuously orbit the camera (temporal reprojection test).");
    parser.addOption(orbitOption);

    QCommandLineOption causticGridOption(
        QStringList() << "caustic-grid",
        "Fix the caustic light grid (e.g. 512) instead of adapting it to frame time.", "size", "0");
    parser.addOption(causticGridOption);

    QCommandLineOption dispersionOption(
        "dispersion", "Caustic IOR offset for red and blue (0 to 0.1, default 0).", "offset", "0");
    parser.addOption(dispersionOption);
    parser.addOption({"dispenser", "Open the gumballs example."});
    QCommandLineOption modeOption("mode", "Vulkan mode: auto, immediate, quality or stable.", "mode", "auto");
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
    if (parser.isSet(modeOption)) {
        try {
            policy.mode = parametric::parseMode(parser.value(modeOption).toStdString());
        } catch (const std::exception& error) {
            fprintf(stderr, "%s\n", error.what());
            return 2;
        }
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
        const auto files = playableScenes(dir);
        if (files.isEmpty() || !path.isEmpty()) {
            fprintf(stderr, "Use --collection with a nonempty scene directory and no --scene.\n");
            return 2;
        }
        path = dir.absoluteFilePath(files.first());
    }

    printf("=== Ray's Bouncy Castle ===\n");
    if (!parser.isSet("view") && !parser.isSet(screenshotOption))
        printf("Ctrl+Enter commands, Ctrl+B preview, Alt+Enter full screen\n");
    printf("Ctrl+O open, Ctrl+P quick open, Ctrl+R reload, Ctrl+PgUp/PgDown previous/next, Ctrl+D developer controls\n");
    printf("Ctrl+1 Auto, Ctrl+2 Immediate, Ctrl+3 Quality, Ctrl+4 Stable, Ctrl+Shift+P screenshot, Esc quit\n");

    // Vulkan setup
    QVulkanInstance inst;
    inst.setApiVersion(QVersionNumber(1, 2)); // Match shader target
    if (parser.isSet(debugOption)) {
        inst.setLayers({"VK_LAYER_KHRONOS_validation"});
        printf("Vulkan validation layers enabled\n");
    }

    const bool direct = parser.isSet("view") || parser.isSet(screenshotOption);
    SceneSession session(parser.isSet("inspect"), parser.isSet("control-stdin"), direct);
    if (parser.isSet(modeOption)) session.modeOverride = policy.mode;
    if (path.isEmpty())
        path = QStringLiteral(RAY_SCENE_DIR "/physics/gumballs.scene");
    // Qt creates the logical device after the window is exposed. Keep the
    // extension feature chain alive throughout the session, including reloads.
    VkPhysicalDeviceBufferDeviceAddressFeatures address{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES};
    VkPhysicalDeviceAccelerationStructureFeaturesKHR acceleration{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR};
    VkPhysicalDeviceRayQueryFeaturesKHR queries{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR};
    session.createWindow = [&](std::unique_ptr<parametric::SceneData> scene) -> SceneSession::Window {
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

        window.setEnabledFeaturesModifier([&](VkPhysicalDeviceFeatures2& features) {
            address.bufferDeviceAddress = VK_TRUE;
            acceleration.accelerationStructure = VK_TRUE;
            queries.rayQuery = VK_TRUE;
            address.pNext = features.pNext;
            acceleration.pNext = &address;
            queries.pNext = &acceleration;
            features.pNext = &queries;
        });

        // Set scene file if specified
        const float spread = scene->physics.active() && !parser.isSet(dispersionOption)
                               ? scene->physics.dispersion : dispersion;
        policy.mode = scene->render.mode;
        window.setScene(session.path, std::move(scene));

        window.setFramePolicy(policy);
        window.setDispersion(spread);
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

        session.dispatch = [&window](const QJsonArray& args) {
            auto* renderer = window.renderer();
            if (!renderer)
                return false;
            if (args[0] == "lens") {
                renderer->setLens(args[1].toDouble(), args[2].toDouble(), args[3].toDouble());
                return true;
            }
            if (args[0] == "mode") {
                renderer->setRenderMode(parametric::parseMode(args[1].toString().toStdString()));
                return true;
            }
            if (args[0] == "pause-tracks" || args[0] == "restart-tracks")
                return renderer->controlTracks(args[0] == "restart-tracks");
            if (args[0] == "screenshot") {
                const auto file = QDateTime::currentDateTime().toString("'raytrace_'yyyyMMdd_hhmmss_zzz'.png'");
                if (!renderer->saveScreenshot(file)) return false;
                qInfo() << "Saved screenshot" << QFileInfo(file).absoluteFilePath();
                return true;
            }
            if (renderer->hasPhysics() && args[0] != "target")
                return renderer->physicsCommand(args);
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
        QObject::connect(&window, &RayWindow::bodiesChanged, &session, &SceneSession::updateBodies);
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
