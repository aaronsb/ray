#include "viewer.h"
#include <QJsonDocument>
#include <QDateTime>
#include <QFileInfo>
#include <QLayout>
#include "view_resolution.h"
#include "ray_settings.h"
#include <QVulkanFunctions>
#include <QWidget>
#include <utility>

Viewer::Viewer(Settings given) : settings(std::move(given)) {
    movie.window = [this] { return window(); };
    instance.setApiVersion(QVersionNumber(1, 2)); // Match shader target
    if (instance.supportedExtensions().contains("VK_EXT_swapchain_colorspace"))
        instance.setExtensions({"VK_EXT_swapchain_colorspace"});
    if (settings.validation) {
        instance.setLayers({"VK_LAYER_KHRONOS_validation"});
        printf("Vulkan validation layers enabled\n");
    }
}

void Viewer::setMappingRequest(const SpectralRequest& request) {
    requestedMapping = request;
    if (shown) shown->setMappingRequest(request);
}

void Viewer::replace(QLayout& room, QWidget& view) {
    while (const std::unique_ptr<QLayoutItem> before{room.takeAt(0)})
        if (before->widget()) before->widget()->hide();
    room.addWidget(&view);
    room.activate(); // so that it is as large as it stays from the start
    view.show();
}

void Viewer::serve(SceneSession& session, std::function<void(QWidget&)> embed) {
    session.reuseWindow = [this, &session](std::unique_ptr<parametric::SceneData>& scene) {
        if (!shown || !settings.capture.file.isEmpty() || !shown->canReplaceScene(!session.launchRestore.isEmpty())) return false;
        shown->setDispersion(settings.dispersion.value_or(scene->physics.dispersion));
        shown->setExposure(session.exposure(), session.adapts(), session.centered());
        shown->showStats(session.statsShown());
        shown->setScene(session.path, std::move(scene), {}, session.launchRestore);
        shown->requestUpdate();
        return true;
    };
    session.createWindow = [this, &session, embed = std::move(embed)](std::unique_ptr<parametric::SceneData> scene) -> SceneSession::Window {
        std::optional<parametric::SceneData::Viewpoint> start;
        const auto name = std::exchange(settings.launchViewpoint, {});
        if (!name.isEmpty() && name != "home") {
            const auto it = scene->viewpoints.find(name.toStdString());
            if (it == scene->viewpoints.end()) {
                qWarning("Unknown --viewpoint %s", qPrintable(name));
                return {};
            }
            if (scene->animated.count("camera") || scene->animated.count("focal-length")) {
                qWarning("--viewpoint requires a scene with no camera or focal-length track.");
                return {};
            }
            start = it->second;
        }
        if (!instance.isValid() && !instance.create()) {
            qWarning("Failed to create Vulkan instance: %d", instance.errorCode());
            return {};
        }
        auto owner = std::make_unique<RayWindow>();
        RayWindow& window = *owner;
        window.setVulkanInstance(&instance);
        shown = &window;
        if (settings.countFrames) window.countFrames();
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

        window.setEnabledFeaturesModifier([this, &window](VkPhysicalDeviceFeatures2& features) {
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
            instance.functions()->vkGetPhysicalDeviceFeatures(window.physicalDevice(), &offered);
            features.features.textureCompressionBC |= offered.textureCompressionBC;
            features.features.samplerAnisotropy |= offered.samplerAnisotropy;
            features.features.shaderSampledImageArrayDynamicIndexing |= offered.shaderSampledImageArrayDynamicIndexing;
        });

        // Set scene file if specified
        const float spread = settings.dispersion.value_or(scene->physics.dispersion);
        window.setScene(session.path, std::move(scene), start, session.launchRestore);
        window.setPointerEase(pointerEase);
        window.setMappingRequest(requestedMapping);
        window.setOptics(requestedOptics);
        window.setWindscreen(requestedWindscreen);

        window.setRefinementBudget(settings.budgetMs);
        window.setExposure(session.exposure(), session.adapts(), session.centered());
        window.showStats(session.statsShown());
        window.setDispersion(spread);
        window.setSpinOnStart(settings.spin);
        window.setOrbitOnStart(settings.orbit);
        window.setCausticGrid(settings.causticGrid);
        window.setTitle("Ray's Bouncy Castle");
        window.resize(800, 600);

        // Handle screenshot on start
        if (const auto& shot = settings.capture; !shot.file.isEmpty()) {
            window.setProperty("splatExport", shot.bake);
            window.setProperty("splatViews", shot.views);
            printf("Screenshot mode: %s after %u frames%s\n", qPrintable(shot.file), shot.frames,
                   shot.exitAfter ? " (will exit)" : " (staying open)");

            window.setScreenshotOnStart(shot.file, shot.frames, shot.exitAfter);

            // The compositor may take longer than a timer tick to expose the window.
            QObject::connect(&window, &RayWindow::firstFrame, &window,
                             &RayWindow::checkScreenshotReady, Qt::QueuedConnection);
        }

        session.busy = [&window] { return window.renderer() && window.renderer()->preparing(); };
        session.steering = [&window](int key) { return window.steeredBy(key); };
        session.here = [&window] { return window.renderer() ? window.renderer()->here() : commands::Here{}; };
        session.address = [&window] {
            auto* r = window.renderer();
            const auto place = r && !r->exporting() ? r->place() : std::nullopt;
            return place ? QString::fromStdString(place->text()) : QString();
        };
        session.spot = [&window] { return window.renderer() ? window.renderer()->spot() : std::nullopt; };
        window.command = [&session](const QJsonArray& args) { return session.press(args); };
        session.dispatch = [this, &window, &session](const QJsonArray& args) {
            auto* renderer = window.renderer();
            if (!renderer)
                return false;
            if (args[0] == "resolution") {
                const QSize pixels = renderer->renderSize();
                if (pixels.isEmpty()) {
                    session.remark = "Wait for the first rendered frame.";
                    return false;
                }
                QJsonObject reply{{"pixels", view_resolution::pair(pixels)},
                                  {"displayPixels", view_resolution::pair(window.swapChainImageSize())},
                                  {"scale", renderer->displayScale()}};
                if (args.size() == 1) {
                    reply["alignedSizes"] = view_resolution::choices(pixels);
                } else {
                    if (renderer->exporting() || !viewHost) {
                        session.remark = "Resize a standalone Ray window after export finishes.";
                        return false;
                    }
                    const QSize size = view_resolution::requested(pixels, args);
                    const auto& limits = window.physicalDeviceProperties()->limits;
                    const double scale = args.at(3).toDouble(1.);
                    const QSize display = size * scale;
                    if (!view_resolution::supported(size, limits.maxImageDimension2D) ||
                        !view_resolution::supported(display, limits.maxImageDimension2D)) {
                        session.remark = "Choose a smaller resolution within the device image limits.";
                        return false;
                    }
                    if (viewHost->isMaximized() || viewHost->isFullScreen())
                        viewHost->showNormal();
                    renderer->requestScale(scale);
                    const QSize logical = (display / window.devicePixelRatio()).expandedTo(QSize(1, 1));
                    viewHost->resize(logical);
                    reply["requestedPixels"] = view_resolution::pair(size);
                    reply["requestedDisplayPixels"] = view_resolution::pair(display);
                    reply["requestedScale"] = scale;
                }
                session.remark = QString::fromUtf8(QJsonDocument(reply).toJson(QJsonDocument::Compact));
                return true;
            }
            if (args[0] == "view-sample") {
                session.remark = renderer->renderedView();
                if (!session.remark.isEmpty()) return true;
                session.remark = "No rendered view.";
                return false;
            }
            if (args[0] == "epoch-sun" || args[0] == "epoch-lights" || args[0] == "epoch-spheres" || args[0] == "epoch-focus") {
                const auto id = args[1].toInteger();
                QString reason;
                if (renderer->queueEpoch(args, session.patience, reason))
                    session.awaitEpoch(id);
                else {
                    QJsonObject result{{"requestId",id},{"ok",false},{"reason",reason}};
                    session.remark = "Ray epoch " + QString::fromUtf8(QJsonDocument(result).toJson(QJsonDocument::Compact));
                }
                return true;
            }
            if (args[0] == "restore-view") return renderer->restoreView(args[1].toString(), session.remark);
            if (args[0] == "record") return movie.command(args[1].toString(),session.remark);
            if (args[0] == "barrier") {
                const auto token = args[1].toString();
                session.remark = "Ray barrier " + token + (renderer->travelling() ? " busy" : "");
                // A program may need the position immediately after a move, before
                // the next timed observer update. Keep ordinary barriers unchanged.
                if (token.startsWith("pose-") && window.showingScene()) {
                    const auto pose = renderer->observerReport();
                    if (!pose.isEmpty()) session.remark += " " + QString::fromUtf8(pose);
                }
                return true;
            }
            if (args[0] == "cancel-export") {
                renderer->cancelExport();
                renderer->expectChange();
                return true;
            }
            if (renderer->exporting()) return false;
            if (args[0] != "save-image" && args[0] != "screenshot" && args[0] != "whereami" && args[0] != "site-sample" && args[0] != "keys")
                renderer->expectChange();
            if (args[0] == "walk")
                return window.setWalking(args[1].toBool());
            if (args[0] == "stride") { // forward, right and up as from held keys, and whether to run
                if (!renderer->walking()) return false;
                Walker::Input in;
                in.forward = args[1].toDouble(), in.right = args[2].toDouble(), in.up = args[3].toDouble(), in.run = args[4].toBool();
                if (in.forward || in.right || in.up) renderer->cancelJourney();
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
            if (args[0] == "pose") {
                const auto vector = [&](int i) {
                    return RayCamera::Vec{args[i].toDouble(), args[i+1].toDouble(), args[i+2].toDouble()};
                };
                return renderer->goPose(vector(1), vector(4), vector(7), args[10].toDouble(),
                                        args.size() > 11 ? args[11].toDouble() : 0., session.remark);
            }
            if (args[0] == "stop-flight") return renderer->cancelJourney();
            if (args[0] == "goto" || args[0] == "fly-to") {
                std::string remark;
                const auto to = Place::read(args[1].toString().toStdString(), &remark);
                const bool going = to && renderer->goTo(*to, &remark, args[0] == "fly-to", args.size() > 2 && args[2] == "surface");
                session.remark = QString::fromStdString(remark);
                return going;
            }
            if (args[0] == "optics") {
                requestedOptics = {int(DisplayOptics::profiles().indexOf(args[1].toString())), args[2].toBool()};
                window.setOptics(requestedOptics);
                if (!renderer->opticsSupported()) session.remark = "Optics saved for a supported view.";
                return true;
            }
            if (args[0] == "windscreen") {
                requestedWindscreen = args[1].toBool();
                window.setWindscreen(requestedWindscreen);
                if (requestedWindscreen && !renderer->windscreenSupported())
                    session.remark = "Windscreen sound unavailable. Request saved for a supported view.";
                return true;
            }
            if (args[0] == "pointer-ease") {
                pointerEase = args.size() > 1 ? std::optional<int>(args[1].toInt()) : std::nullopt;
                window.setPointerEase(pointerEase);
                return true;
            }
            if (args[0] == "keys") {
                session.remark = commands::keyLine(renderer->here()).trimmed();
                return true;
            }
            if (args[0] == "overlay") {
                if (args[1] == "navigation") {
                    navigation = args[2].toBool();
                    renderer->navigationOverlay(navigation);
                    return true;
                }
                if (args[1] != "standpoint") { session.remark = "Choose navigation or standpoint."; return false; }
                if (!renderer->standpoint(args[2].toBool())) {
                    session.remark = "This view has no mapped surface. Open a planet with ground.";
                    return false;
                }
                return true;
            }
            if (args[0] == "site-sample") {
                session.remark = renderer->siteSample();
                return true;
            }
            if (args[0] == "whereami") {
                session.remark = renderer->whereAmI();
                return true;
            }
            if (args[0] == "highlight") {
                renderer->highlight(args.at(1).toString());
                return true;
            }
            if (args[0] == "hud") {
                const auto value = args.at(1).toString();
                if (!renderer->setHud(value)) return false;
                if (value == "solid" || value == "translucent") hudBackground = value;
                else hudMode = QStringList{"off","minimal","full","maximum"}.at(renderer->hudLevel());
                return true;
            }
            if (args[0] == "stats") return renderer->showStats(args[1].toBool(!renderer->statsShown()));
            if (args[0] == "exposure") {
                const bool named = args[1].isString();
                const auto how = args[1].toString();
                if (args.size() > 1 && !(named ? renderer->setExposure(args[2].toDouble(renderer->exposure()), how != "fixed", how == "camera")
                                               : renderer->setExposure(args[1].toDouble(), args[2].toBool(renderer->eyeAdapts()), renderer->centered()))) return false;
                if (named || args.size() == 1) session.remark = renderer->exposureWords();
                return args.size() > 1 || !session.remark.isEmpty();
            }
            if (args[0] == "splat-count") return renderer->setSplatCount(args[1].toInt());
            if (args[0] == "splat-size") return renderer->setSplatSize(args[1].toDouble());
            if (args[0] == "export-ply")
                return renderer->queueSplatExport(args[1].toString(), args.at(2).toInt(1), args.at(3).toInt(1));
            if (args[0] == "save-image") {
                const auto file = args[1].toString();
                if (!renderer->saveScreenshot(file, true)) return false;
                // For tests: what the window shows, which a file does not have to.
                if (const auto shown = qEnvironmentVariable("RAY_GRAB_WINDOW"); !shown.isEmpty()) window.grab().save(shown);
                emit window.exportFinished(file, true);
                return true;
            }
            if (args[0] == "orbit") {
                if (args[1].toDouble()) renderer->cancelJourney(), window.setWalking(false);
                renderer->setOrbitSpeed(args[1].toDouble());
                return true;
            }
            if (args[0] == "turn") { // degrees to the left, on the spot
                renderer->turn(float(args[1].toDouble()));
                return true;
            }
            if (args[0] == "distance") {
                renderer->cancelJourney();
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
                const QDir dir(ray_settings::screenshotDirectory());
                if (!dir.isAbsolute() || !dir.mkpath(".")) {
                    session.remark = "Cannot open screenshot directory. Use an absolute, writable path.";
                    return false;
                }
                const auto stem = QDateTime::currentDateTime().toString("'raytrace_'yyyyMMdd_hhmmss_zzz");
                auto file = dir.filePath(stem + ".png");
                for (int i = 1; QFileInfo::exists(file); ++i)
                    file = dir.filePath(stem + "_" + QString::number(i) + ".png");
                if (!renderer->saveScreenshot(file)) {
                    session.remark = "Could not save " + file;
                    return false;
                }
                session.remark = "Saved screenshot " + file;
                return true;
            }
            if (renderer->hasPhysics() && args[0] != "target")
                return renderer->physicsCommand(args);
            if (args[0] == "move")
                return renderer->moveMesh(args[1].toInt(), args[2].toDouble(), args[3].toDouble(),
                                          args[4].toDouble());
            if (args[0] == "target") {
                renderer->cancelJourney();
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
        QObject::connect(&window, &RayWindow::firstFrame, &window, [this, &window, &session] {
            window.renderer()->movieTime = [this]{ return movie.timecode(); };
            if (navigation) window.renderer()->navigationOverlay(true);
            if (!hudBackground.isEmpty()) window.renderer()->setHud(hudBackground);
            if (!hudMode.isEmpty()) window.renderer()->setHud(hudMode);
            // stdin stays blocked until the first restored frame has its
            // receipt. The requested navigation mode wins over --walk.
            if (const auto restored = window.renderer()->openingView()) session.viewRestored(*restored);
            else if (settings.walk && window.renderer()->here().land) {
                if (hudMode.isEmpty()) window.renderer()->setHud("full");
                window.setWalking(true);
            }
            session.ready();
        });
        // The frame that arrives is still being recorded.
        QObject::connect(&window, &RayWindow::epochApplied, &session, &SceneSession::epochApplied, Qt::QueuedConnection);
        QObject::connect(&window, &RayWindow::viewRestored, &session, &SceneSession::viewRestored, Qt::QueuedConnection);
        QObject::connect(&window, &RayWindow::arrived, &window, [&session] { session.arrived(); }, Qt::QueuedConnection);
        if (!embed) return owner; // the session shows it
        QObject::connect(&window, &QWindow::windowTitleChanged, &session, &SceneSession::reportFrame);
        QObject::connect(&window, &RayWindow::closeRequested, &session, &QWidget::close);
        auto* container = QWidget::createWindowContainer(owner.release());
        container->setFocusPolicy(Qt::StrongFocus);
        container->installEventFilter(&window);
        QObject::connect(&window, &RayWindow::walkChanged, container, [container](bool on) { if (on) container->setFocus(); });
        embed(*container);
        return SceneSession::Window(container);
    };
}
