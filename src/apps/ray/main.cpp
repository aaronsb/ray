// Ray's Bouncy Castle - GPU Path Tracer
// Scene-driven ray tracing with CSG primitives and Bezier patches

#include <QApplication>
#include <QVulkanFunctions>
#include <QVulkanInstance>
#include <QLoggingCategory>
#include <QCommandLineParser>
#include <QFileInfo>
#include <QPointer>
#include <cstdio>

#include "ray_renderer.h"
#include "scene_session.h"
#include "scene_files.h"
#include "console.h"
#include <QDir>
#include <QDateTime>
#include <clocale>

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    // Qt takes over the language of the system. In German or French, printf would
    // then write 0,5 where scripts expect 0.5.
    std::setlocale(LC_NUMERIC, "C");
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
    parser.addOption({"walk", "Walk or fly from the start on a land or planet. This is so without --control-stdin."});
    parser.addOption({"dispenser", "Open the gumballs example."});
    QCommandLineOption secondsOption("seconds", "Optional idle refinement limit in seconds (0 = until settled).",
                                     "duration", "0");
    parser.addOption(secondsOption);
    parser.addOption({"view", "Open just the scene viewer without an editor."});
    parser.addOption({"inspect", "Display scene definitions, editable variables and actions."});
    parser.addOption({"control-stdin", "Read newline-delimited JSON commands from stdin."});
    parser.addOption({"collection", "Open the first scene in a directory.", "directory"});
    parser.addOption({"stats", "Show performance figures, keys and a prompt in the terminal: live stays in place, log adds a line of figures each time, off shows none (default live in a terminal, but off for captures and with --control-stdin).", "live|log|off"});
    parser.addOption({"commands", "List all commands and keys, then exit."});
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
    const QString statsMode = Console::mode(parser.value("stats"), stats::Terminal::possible(), capturing || parser.isSet("control-stdin"));

    printf("=== Ray's Bouncy Castle ===\n");
    if (statsMode != "live" || !stats::Terminal::possible()) { // the display has them otherwise
        commands::Here everywhere;
        everywhere.editor = !direct, everywhere.landscape = everywhere.lampMemory = true;
        printf("%s", qPrintable(commands::keyLine(everywhere)));
    }

    // Figures come from the window that is there now.
    std::unique_ptr<Console> console;
    QPointer<RayWindow> shown;
    if (statsMode != "off") {
        console = std::make_unique<Console>(statsMode == "live", !parser.isSet("control-stdin") && !capturing);
        console->figures = [&](stats::Figures& to) {
            if (shown && shown->renderer()) shown->renderer()->readStats(to);
        };
    }

    // A program that steers Ray says itself whether it wants this.
    const bool walk = !capturing && (parser.isSet("walk") || (direct && !parser.isSet(spinOption) && !parser.isSet(orbitOption) && !parser.isSet("control-stdin")));

    // Vulkan setup
    QVulkanInstance inst;
    inst.setApiVersion(QVersionNumber(1, 2)); // Match shader target
    if (inst.supportedExtensions().contains("VK_EXT_swapchain_colorspace"))
        inst.setExtensions({"VK_EXT_swapchain_colorspace"});
    if (parser.isSet(debugOption)) {
        inst.setLayers({"VK_LAYER_KHRONOS_validation"});
        printf("Vulkan validation layers enabled\n");
    }

    SceneSession session(parser.isSet("inspect"), parser.isSet("control-stdin"), direct);
    if (console) {
        console->run = [&](const QString& line) { return session.run(line); };
        session.columns = stats::Terminal::width;
        console->waiting = [&] { return session.waiting(); };
        session.resumed = [&] { console->work(); };
        console->here = [&] {
            auto here = session.here ? session.here() : commands::Here{};
            here.editor = !direct;
            return here;
        };
    }
    if (path.isEmpty())
        path = QStringLiteral(RAY_SCENE_DIR "/physics/gumballs.scene");
    // Qt creates the logical device after the window is exposed. Keep the
    // extension feature chain alive throughout the session, including reloads.
    VkPhysicalDeviceBufferDeviceAddressFeatures address{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES};
    VkPhysicalDeviceAccelerationStructureFeaturesKHR acceleration{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR};
    VkPhysicalDeviceRayQueryFeaturesKHR queries{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR};
    // Neighboring pixels read different pictures. Every device that offers
    // descriptor indexing, as ray queries require, can do that.
    VkPhysicalDeviceDescriptorIndexingFeatures pictures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES};
    session.createWindow = [&](std::unique_ptr<parametric::SceneData> scene) -> SceneSession::Window {
        if (!inst.isValid() && !inst.create()) {
            qWarning("Failed to create Vulkan instance: %d", inst.errorCode());
            return {};
        }
        auto owner = std::make_unique<RayWindow>();
        RayWindow& window = *owner;
        window.setVulkanInstance(&inst);
        if (console) {
            window.countFrames();
            shown = &window;
        }
        window.setPreferredColorFormats({VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM});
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
            pictures.runtimeDescriptorArray = VK_TRUE;
            pictures.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
            pictures.pNext = &queries;
            features.pNext = &pictures;
            VkPhysicalDeviceFeatures offered{};
            inst.functions()->vkGetPhysicalDeviceFeatures(window.physicalDevice(), &offered);
            features.features.textureCompressionBC |= offered.textureCompressionBC;
            features.features.samplerAnisotropy |= offered.samplerAnisotropy;
            features.features.shaderSampledImageArrayDynamicIndexing |= offered.shaderSampledImageArrayDynamicIndexing;
        });

        // Set scene file if specified
        const float spread = parser.isSet(dispersionOption) ? dispersion : scene->physics.dispersion;
        window.setScene(session.path, std::move(scene));

        window.setRefinementBudget(budgetMs);
        window.setExposure(session.exposure(), session.adapts());
        window.showStats(session.statsShown());
        window.setDispersion(spread);
        window.setSpinOnStart(parser.isSet(spinOption));
        window.setOrbitOnStart(parser.isSet(orbitOption));
        window.setCausticGrid(parser.value(causticGridOption).toUInt());
        window.setTitle("Ray's Bouncy Castle");
        window.resize(800, 600);

        // Handle screenshot on start
        if (capturing) {
            window.setProperty("splatExport",bake);
            window.setProperty("splatViews",views);
            QString filename = parser.value(bake ? splatOut : screenshotOption);
            uint32_t frames = views > 1 && !parser.isSet(framesOption) ? 64 : parser.value(framesOption).toUInt();
            bool exitAfter = !parser.isSet(noExitOption);

            printf("Screenshot mode: %s after %u frames%s\n", qPrintable(filename), frames,
                   exitAfter ? " (will exit)" : " (staying open)");

            window.setScreenshotOnStart(filename, frames, exitAfter);

            // The compositor may take longer than a timer tick to expose the window.
            QObject::connect(&window, &RayWindow::firstFrame, &window,
                             &RayWindow::checkScreenshotReady, Qt::QueuedConnection);
        }

        session.steering = [&window](int key) { return window.steeredBy(key); };
        session.busy = [&window] { return window.renderer() && window.renderer()->preparing(); };
        session.here = [&window] { return window.renderer() ? window.renderer()->here() : commands::Here{}; };
        session.address = [&window] {
            auto* r = window.renderer();
            const auto place = r && !r->exporting() ? r->place() : std::nullopt;
            return place ? QString::fromStdString(place->text()) : QString();
        };
        session.spot = [&window] { return window.renderer() ? window.renderer()->spot() : std::nullopt; };
        window.command = [&session](const QJsonArray& args) { return session.press(args); };
        session.dispatch = [&window, &session](const QJsonArray& args) {
            auto* renderer = window.renderer();
            if (!renderer)
                return false;
            if (args[0] == "cancel-export") {
                renderer->cancelExport();
                renderer->expectChange();
                return true;
            }
            if (renderer->exporting()) return false;
            if (args[0] != "save-image" && args[0] != "screenshot") renderer->expectChange();
            if (args[0] == "walk")
                return window.setWalking(args[1].toBool());
            if (args[0] == "stride") { // forward, right and up as from held keys, and whether to run
                Walker::Input in;
                in.forward = args[1].toDouble(), in.right = args[2].toDouble(), in.up = args[3].toDouble(), in.run = args[4].toBool();
                renderer->setWalkInput(in);
                return renderer->walking();
            }
            if (args[0] == "fly") return renderer->toggleFlight();
            if (args[0] == "superhero") return renderer->setSuperhero(args[1].toBool());
            if (args[0] == "drop" || args[0] == "toss") {
                std::string remark;
                const auto what = args[1].toString().toStdString();
                const bool falls = args[0] == "drop" ? renderer->drop(what, &remark) : renderer->toss(what, &remark);
                session.remark = QString::fromStdString(remark);
                return falls;
            }
            if (args[0] == "bodies") {
                session.remark = QString::fromStdString(renderer->bodies());
                return !session.remark.isEmpty();
            }
            if (args[0] == "throw") return renderer->throwWalker();
            if (args[0] == "viewpoint")
                return renderer->viewpoint(args[1].toString().toStdString());
            if (args[0] == "splat-geometry" || args[0] == "splat-caustics")
                return renderer->setSplatOverlay(args[0] == "splat-geometry", args[1].toBool());
            if (args[0] == "shadow-cache") return renderer->cacheShadows(args[1].toBool());
            if (args[0] == "light-memory") return renderer->rememberLight(args[1].toBool());
            if (args[0] == "show-splats") return renderer->showSplats(args[1].toBool());
            if (QStringList{"field-coverage", "indirect-light", "clear-field", "room-caustics", "room-polish", "room-shift"}.contains(args[0].toString()))
                return renderer->fieldCommand(args[0].toString(), args[1].toBool());
            if (args[0] == "splat-levels") return renderer->showLevels(args[1].toBool());
            if (args[0] == "level-pixels") return renderer->setLevelPixels(args[1].toDouble(), args[2].toDouble(), args[3].toDouble(.2), args[4].toDouble(1), args[5].toDouble(.5)), true;
            if (args[0] == "goto") {
                std::string remark;
                const auto to = Place::read(args[1].toString().toStdString(), &remark);
                const bool going = to && renderer->goTo(*to, &remark);
                session.remark = QString::fromStdString(remark);
                return going;
            }
            if (args[0] == "stats") return renderer->showStats(args[1].toBool(!renderer->statsShown()));
            if (args[0] == "exposure") return renderer->setExposure(args[1].toDouble(), args[2].toBool(renderer->eyeAdapts()));
            if (args[0] == "splat-count") return renderer->setSplatCount(args[1].toInt());
            if (args[0] == "splat-size") return renderer->setSplatSize(args[1].toDouble());
            if (args[0] == "export-ply")
                return renderer->queueSplatExport(args[1].toString(), args.at(2).toInt(1), args.at(3).toInt(1));
            if (args[0] == "save-image") {
                const auto file = args[1].toString();
                if (!renderer->saveScreenshot(file)) return false;
                // For tests: what the window shows, which a file does not have to.
                if (const auto shown = qEnvironmentVariable("RAY_GRAB_WINDOW"); !shown.isEmpty()) window.grab().save(shown);
                emit window.exportFinished(file, true);
                return true;
            }
            if (args[0] == "orbit") {
                if (args[1].toDouble()) window.setWalking(false);
                renderer->setOrbitSpeed(args[1].toDouble());
                return true;
            }
            if (args[0] == "turn") { // degrees to the left, on the spot
                renderer->turn(float(args[1].toDouble()));
                return true;
            }
            if (args[0] == "distance") {
                renderer->camera().setDistance(args[1].toDouble());
                renderer->markCameraMotion();
                return true;
            }
            if (args[0] == "antialias") {
                renderer->setAntialias(args[1].toBool());
                return true;
            }
            if (args[0] == "lens") {
                renderer->setLens(args[1].toDouble(), args[2].toDouble(), args[3].toDouble());
                return true;
            }
            if (args[0] == "seek-tracks") return renderer->seekTracks(args[1].toDouble());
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
                renderer->camera().setTarget(QVector3D(args[1].toDouble(), args[2].toDouble(), args[3].toDouble()));
                renderer->markCameraMotion();
                return true;
            }
            return false;
        };
        QObject::connect(&window, &RayWindow::exportProgress, &session, &SceneSession::exportProgress);
        QObject::connect(&window, &RayWindow::exportFinished, &session, &SceneSession::exportFinished);
        QObject::connect(&window, &RayWindow::splatOverlayChanged, &session, &SceneSession::updateSplatOverlay);
        QObject::connect(&window, &RayWindow::lightMemoryChanged, &session, &SceneSession::updateLightMemory);
        QObject::connect(&window, &RayWindow::shadowCacheChanged, &session, &SceneSession::updateShadowCache);
        QObject::connect(&window, &RayWindow::liveSplatsChanged, &session, &SceneSession::updateLiveSplats);
        QObject::connect(&window, &RayWindow::exposureChanged, &session, &SceneSession::updateExposure);
        QObject::connect(&window, &RayWindow::statsChanged, &session, &SceneSession::updateStats);
        QObject::connect(&window, &RayWindow::contactsChanged, &session, &SceneSession::updateContacts);
        QObject::connect(&window, &RayWindow::orbitChanged, &session, &SceneSession::updateOrbit);
        QObject::connect(&window, &RayWindow::placeChanged, &session, &SceneSession::moved);
        QObject::connect(&window, &RayWindow::walkChanged, &session, &SceneSession::updateWalk);
        QObject::connect(&window, &RayWindow::bodiesChanged, &session, &SceneSession::updateBodies);
        QObject::connect(&window, &RayWindow::firstFrame, &window, [walk, &window, &session] {
            session.ready();
            if (walk && window.renderer()->here().land) window.startWalking();
        });
        // The frame that arrives is still being recorded.
        QObject::connect(&window, &RayWindow::arrived, &window, [&session] { session.arrived(); }, Qt::QueuedConnection);
        if (direct) return owner; // the session shows it
        QObject::connect(&window, &QWindow::windowTitleChanged, &session, &SceneSession::reportFrame);
        QObject::connect(&window, &RayWindow::closeRequested, &session, &QWidget::close);
        auto* container = QWidget::createWindowContainer(owner.release());
        container->setFocusPolicy(Qt::StrongFocus);
        container->installEventFilter(&window);
        QObject::connect(&window, &RayWindow::walkChanged, container, [container](bool on) { if (on) container->setFocus(); });
        return SceneSession::Window(container);
    };
    if (!session.open(path))
        return 2;
    if (!direct)
        session.show();
    return app.exec();
}
