#include "ray_renderer.h"
#include "view_resolution.h"
#include "screenshot_png.h"
#include "shader_files.h"
#include "world_tree.h"
#include "live_land.h"
#include "live_fall.h"
#include "show.h"
#include "stats.h"
#include "splat_sweep.h"
#include "../../parametric/scene/scene_loader.h"
#include <QFile>
#include <QFileInfo>
#include <QVulkanFunctions>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QKeyEvent>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <QSaveFile>
#include <QScreen>
#include <QTimer>
#include <algorithm>
#include <chrono>
#include <set>
#include <thread>
#include <cstring>
#include <future>
#include <cmath>


RayRenderer::RayRenderer(QVulkanWindow* window,
                               const QString& scenePath, std::unique_ptr<parametric::SceneData> scene)
    : m_window(window), m_presentation(PresentationProbe::create(window)), m_scene(std::move(scene)), m_scenePath(scenePath)
{
    static std::atomic<qint64> serial = 0;
    m_sceneSerial = ++serial;
}

void RayRenderer::initResources() {
    m_devFuncs = m_window->vulkanInstance()->deviceFunctions(m_window->device());
    m_timeFirstSubmit = shaderTiming::enabled();
    m_cacheFile.begin(*m_window->physicalDeviceProperties());
    printf("Vulkan device: %s\n", m_window->physicalDeviceProperties()->deviceName);

    // Scene preparation consumes the input data once. Qt can initialize
    // a fresh Vulkan device after releaseResources, even for the same scene.
    m_frameTimer.start();
    m_lastFrameTime = 0;
    if (!m_scenePrepared && m_scene) {
        auto& sceneData = *m_scene;
        setBakeViews(std::max(1,m_window->property("splatViews").toInt()));
        if (sceneData.splats && sceneData.splats->count)
            m_splats = std::move(sceneData.splats);
        m_field.room = !m_splats &&
                       LightField::supportsRoom(sceneData);
        if (m_splats && m_splats->probeSide) {
            const auto side = int(m_splats->probeSide);
            QFile cache(QString::fromStdString(m_splats->cache.string()));
            QImage probe(side, 6*side, QImage::Format_RGBA8888);
            if (cache.open(QIODevice::ReadOnly) && cache.seek(12) &&
                cache.read(reinterpret_cast<char*>(probe.bits()),probe.sizeInBytes()) == probe.sizeInBytes())
                m_radianceProbe = probe;
        }
        const auto probe = qEnvironmentVariable("RAY_RADIANCE_PROBE");
        if (!probe.isEmpty() && !m_field.room && !m_splats) {
            QImage image(probe);
            if (image.isNull() || image.width() > 1024 || image.height() != 6 * image.width())
                qWarning("Expected a vertical strip of six square probe faces, up to 1024 pixels each");
            else
                m_radianceProbe = image.convertToFormat(QImage::Format_RGBA8888);
        }
        m_field.bounce = qEnvironmentVariableIsSet("RAY_FIELD_BOUNCE") || asked() == Show::Bounce;
        m_field.coverage = qEnvironmentVariableIsSet("RAY_FIELD_COVERAGE") || asked() == Show::Patches;
        printf("Light field: %s\n", m_field.room ? "room projection" : "world-space surfaces");
        printf("Loaded scene from %s\n", qPrintable(m_scenePath));

        // Build instances BEFORE moving materials (buildInstances uses materials.find)
        const auto patchInstances = sceneData.buildInstances();
        // OBJ instances resolve their material names here too, before the library moves
        auto objInstances = sceneData.buildObjInstances();

        // Transfer data to renderer members
        m_csgScene = std::move(sceneData.csg);
        m_materials = std::move(sceneData.materials);
        m_lights = std::move(sceneData.lights);
        m_gaussianFile = sceneData.gaussians;
        m_epochSeconds = sceneData.epochSeconds;
        m_surfaceGravity = sceneData.surfaceGravity;
        m_wind = sceneData.wind;
        for (const auto& [name, numbers] : parametric::waterInAir) m_suspensionNames.push_back(name), m_suspensions.push_back(numbers);
        for (const auto& [name, numbers] : sceneData.suspensions)
            if (m_suspensions.size() < parametric::suspensionRows) m_suspensionNames.push_back(name), m_suspensions.push_back(numbers);
            else printf("There is room for %d suspensions, so %s is left out.\n", parametric::suspensionRows, name.c_str());
        if (!qEnvironmentVariableIsSet("RAY_SKY_START")) m_windTime = sceneData.windBlown;
        m_floor = sceneData.floor;
        m_background = sceneData.background;
        takeDistant(sceneData);
        m_air = sceneData.planet ? sceneData.air : 1, m_ground = sceneData.ground;
        m_render = sceneData.render;
        m_camera.filmScale = 24.f / m_render.focalLength;
        if (!m_causticGridFromCli) setFixedCausticGrid(m_render.causticGrid, false);

        // Mesh geometry: one local-space BVH per mesh, placed by instance transforms
        auto toTransform = [](const parametric::BezierInstance& inst) {
            parametric::Transform t;
            t.px = inst.posX; t.py = inst.posY; t.pz = inst.posZ;
            t.scale = inst.scale;
            t.rotation = parametric::Quat::fromEulerXYZ(inst.rotX, inst.rotY, inst.rotZ);
            return t;
        };

        auto patches = sceneData.allPatches();
        if (!patches.empty()) {
            printf("  Patches:    %zu groups, %zu total patches\n",
                   sceneData.patchGroups.size(), patches.size());

            parametric::TessellationStats tessStats;
            parametric::Mesh mesh =
                parametric::tessellatePatches(patches, 16, &tessStats);
            uint32_t meshId = appendLocalMesh(mesh);
            std::vector<bool> casts = sceneData.buildInstanceCaustics();
            for (size_t i = 0; i < patchInstances.size(); i++) {
                const auto& inst = patchInstances[i];
                bool c = i < casts.size() ? casts[i] : true;
                m_meshInstances.push_back({"patches", toTransform(inst), inst.materialId, meshId, c});
            }

            printf("  Tessellated: %zu verts, %zu tris/instance x %zu instances, "
                   "max chord deviation %.5f\n",
                   tessStats.vertexCount, tessStats.triangleCount,
                   patchInstances.size(), tessStats.maxDeviation);
        }

        auto objCasts = sceneData.buildObjInstanceCaustics();
        for (const auto& [name, gpuInstances] : objInstances) {
            uint32_t meshId = appendLocalMesh(sceneData.objMeshes.at(name));
            const auto& casts = objCasts[name];
            for (size_t i = 0; i < gpuInstances.size(); i++) {
                const auto& inst = gpuInstances[i];
                bool c = i < casts.size() ? casts[i] : true;
                m_meshInstances.push_back({name, toTransform(inst), inst.materialId, meshId, c});
            }
        }

        if (sceneData.land) {
            const auto& meshes = sceneData.objMeshes;
            std::string missing;
            uint32_t covers = UINT32_MAX;
            std::vector<uint32_t> models;
            if (m_ground) {
                // Bare ground still needs the palette for rock and snow.
                // Meshes placed explicitly by the scene are already above.
                const bool instanced = !sceneData.planet || !sceneData.planetSpec.bare || sceneData.planetSpec.scatter;
                const auto& patch = sceneData.planetSpec.scatter;
                const auto& palette = patch ? patch->palette() : parametric::Land::models(false, false);
                if (instanced)
                    for (const auto& m : palette)
                        if (const auto name = m.name + std::to_string(m.variant); !meshes.count(name)) missing = name;
                // An instance that stays at the origin carries all distant forest.
                covers = appendLocalMesh(meshes.at(parametric::SceneData::landCovers));
                if (m_meshRanges[covers].triCount < parametric::Land::coverColors.size()) missing = "a triangle for each kind of ground";
                if (missing.empty()) {
                    m_meshInstances.push_back({"covers", {}, UINT32_MAX, covers, true});
                    if (instanced)
                        for (const auto& m : palette) models.push_back(appendLocalMesh(meshes.at(m.name + std::to_string(m.variant))));
                }
            }
            if (missing.empty()) {
                if (sceneData.cloudCover > 0 && !sceneData.weather.empty() && !parametric::Weather::knows(sceneData.weather)) {
                    printf("There is no weather called %s, so the sky is fair. docs/scene-format.md lists the names.\n", sceneData.weather.c_str());
                    sceneData.weather = "fair";
                }
                const parametric::Weather::Look look{sceneData.weather, sceneData.cloudCover, sceneData.cloudsOf};
                m_land = std::make_shared<LiveLand>(*this, *sceneData.land, sceneData.planet ? std::optional(sceneData.planetSpec) : std::nullopt, sceneData.clearing, look, sceneData.liquids, sceneData.windSpeedSet, models, covers);
                m_land->thermal = sceneData.planetSpec.thermal;
                m_bareGround = bool(sceneData.planetSpec.bare);
                m_land->sunFromStart();
            } else
                qWarning("The land cannot grow without %s. Write its models with tools/landscape/generate.py --live", missing.c_str());
        }

        m_probeRoots = sceneData.probeRoots;
        // Match the patch-first, then lexicographic OBJ order used by tracks.
        std::map<std::string, std::vector<bool>> probeGroups;
        for (const auto& p : sceneData.patchInstances) {
            if (patches.empty() && !sceneData.objMeshes.count(p.patchGroupName)) continue;
            probeGroups[sceneData.objMeshes.count(p.patchGroupName) ? p.patchGroupName : ""].push_back(p.updateProbe);
        }
        size_t probeIndex = 0;
        for (const auto& group : probeGroups)
            for (bool enabled : group.second) m_meshInstances.at(probeIndex++).updateProbe = enabled;
        // LiveLand tags its own scatter slots. Copy count selects splat
        // levels independently and says nothing about an authored finish.
        if (m_land) {
            m_falls = std::make_shared<LiveFall>(*this, sceneData.bounce, sceneData.localSolid);
            if (!m_ground && !m_gaussianFile.empty()) {
                // File Gaussians normally use the cover transform. Keep a transform
                // outside the ray tree, borrowing an existing mesh for its valid index.
                m_land->gaussianAnchor = uint32_t(m_meshInstances.size());
                m_meshInstances.push_back({"gaussians", {}, UINT32_MAX, m_meshInstances.at(m_falls->first).meshId, false});
                m_meshInstances.back().ground = true;
            }
        }
        if (sceneData.physics.active()) initPhysics(sceneData.physics);
        else if (m_splats && m_splats->surface) m_surfaceMesh = appendLocalMesh(*m_splats->surface);
        if (!m_meshTriangles.empty()) {
            printf("  Meshes:     %zu tris, %u assets, %zu instances\n",
                   m_meshTriangles.size(), uint32_t(m_meshRanges.size()), m_meshInstances.size());
        }

        printf("  Materials:  %u\n", m_materials.count());
        printf("  Primitives: %u\n", m_csgScene.primitiveCount());
        printf("  Nodes:      %u\n", m_csgScene.nodeCount());
        printf("  Roots:      %u\n", m_csgScene.rootCount());
        printf("  Instances:  %zu\n", m_meshInstances.size());
        printf("  Sun:        az=%.1f° el=%.1f°\n", m_lights.sun.azimuth, m_lights.sun.elevation);
        if (m_lights.pointLightCount() > 0) {
            printf("  Point:      %u point lights\n", m_lights.pointLightCount());
        }
        if (m_lights.spotLightCount() > 0) {
            printf("  Spot:       %u spotlights\n", m_lights.spotLightCount());
        }

        // Build BVH for CSG roots
        m_csgBVH.build(m_csgScene);
        if (!m_csgBVH.empty()) {
            printf("  CSG BVH:    %zu nodes\n", m_csgBVH.nodeCount());
        }

        // Find emissive CSG objects for area light sampling
        findEmissiveLights();
        if (!m_lights.emissiveLights.empty()) {
            printf("  Emissive:   %u area lights\n", m_lights.emissiveCount());
        }

        m_materials.overrideDispersion(m_dispersionOverride);
        if (sceneData.camera) applyCamera(*sceneData.camera);
        else if (m_land) m_land->cameraFromStart();
        m_initialCamera = m_camera;
        // Start tile selection at the requested pose. Keep the authored camera for Home.
        if (auto view = static_cast<RayWindow*>(m_window)->takeLaunchView()) applyViewpoint(*view);
        m_viewpoints = std::move(sceneData.viewpoints);
        m_walkHeight = sceneData.walkHeight;
        if (sceneData.animated.empty())
            m_scene.reset();
        else {
            // Mesh data is already resident. Keep only the names for instance ordering.
            for (auto& entry : sceneData.objMeshes) entry.second = {};
            sceneData.patchGroups.clear();
            sceneData.includeSources.clear();
        }
        m_scenePrepared = true;
    }

    createSceneBuffers();
    m_cacheFile.open(m_devFuncs,m_window->device());
    const auto limits = shaderBudget();
    m_compilers = std::make_unique<QSemaphore>(int(limits.foreground));
    m_bodyShaders.background = limits.background;
    if (qEnvironmentVariableIsSet("RAY_LOG_SHADERS"))
        printf("Shaders: %u foreground, %u optional, reserve %llu MiB\n",limits.foreground,limits.background,
               static_cast<unsigned long long>(limits.reserve >> 20)), fflush(stdout);
    m_makingSince.start();
    createComputePipeline();
    createPresentPipeline();
    if (m_causticsActive) {
        createCausticsPipeline();
        m_causticsActive = m_causticsPipelineLayout != VK_NULL_HANDLE;
    }

    VkQueryPoolCreateInfo queryInfo{};
    queryInfo.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
    queryInfo.queryType = VK_QUERY_TYPE_TIMESTAMP;
    queryInfo.queryCount = 2;
    for (int i = 0; i < TIMESTAMP_RING; i++) {
        if (m_devFuncs->vkCreateQueryPool(m_window->device(), &queryInfo, nullptr, &m_timestampPools[i]) != VK_SUCCESS) {
            m_timestampPools[i] = VK_NULL_HANDLE;
        }
        m_timestampWritten[i] = false;
    }
    if (m_stats || m_frameLog) createMarkPools();
    // With shaders that the driver knows, the first frame already shows the scene.
    pipelinesReady(500);
}

void RayRenderer::createMarkPools() {
    VkQueryPoolCreateInfo info{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    info.queryType = VK_QUERY_TYPE_TIMESTAMP;
    info.queryCount = mostMarks;
    for (auto& pool : m_markPools)
        if (!pool) m_devFuncs->vkCreateQueryPool(m_window->device(), &info, nullptr, &pool);
}

std::function<VkPipeline()> RayRenderer::pipelineMaker(shaderTiming::Pass pass, VkShaderModule module, VkPipelineLayout layout, std::vector<VkSpecializationMapEntry> entries,
                                                      const void* constants, size_t size) const {
    const auto* bytes = static_cast<const char*>(constants);
    return [job=shaderTiming::Job{pass}, vk = m_devFuncs, dev = m_window->device(), cache=m_cacheFile.handle, slots_=m_compilers.get(), module, layout, entries = std::move(entries),
            values = std::vector<char>(bytes, bytes + size)]() -> VkPipeline {
        slots_->acquire();
        const auto acquired = shaderTiming::now();
        QSemaphoreReleaser release(slots_);
        // For the tests: a driver that takes its time.
        if (const int delay = qEnvironmentVariableIntValue("RAY_SHADER_DELAY")) std::this_thread::sleep_for(std::chrono::milliseconds(delay));
        const VkSpecializationInfo special{uint32_t(entries.size()), entries.data(), values.size(), values.data()};
        VkComputePipelineCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
        info.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        info.stage.module = module;
        info.stage.pName = "main";
        if (!entries.empty()) info.stage.pSpecializationInfo = &special;
        info.layout = layout;
        VkPipeline pipeline{};
        const auto begin = shaderTiming::now();
        const auto result = vk->vkCreateComputePipelines(dev, cache, 1, &info, nullptr, &pipeline);
        const auto end = shaderTiming::now();
        // Release the compiler slot before any diagnostic I/O.
        release.cancel()->release();
        job.report(acquired, begin, end, int(result));
        return result == VK_SUCCESS ? pipeline : VK_NULL_HANDLE;
    };
}

void RayRenderer::makePipeline(shaderTiming::Pass pass, VkShaderModule module, VkPipelineLayout layout, std::vector<VkSpecializationMapEntry> entries,
                               const void* constants, size_t size, std::function<void(VkPipeline)> keep, TerrainModules modules) {
    // Keep the original recipe and modules alive until both attempts finish.
    auto make = pipelineMaker(pass, module, layout, entries, constants, size);
    if (modules != TerrainModules::None) {
        const auto* family = modules == TerrainModules::Plain ? "terrain" : "mixed";
        const auto id = pass.number < 0 ? QStringLiteral("full") : QString::number(pass.number);
        const auto name = QString("%1-%2.spv").arg(family,id);
        if (const auto fixed = createShaderModule(shaderFile(name), true)) {
            m_makingFrom.push_back(fixed);
            auto first = pipelineMaker({family,pass.number}, fixed, layout, std::move(entries), constants, size);
            make = [first=std::move(first), fallback=std::move(make), name] {
                if (auto p = first()) return p;
                qWarning("Driver rejected %s, retrying the original shader", qPrintable(name));
                return fallback();
            };
        } else qWarning("Cannot load %s, using the original shader", qPrintable(name));
    }
    m_making.push_back({std::async(std::launch::async, std::move(make)), std::move(keep)});
}

// ---- Shaders that know bodies on a land

ShaderBudget RayRenderer::shaderBudget() const {
    stats::Figures memory;
    readMemory(memory);
    auto bytes = memory.vramBudget.value_or(0);
    // A lower ceiling lets a large card exercise the conservative path.
    const int cap = qEnvironmentVariableIntValue("RAY_SHADER_BUDGET_MIB");
    if (cap > 0) bytes = std::min(bytes,uint64_t(cap) << 20);
    return ShaderBudget::forDevice(bytes,memory.vram.value_or(0),std::thread::hardware_concurrency());
}

void RayRenderer::manageBodyShaders() {
    auto& b = m_bodyShaders;
    if (b.plan.empty()) return;
    const uint32_t slot = 1u << m_window->currentFrame();
    b.inFlight &= ~slot; // Qt has waited for this slot's fence.
    if (m_totalFrames % 30 == 0) b.background = shaderBudget().background;
    if (!b.workers.empty()) {
        if (!std::all_of(b.plan.begin(),b.plan.end(),[](const auto& job) { return job->done.load(); })) {
            lookAgain(); // a still scene may have stopped asking for frames
            return;
        }
        joinBodyWorkers();
        b.compiled = true;
        if (!b.checkpointed && std::all_of(b.plan.begin(),b.plan.end(),[](const auto& job) { return job->made != VK_NULL_HANDLE; })) {
            m_cacheFile.checkpoint(m_devFuncs,m_window->device());
            b.checkpointed = true;
        }
    }
    if (b.background || !b.compiled || m_falls->count() || m_falls->waits()) return;
    if (b.inFlight) return lookAgain();
    // Keep the recipe for a later throw. Never discard an active or pending pass.
    endBodyShaders(true);
    if (qEnvironmentVariableIsSet("RAY_LOG_SHADERS"))
        printf("Shaders: released %zu idle body pipelines\n",b.plan.size()), fflush(stdout);
}

void RayRenderer::startBodyShaders(bool urgent) {
    auto& b = m_bodyShaders;
    if (b.plan.empty() || b.compiled || (!urgent && !b.background)) return;
    if (m_cacheFile.saving()) return lookAgain();
    if (b.modules.empty()) {
        if (qEnvironmentVariableIsSet("RAY_LOG_SHADERS"))
            printf("Shaders: building %zu body pipelines %s\n",b.plan.size(),urgent ? "on demand" : "in background"), fflush(stdout);
        for (auto& job : b.plan) {
            auto& module = b.modules[job->pass];
            // With lakes, the camera needs both water and moving meshes in the same ray.
            if (!module) {
                const bool wet = job->pass == 0 && !m_land->lakes.empty();
                module = createShaderModule(shaderFile(wet ? QStringLiteral("lake.spv") : QString("bodies-%1.spv").arg(job->pass)));
            }
            job->make = pipelineMaker({job->shape ? "body-shape" : "body", int(job->pass)}, module, m_pipelineLayout, job->entries, job->constants.data(), job->constants.size());
        }
    } else if (!urgent || b.workers.size() >= b.plan.size()) return;
    const auto limit = urgent ? shaderBudget().foreground : b.background;
    while (b.workers.size() < std::min<size_t>(b.plan.size(), limit))
        b.workers.emplace_back([&b] {
            for (size_t i; !b.stop && (i = b.next++) < b.plan.size();) {
                QElapsedTimer timer;
                timer.start();
                b.plan[i]->made = b.plan[i]->make();
                b.plan[i]->seconds = float(timer.nsecsElapsed() * 1e-9);
                b.plan[i]->done = true;
            }
        });
}

RayRenderer::BodyShaders::State RayRenderer::bodyShaders() {
    auto& b = m_bodyShaders;
    if (b.state == BodyShaders::Ready) return b.state;
    for (auto& job : b.plan) {
        if (job->done && !job->taken) {
            job->taken = true, ++b.taken;
            if (qEnvironmentVariableIsSet("RAY_LOG_SHADERS")) printf("Shader for bodies, pass %u: %.1f s\n", job->pass, double(job->seconds)), fflush(stdout);
            if (job->shape && job->made) b.shapes.push_back(job->made);
            else if (job->made) b.pass[job->pass] = job->made;
            else if (std::exchange(b.state, BodyShaders::Failed) != BodyShaders::Failed)
                printf("The driver cannot make the shaders for things on a land, so nothing can be thrown here.\n"), fflush(stdout);
        }
    }
    if (b.taken && b.taken == b.plan.size() && b.state == BodyShaders::Making) b.state = BodyShaders::Ready;
    return b.state;
}

// Waits for no more than the pieces that a thread has begun.
void RayRenderer::joinBodyWorkers() {
    auto& b = m_bodyShaders;
    b.stop = true;
    for (auto& w : b.workers) w.join();
    b.workers.clear();
    for (auto& job : b.plan) job->make = {};
    for (const auto& [pass, module] : b.modules) m_devFuncs->vkDestroyShaderModule(m_window->device(), module, nullptr);
    b.modules.clear();
    b.stop = false;
}

void RayRenderer::endBodyShaders(bool keepPlan) {
    auto& b = m_bodyShaders;
    joinBodyWorkers();
    for (auto& job : b.plan) {
        if (job->made) m_devFuncs->vkDestroyPipeline(m_window->device(), job->made, nullptr);
        job->made = VK_NULL_HANDLE;
        job->taken = false;
        job->done = false;
    }
    if (!keepPlan) b.plan.clear(), b.checkpointed = false;
    b.pass.clear(), b.shapes.clear();
    b.next = 0, b.taken = 0, b.compiled = false, b.state = BodyShaders::Making, b.inFlight = 0;
}

bool RayRenderer::bodiesShow() const { return m_falls && m_falls->count() && m_bodyShaders.state == BodyShaders::Ready; }

// True once all pipelines are there. Waits for them that long, or to the end below zero.
bool RayRenderer::pipelinesReady(int milliseconds) {
    if (m_making.empty()) return true;
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(milliseconds);
    for (auto& m : m_making)
        if (milliseconds >= 0 && m.pipeline.wait_until(until) != std::future_status::ready) return false;
    // Take them over in the order in which they were asked for.
    auto made = std::exchange(m_making, {});
    for (auto& m : made) m.keep(m.pipeline.get());
    for (auto module : std::exchange(m_makingFrom, {})) m_devFuncs->vkDestroyShaderModule(m_window->device(), module, nullptr);
    m_checkpointVisible = milliseconds >= 0;
    if (m_makingSince.elapsed() > 1000) printf("Shaders are ready after %.0f s\n", m_makingSince.elapsed() * 1e-3), fflush(stdout);
    return true;
}

bool RayRenderer::preparing() const {
    const auto open = [](const auto& m) { return m.pipeline.wait_for(std::chrono::seconds(0)) != std::future_status::ready; };
    return std::any_of(m_making.begin(), m_making.end(), open);
}

// A notice needs no scene shader. During a switch the display pipeline can
// keep presenting the previous picture, with a short status strip below.
void RayRenderer::showNotice(const QString& text) {
    const bool hold = !m_needsImageTransition && m_presentPipeline;
    recordNotice(text, hold);
    if (m_presentation) m_presentation->request(hold ? "held" : "loading", 0, m_scenePath);
    m_window->frameReady();
    lookAgain();
}

void RayRenderer::recordNotice(const QString& text, bool hold) {
    const QSize size = m_window->swapChainImageSize();
    const int strip = hold ? std::min(40, size.height()) : size.height();
    const int top = size.height() - strip;
    std::vector<VkClearRect> marks;
    if (!text.isEmpty()) {
        QImage page(size.width(), strip, QImage::Format_Grayscale8);
        page.fill(0);
        QPainter painter(&page);
        QFont font = QGuiApplication::font();
        font.setPixelSize(hold ? 15 : std::clamp(size.width() / 34, 12, 40));
        font.setStyleStrategy(QFont::NoAntialias);
        painter.setFont(font);
        painter.setPen(Qt::white);
        painter.drawText(page.rect().adjusted(size.width() / 20, 0, -size.width() / 20, 0), Qt::AlignCenter | Qt::TextWordWrap, text);
        painter.end();
        for (int y = 0; y < strip; ++y) {
            const uchar* row = page.constScanLine(y);
            for (int x = 0; x < size.width();) {
                const int from = x;
                while (x < size.width() && row[x] > 127) ++x;
                if (x > from) marks.push_back({{{from, top + y}, {uint32_t(x - from), 1}}, 0, 1});
                else ++x;
            }
        }
    }
    VkClearValue clear[2]{};
    clear[0].color = {{.07f, .08f, .1f, 1.f}};
    clear[1].depthStencil = {1.f, 0};
    VkRenderPassBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    begin.renderPass = m_window->defaultRenderPass();
    begin.framebuffer = m_window->currentFramebuffer();
    begin.renderArea.extent = {uint32_t(size.width()), uint32_t(size.height())};
    begin.clearValueCount = 2;
    begin.pClearValues = clear;
    const auto cmd = m_window->currentCommandBuffer();
    m_devFuncs->vkCmdBeginRenderPass(cmd, &begin, VK_SUBPASS_CONTENTS_INLINE);
    if (hold) {
        presentImage(cmd, begin.renderArea);
        if (!marks.empty()) {
            const VkClearAttachment background{VK_IMAGE_ASPECT_COLOR_BIT, 0, clear[0]};
            const VkClearRect bar{{{0, top}, {uint32_t(size.width()), uint32_t(strip)}}, 0, 1};
            m_devFuncs->vkCmdClearAttachments(cmd, 1, &background, 1, &bar);
        }
    }
    const VkClearAttachment ink{VK_IMAGE_ASPECT_COLOR_BIT, 0, {{{.85f, .87f, .9f, 1.f}}}};
    if (!marks.empty()) m_devFuncs->vkCmdClearAttachments(cmd, 1, &ink, uint32_t(marks.size()), marks.data());
    m_devFuncs->vkCmdEndRenderPass(cmd);
}

// Soon, without drawing at full speed beside the compiler.
void RayRenderer::lookAgain() {
    if (!m_noticeAgain.isActive()) {
        if (!m_noticeAgain.isSingleShot()) m_noticeAgain.callOnTimeout(m_window, [window = m_window] { window->requestUpdate(); });
        m_noticeAgain.setSingleShot(true);
        m_noticeAgain.start(100);
    }
}

// Note the time at which all work so far has ended.
void RayRenderer::mark(VkCommandBuffer cmd, const char* ended) {
    const int slot = int(m_totalFrames % TIMESTAMP_RING);
    auto& marks = m_marks[slot];
    if (!m_marking || marks.size() == mostMarks) return;
    m_devFuncs->vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, m_markPools[slot], uint32_t(marks.size()));
    marks.push_back(ended);
}

void RayRenderer::initSwapChainResources() {
    if (qEnvironmentVariableIsSet("RAY_LOG_DEVICE")) {
        const auto size = m_window->swapChainImageSize();
        printf("Vulkan swapchain %d x %d\n", size.width(), size.height());
    }
    const bool retainedImage = m_storageImage != VK_NULL_HANDLE;
    if (!retainedImage) {
        m_displayScale = m_requestedScale;
        m_renderSize = view_resolution::renderSize(m_window->swapChainImageSize(), m_displayScale);
    }
    createStorageImage();
    createDescriptorSet();
    initSplatPass();
    m_prevCamValid = false;
    m_frameIndex = 0;
    m_needsImageTransition = !retainedImage;
    m_outdated = true; // no frame from this scene yet
}

void RayRenderer::releaseSwapChainResources() {
    finishEpoch(false); // the device has drained, including any preview fence
    m_submitted.reset();
    m_bodyShaders.inFlight = 0; // Qt has drained the old swap chain.
    releaseSplatPassImages();
    m_smooth.reset();
    releaseLakePicture();
    VkDevice dev = m_window->device();

    if (m_lensBuffer) {
        m_devFuncs->vkDestroyBuffer(dev, m_lensBuffer, nullptr);
        m_devFuncs->vkFreeMemory(dev, m_lensMemory, nullptr);
        m_lensBuffer = VK_NULL_HANDLE;
        m_lensMemory = VK_NULL_HANDLE;
    }
    if (m_storageImageView) {
        m_devFuncs->vkDestroyImageView(dev, m_storageImageView, nullptr);
        m_storageImageView = VK_NULL_HANDLE;
    }
    if (m_storageImage) {
        m_devFuncs->vkDestroyImage(dev, m_storageImage, nullptr);
        m_storageImage = VK_NULL_HANDLE;
    }
    if (m_storageImageMemory) {
        m_devFuncs->vkFreeMemory(dev, m_storageImageMemory, nullptr);
        m_storageImageMemory = VK_NULL_HANDLE;
    }

    if (m_descriptorPool) {
        m_devFuncs->vkDestroyDescriptorPool(dev, m_descriptorPool, nullptr);
        m_descriptorPool = VK_NULL_HANDLE;
    }
}

void RayRenderer::retireFor(RayRenderer& next) {
    // Only between frames on a drained device and the same swapchain.
    next.m_requestedScale = m_requestedScale;
    next.m_displayScale = m_displayScale;
    next.m_renderSize = m_renderSize;
    // Keep the final RGBA output available while the new scene prepares.
    if (!m_needsImageTransition) {
        next.m_focusGain = std::move(m_focusGain);
        next.m_storageImage = std::exchange(m_storageImage, VK_NULL_HANDLE);
        next.m_storageImageMemory = std::exchange(m_storageImageMemory, VK_NULL_HANDLE);
        next.m_storageImageView = std::exchange(m_storageImageView, VK_NULL_HANDLE);
    }
    releaseSwapChainResources();
    releaseScene(&next);
}

void RayRenderer::releaseResources() {
    releaseScene(nullptr);
}

void RayRenderer::releaseScene(RayRenderer* next) {
    if (preparing()) printf("The driver still compiles shaders. Ray ends when it is done.\n"), fflush(stdout);
    pipelinesReady(-1);
    endBodyShaders();
    if (next) m_cacheFile.transferTo(next->m_cacheFile);
    else m_cacheFile.close(m_devFuncs, m_window->device());
    if (qEnvironmentVariableIsSet("RAY_LOG_DEVICE"))
        printf("Vulkan device %s\n", next ? "retained" : "released"), fflush(stdout);
    m_splatPass.reset();
    m_livePass.reset();
    m_levelPass.reset();
    if (m_land) m_land->releaseBuffers();
    if (m_falls) m_falls->release();
    m_landStarted = false;
    m_memoryPass.reset();
    m_shadowPass.reset();
    VkDevice dev = m_window->device();

    releaseDistant();
    if (m_lakeBuffer) { m_devFuncs->vkDestroyBuffer(dev, m_lakeBuffer, nullptr); m_lakeBuffer = VK_NULL_HANDLE; }
    if (m_lakeMemory) { m_devFuncs->vkFreeMemory(dev, m_lakeMemory, nullptr); m_lakeMemory = VK_NULL_HANDLE; }
    if (m_blockBuffer) { m_devFuncs->vkDestroyBuffer(dev, m_blockBuffer, nullptr); m_blockBuffer = VK_NULL_HANDLE; }
    if (m_blockMemory) { m_devFuncs->vkFreeMemory(dev, m_blockMemory, nullptr); m_blockMemory = VK_NULL_HANDLE; }
    if (m_cameraHistoryBuffer) { m_devFuncs->vkDestroyBuffer(dev, m_cameraHistoryBuffer, nullptr); m_cameraHistoryBuffer = VK_NULL_HANDLE; }
    if (m_cameraHistoryBufferMemory) { m_devFuncs->vkFreeMemory(dev, m_cameraHistoryBufferMemory, nullptr); m_cameraHistoryBufferMemory = VK_NULL_HANDLE; }

    for (int i = 0; i < TIMESTAMP_RING; i++) {
        if (m_timestampPools[i]) {
            m_devFuncs->vkDestroyQueryPool(dev, m_timestampPools[i], nullptr);
            m_devFuncs->vkDestroyQueryPool(dev, m_markPools[i], nullptr);
            m_markPools[i] = VK_NULL_HANDLE;
            m_marks[i].clear();
            m_timestampPools[i] = VK_NULL_HANDLE;
        }
    }

    releaseStatsPlate();
    if (m_presentPipeline) {
        m_devFuncs->vkDestroyPipeline(dev, m_presentPipeline, nullptr);
        m_presentPipeline = VK_NULL_HANDLE;
    }
    if (m_feedbackMemory) {
        m_devFuncs->vkUnmapMemory(dev, m_feedbackMemory);
        m_devFuncs->vkDestroyBuffer(dev, m_feedbackBuffer, nullptr);
        m_devFuncs->vkFreeMemory(dev, m_feedbackMemory, nullptr);
        m_feedbackMemory = VK_NULL_HANDLE;
        m_feedbackBuffer = VK_NULL_HANDLE;
        m_feedback = nullptr;
    }
    if (m_computePipeline) {
        m_devFuncs->vkDestroyPipeline(dev, m_computePipeline, nullptr);
        for (const auto& [pass, pipeline] : m_passPipelines) m_devFuncs->vkDestroyPipeline(dev, pipeline, nullptr);
        m_passPipelines.clear();
        m_exportPass = {};
        for (auto pipeline : m_shapePipelines) m_devFuncs->vkDestroyPipeline(dev, pipeline, nullptr);
        if (m_lakeLooks) m_devFuncs->vkDestroyPipeline(dev, m_lakeLooks, nullptr);
        m_lakeLooks = VK_NULL_HANDLE;
        if (m_seaPass) m_devFuncs->vkDestroyPipeline(dev, m_seaPass, nullptr);
        m_seaPass = VK_NULL_HANDLE;
        m_shapePipelines.clear();
        m_computePipeline = VK_NULL_HANDLE;
    }
    if (m_pipelineLayout) {
        m_devFuncs->vkDestroyPipelineLayout(dev, m_pipelineLayout, nullptr);
        m_pipelineLayout = VK_NULL_HANDLE;
    }
    if (m_descriptorSetLayout) {
        m_devFuncs->vkDestroyDescriptorSetLayout(dev, m_descriptorSetLayout, nullptr);
        m_descriptorSetLayout = VK_NULL_HANDLE;
    }

    // Mesh geometry buffers
    if (m_meshVertexBuffer) {
        m_devFuncs->vkDestroyBuffer(dev, m_meshVertexBuffer, nullptr);
        m_meshVertexBuffer = VK_NULL_HANDLE;
    }
    if (m_meshVertexBufferMemory) {
        m_devFuncs->vkFreeMemory(dev, m_meshVertexBufferMemory, nullptr);
        m_meshVertexBufferMemory = VK_NULL_HANDLE;
    }
    if (m_meshTriBuffer) {
        m_devFuncs->vkDestroyBuffer(dev, m_meshTriBuffer, nullptr);
        m_meshTriBuffer = VK_NULL_HANDLE;
    }
    if (m_meshTriBufferMemory) {
        m_devFuncs->vkFreeMemory(dev, m_meshTriBufferMemory, nullptr);
        m_meshTriBufferMemory = VK_NULL_HANDLE;
    }
    if (m_meshBoundsBuffer) {
        m_devFuncs->vkDestroyBuffer(dev, m_meshBoundsBuffer, nullptr);
        m_meshBoundsBuffer = VK_NULL_HANDLE;
    }
    if (m_meshBoundsBufferMemory) {
        m_devFuncs->vkFreeMemory(dev, m_meshBoundsBufferMemory, nullptr);
        m_meshBoundsBufferMemory = VK_NULL_HANDLE;
    }
    if (m_meshInstanceBuffer) {
        m_devFuncs->vkDestroyBuffer(dev, m_meshInstanceBuffer, nullptr);
        m_meshInstanceBuffer = VK_NULL_HANDLE;
    }
    if (m_meshInstanceBufferMemory) {
        m_devFuncs->vkFreeMemory(dev, m_meshInstanceBufferMemory, nullptr);
        m_meshInstanceBufferMemory = VK_NULL_HANDLE;
    }

    // CSG buffers
    if (m_csgPrimitiveBuffer) {
        m_devFuncs->vkDestroyBuffer(dev, m_csgPrimitiveBuffer, nullptr);
        m_csgPrimitiveBuffer = VK_NULL_HANDLE;
    }
    if (m_csgPrimitiveBufferMemory) {
        m_devFuncs->vkFreeMemory(dev, m_csgPrimitiveBufferMemory, nullptr);
        m_csgPrimitiveBufferMemory = VK_NULL_HANDLE;
    }
    if (m_csgNodeBuffer) {
        m_devFuncs->vkDestroyBuffer(dev, m_csgNodeBuffer, nullptr);
        m_csgNodeBuffer = VK_NULL_HANDLE;
    }
    if (m_csgNodeBufferMemory) {
        m_devFuncs->vkFreeMemory(dev, m_csgNodeBufferMemory, nullptr);
        m_csgNodeBufferMemory = VK_NULL_HANDLE;
    }
    if (m_csgRootBuffer) {
        m_devFuncs->vkDestroyBuffer(dev, m_csgRootBuffer, nullptr);
        m_csgRootBuffer = VK_NULL_HANDLE;
    }
    if (m_csgRootBufferMemory) {
        m_devFuncs->vkFreeMemory(dev, m_csgRootBufferMemory, nullptr);
        m_csgRootBufferMemory = VK_NULL_HANDLE;
    }
    if (m_csgBVHBuffer) {
        m_devFuncs->vkDestroyBuffer(dev, m_csgBVHBuffer, nullptr);
        m_csgBVHBuffer = VK_NULL_HANDLE;
    }
    if (m_csgBVHBufferMemory) {
        m_devFuncs->vkFreeMemory(dev, m_csgBVHBufferMemory, nullptr);
        m_csgBVHBufferMemory = VK_NULL_HANDLE;
    }
    if (m_csgTransformBuffer) {
        m_devFuncs->vkDestroyBuffer(dev, m_csgTransformBuffer, nullptr);
        m_csgTransformBuffer = VK_NULL_HANDLE;
    }
    if (m_csgTransformBufferMemory) {
        m_devFuncs->vkFreeMemory(dev, m_csgTransformBufferMemory, nullptr);
        m_csgTransformBufferMemory = VK_NULL_HANDLE;
    }

    // Material buffer
    if (m_materialBuffer) {
        m_devFuncs->vkDestroyBuffer(dev, m_materialBuffer, nullptr);
        m_materialBuffer = VK_NULL_HANDLE;
    }
    if (m_materialBufferMemory) {
        m_devFuncs->vkFreeMemory(dev, m_materialBufferMemory, nullptr);
        m_materialBufferMemory = VK_NULL_HANDLE;
    }
    if (m_imageBuffer) {
        m_devFuncs->vkDestroyBuffer(dev, m_imageBuffer, nullptr);
        m_devFuncs->vkFreeMemory(dev, m_imageBufferMemory, nullptr);
        m_imageBuffer = VK_NULL_HANDLE;
        m_imageBufferMemory = VK_NULL_HANDLE;
    }
    destroyPictures();

    // Light buffer
    if (m_lightBuffer) {
        m_devFuncs->vkDestroyBuffer(dev, m_lightBuffer, nullptr);
        m_lightBuffer = VK_NULL_HANDLE;
    }
    if (m_lightBufferMemory) {
        m_devFuncs->vkFreeMemory(dev, m_lightBufferMemory, nullptr);
        m_lightBufferMemory = VK_NULL_HANDLE;
    }

    // Emissive light buffer
    if (m_emissiveLightBuffer) {
        m_devFuncs->vkDestroyBuffer(dev, m_emissiveLightBuffer, nullptr);
        m_emissiveLightBuffer = VK_NULL_HANDLE;
    }
    if (m_emissiveLightBufferMemory) {
        m_devFuncs->vkFreeMemory(dev, m_emissiveLightBufferMemory, nullptr);
        m_emissiveLightBufferMemory = VK_NULL_HANDLE;
    }

    // Gaussian buffer
    if (m_gaussianBuffer) {
        m_devFuncs->vkDestroyBuffer(dev, m_gaussianBuffer, nullptr);
        m_gaussianBuffer = VK_NULL_HANDLE;
    }
    if (m_gaussianBufferMemory) {
        m_devFuncs->vkFreeMemory(dev, m_gaussianBufferMemory, nullptr);
        m_gaussianBufferMemory = VK_NULL_HANDLE;
    }

    // Hardware ray tracing acceleration structures
    auto releaseStructure = [&](AccelerationStructure& as) {
        if (as.handle) m_vkDestroyAccelerationStructureKHR(dev, as.handle, nullptr);
        if (as.buffer) m_devFuncs->vkDestroyBuffer(dev, as.buffer, nullptr);
        if (as.memory) m_devFuncs->vkFreeMemory(dev, as.memory, nullptr);
        as = {};
    };
    m_worldTree.reset();
    releaseStructure(m_topLevel);
    for (auto& as : m_bottomLevels) releaseStructure(as);
    m_bottomLevels.clear();
    m_meshLevels.clear();

    // Caustics pipeline resources
    if (m_reversePipeline) {
        m_devFuncs->vkDestroyPipeline(dev, m_reversePipeline, nullptr);
        m_reversePipeline = VK_NULL_HANDLE;
    }
    if (m_guideBuffer) {
        m_devFuncs->vkDestroyBuffer(dev, m_guideBuffer, nullptr);
        m_devFuncs->vkFreeMemory(dev, m_guideMemory, nullptr);
        m_guideBuffer = VK_NULL_HANDLE;
        m_guideMemory = VK_NULL_HANDLE;
    }
    if (m_causticsPipeline) {
        m_devFuncs->vkDestroyPipeline(dev, m_causticsPipeline, nullptr);
        m_causticsPipeline = VK_NULL_HANDLE;
    }
    if (m_causticsPipelineLayout) {
        m_devFuncs->vkDestroyPipelineLayout(dev, m_causticsPipelineLayout, nullptr);
        m_causticsPipelineLayout = VK_NULL_HANDLE;
    }
    if (m_causticsDescriptorSetLayout) {
        m_devFuncs->vkDestroyDescriptorSetLayout(dev, m_causticsDescriptorSetLayout, nullptr);
        m_causticsDescriptorSetLayout = VK_NULL_HANDLE;
    }
    if (m_causticsDescriptorPool) {
        m_devFuncs->vkDestroyDescriptorPool(dev, m_causticsDescriptorPool, nullptr);
        m_causticsDescriptorPool = VK_NULL_HANDLE;
    }
    if (m_causticsPrimMaterialBuffer) {
        m_devFuncs->vkDestroyBuffer(dev, m_causticsPrimMaterialBuffer, nullptr);
        m_causticsPrimMaterialBuffer = VK_NULL_HANDLE;
    }
    if (m_causticsPrimMaterialBufferMemory) {
        m_devFuncs->vkFreeMemory(dev, m_causticsPrimMaterialBufferMemory, nullptr);
        m_causticsPrimMaterialBufferMemory = VK_NULL_HANDLE;
    }
    // Caustic hash buffer
    if (m_causticHashBuffer) {
        m_devFuncs->vkDestroyBuffer(dev, m_causticHashBuffer, nullptr);
        m_causticHashBuffer = VK_NULL_HANDLE;
    }
    if (m_causticHashBufferMemory) {
        m_devFuncs->vkFreeMemory(dev, m_causticHashBufferMemory, nullptr);
        m_causticHashBufferMemory = VK_NULL_HANDLE;
    }
    if (m_causticSheetBuffer) {
        m_devFuncs->vkDestroyBuffer(dev, m_causticSheetBuffer, nullptr);
        m_causticSheetBuffer = VK_NULL_HANDLE;
    }
    if (m_causticSheetBufferMemory) {
        m_devFuncs->vkFreeMemory(dev, m_causticSheetBufferMemory, nullptr);
        m_causticSheetBufferMemory = VK_NULL_HANDLE;
    }
    if (m_causticMeshSheetBuffer) {
        m_devFuncs->vkDestroyBuffer(dev, m_causticMeshSheetBuffer, nullptr);
        m_causticMeshSheetBuffer = VK_NULL_HANDLE;
    }
    if (m_causticMeshSheetBufferMemory) {
        m_devFuncs->vkFreeMemory(dev, m_causticMeshSheetBufferMemory, nullptr);
        m_causticMeshSheetBufferMemory = VK_NULL_HANDLE;
    }
}

bool RayRenderer::queueSplatExport(const QString& path, int views, int frames) {
    if (m_capturePending || !m_lensBuffer || !path.endsWith(".ply", Qt::CaseInsensitive) ||
        (m_splats && QFileInfo(path) == QFileInfo(QString::fromStdString(m_splats->path.string()))))
        return false;
    if (!m_exportPass.request()) return false;
    m_exportPath = path;
    ++m_exportSerial;
    m_bakeViews = views;
    m_bakeStart = m_totalFrames;
    m_bakeOrigin = m_camera;
    m_capturePending = true;
    m_captureFrames = frames;
    rememberLight(false); // the bake measures its own light
    m_window->setProperty("splatExport", true);
    m_window->requestUpdate();
    return true;
}

bool RayRenderer::nextBakeView() {
    if (m_bakeView + 1 >= m_bakeViews) return false;
    if (!m_bakeView) m_bakeOrigin = m_camera;
    ++m_bakeView;
    m_bakeStart = m_totalFrames;
    m_camera = m_bakeOrigin.sweep(m_bakeView, m_bakeViews);
    jumped();
    if (m_floor.enabled) m_camera.stayAbove(m_floor.y, m_bakeOrigin);
    markCameraMotion();
    return true;
}

void RayRenderer::finishCapture() {
    if (m_bakeView) {
        m_camera = m_bakeOrigin;
        markCameraMotion();
    }
    m_bakeView = 0;
    m_bakeViews = 1;
    m_writer.reset();
    m_readbackQueued = false;
    m_exportPath.clear();
    m_capturePending = false;
    m_lastFrameTime = 0;
    m_window->setProperty("splatExport", false);
    m_window->requestUpdate();
}

void RayRenderer::cancelExport() {
    if (exporting()) finishCapture(); // Destroying an uncommitted QSaveFile removes its temporary file.
}

void RayRenderer::startNextFrame() {
    // A scale-only request may keep the same desktop size, in which case
    // Qt never recreates the swapchain. Retire in-flight image users first.
    if (m_displayScale != m_requestedScale) {
        if (view_resolution::renderSize(m_window->swapChainImageSize(), m_requestedScale) != m_renderSize) {
            m_devFuncs->vkDeviceWaitIdle(m_window->device());
            releaseSwapChainResources();
            initSwapChainResources();
        } else m_displayScale = m_requestedScale;
    }
    if (!pipelinesReady(0)) {
        const int seconds = int(m_makingSince.elapsed() / 1000);
        if (!seconds && !m_needsImageTransition) return showNotice({});
        const auto why = QCoreApplication::translate("RayWindow", "Preparing the shaders for this graphics card.\nThis can take minutes the first time a scene of this kind is shown.");
        if (!std::exchange(m_toldPreparing, true)) printf("%s\n", qPrintable(QString(why).replace('\n', ' '))), fflush(stdout);
        const auto elapsed = QString("%1:%2").arg(seconds / 60).arg(seconds % 60, 2, 10, QChar('0'));
        return showNotice(m_needsImageTransition ? why + "\n\n" + elapsed :
                          QCoreApplication::translate("RayWindow", "Preparing the next view  %1").arg(elapsed));
    }
    // The first frame of a land takes seconds of its own.
    if (m_land && m_ground && !std::exchange(m_toldGrowing, true)) return showNotice(QCoreApplication::translate("RayWindow", "Growing the landscape."));
    m_frameLog.step("scene");
    // Temporary repro hook: force repeated swapchain recreations mid-run
    if (getenv("RAY_TEST_RESIZE") && m_frameIndex > 0 && m_frameIndex % 20 == 0) {
        static const QSize sizes[] = {{1100, 800}, {1920, 1200}, {2400, 1500},
                                      {900, 700}, {2560, 1400}, {800, 600}};
        m_window->resize(sizes[(m_frameIndex / 20) % 6]);
    }
    // For the tests, as after the loss of the graphics card: once the file with
    // this name exists, everything on the card goes and is made anew, one time.
    if (static const auto when = qEnvironmentVariable("RAY_TEST_RELEASE"); !when.isEmpty() && QFile::exists(when)) {
        static bool done = false;
        if (!std::exchange(done, true)) {
            m_devFuncs->vkDeviceWaitIdle(m_window->device());
            releaseSwapChainResources(), releaseResources();
            initResources(), initSwapChainResources();
            return startNextFrame();
        }
    }

    const bool preview = m_pendingEpoch && !m_epochFence;
    const bool followFocus = preview && std::holds_alternative<EpochFocus>(m_pendingEpoch->update);
    if (preview && !followFocus) applyEpoch(m_window->currentCommandBuffer());
    adoptSplats();
    if (m_land) {
        if (!m_landStarted) m_landStarted = showLevels(true) || !m_ground;
        if (m_landChanged) markCameraMotion();
        m_landChanged = false;
    }
    // Calculate FPS
    qint64 now = m_frameTimer.nsecsElapsed();
    const double interval = m_lastFrameTime ? (now - m_lastFrameTime) * 1e-6 : 0;
    // A frame-counted still gets a reproducible 60 Hz clock. Ignore time
    // spent suspended or compiling when the interactive meter resumes.
    m_meterMicros = m_capturePending || !m_lastFrameTime ? 16667u : uint32_t(std::clamp(interval * 1000., 0., 50000.));
    // A scene-view request supplies the very first camera. A separate
    // restore-view would have to wait for the opening frame's receipt.
    if (!m_totalFrames) {
        const auto token = static_cast<RayWindow*>(m_window)->takeLaunchRestore();
        QString reason;
        if (!token.isEmpty() && !restoreView(token, reason))
            qWarning("Rejected scene command: %s", qPrintable(reason));
    }
    // Apply the saved pose once. Keep it still while ordinary terrain
    // updates and GPU submissions prepare the first visible local page.
    const bool opening = !m_totalFrames || m_openingSurface.isValid();
    const bool restoring = m_restore.has_value() || m_openingSurface.isValid();
    // Keep live bodies, tracks and camera at their displayed pose during a menu export.
    const bool advance = !restoring && !m_bakeView && m_exportPath.isEmpty();
    // Reproduce the same sequence of rigid-body poses for GPU comparisons.
    static const bool fixedCapture = qEnvironmentVariableIsSet("RAY_FIXED_PHYSICS_CAPTURE");
    const bool fixedStep = !m_lastFrameTime || (fixedCapture && m_capturePending);
    if (advance && m_physics && m_physics->advance(fixedStep ? 1. / 60 : (now - m_lastFrameTime) * 1e-9)) {
        m_meshInstances.clear();
        const auto bodies = m_physics->instances();
        emit static_cast<RayWindow*>(m_window)->bodiesChanged(bodies, m_physics->selected(),
                                                              m_physics->paused());
        auto appendBody = [&](const PhysicsWorld::Instance& body) {
            auto mesh = m_bodyMeshes.at(body.shape);
            m_meshInstances.push_back({body.shape, body.transform,
                                       m_materials.find(body.material), mesh, true, body.updateProbe});
        };
        for (const auto& body : bodies) appendBody(body);
        if (auto chain = m_physics->chain()) appendBody(*chain);
        m_meshDirty = true;
        m_causticsNeedUpdate = true;
        markCameraMotion();
    }
    if (advance && trackClockRuns())
        advanceTracks(m_window->currentCommandBuffer(), m_lastFrameTime ? (now - m_lastFrameTime) * 1e-9 : 0);
    m_renderRate.frame(interval);
    if (m_lastFrameTime > 0 || m_autoSpin || autoOrbit()) {
        const float frameMs = m_lastFrameTime ? float(interval) : 16.67f;
        if (advance && m_autoSpin && !m_meshInstances.empty()) {
            // 60 degrees per second about a tilted world axis
            rotateFirstMeshInstance(0.3f, 1.0f, 0.2f, 60.0f * std::min(frameMs, 100.0f) / 1000.0f);
        }
        if (advance && autoOrbit()) {
            m_camera.orbit(m_orbitSpeed * std::min(frameMs, 100.f) / 1000.f);
            markCameraMotion();
        }
    }
    if (advance && windy() && m_lastFrameTime) m_windTime += std::min(.1, (now - m_lastFrameTime) * 1e-9);
    // The shaders for bodies wait until the tiles of the land are there, and nobody
    // needs them for a picture from the command line.
    if (m_falls) manageBodyShaders();
    if (advance && m_ground && m_falls && m_totalFrames && !m_land->waiting() && static_cast<RayWindow*>(m_window)->stays()) startBodyShaders(false);
    if (advance && m_falls) m_falls->advance(m_lastFrameTime ? (now - m_lastFrameTime) * 1e-9 : 1. / 60);
    if (bodiesShow()) m_bodyShaders.inFlight |= 1u << m_window->currentFrame();
    if (m_motion.pending() && !restoring) samplePointer(interval);
    if (advance && travelling()) m_land->fly(m_lastFrameTime ? (now - m_lastFrameTime) * 1e-9 : 0.);
    else if (advance && m_walking) advanceWalk(m_lastFrameTime ? (now - m_lastFrameTime) * 1e-9 : 1. / 60, now);
    // Compose with this frame's sampled controls before following the focus.
    if (followFocus && m_pendingEpoch) applyEpoch(m_window->currentCommandBuffer());
    const auto around = m_camera.target();
    const std::array orbit{around.x(), around.y(), around.z(), m_camera.distance(), m_orbitSpeed};
    if (orbit != m_reportedOrbit) {
        m_reportedOrbit = orbit;
        emit static_cast<RayWindow*>(m_window)->orbitChanged(orbit[0], orbit[1], orbit[2], orbit[3], orbit[4]);
    }
    if (const auto here = place(); here && !(here == m_reportedPlace)) {
        m_reportedPlace = here;
        emit static_cast<RayWindow*>(m_window)->placeChanged();
    }
    m_lastFrameTime = now;
    const auto frame = m_window->currentFrame();
    if (m_stats) noteFrame(interval);
    if (!m_frameIndex || m_field.clear || m_field.relight) {
        m_refineStart = m_frameTimer.elapsed();
        m_quietFrames = 0;
    }
    if (m_frameIndex >= uint32_t(m_window->concurrentFrameCount())) {
        // Bound idle redraws when a close view exceeds the directional cache.
        const bool glossy = !m_field.room && m_frameIndex < 96 && m_feedback[4 * frame + 1];
        const bool aa = m_aaFrames >= uint32_t(m_window->concurrentFrameCount()) && m_feedback[4 * frame + 2];
        m_quietFrames = (m_feedback[4 * frame] || glossy || aa) ? 0 : m_quietFrames + 1;
        const bool busy = m_feedback[4 * frame] || glossy || photonsPending() || lampsSettling();
        m_lightQuiet = busy ? 0 : m_lightQuiet + 1;
        m_lightBusy = m_lightQuiet < 4 ? m_lightBusy + 1 : 0;
    }

    const QSize sz = m_renderSize;
    QString title;
    if (!m_field.room) {
        title = QString("Ray · %1×%2 · %3 render fps · %4 field frames · %5 photon passes")
            .arg(sz.width()).arg(sz.height()).arg(fps() > 0 ? QString::number(fps(), 'f', 1) : QStringLiteral("…")).arg(m_field.frame+1).arg(m_causticPasses);
        if (m_splatPass) {
            title += QString(" · %1 splats").arg(m_splats->count);
            if (m_physics) {
                auto stats = m_physics->surfaceStats();
                emit static_cast<RayWindow*>(m_window)->contactsChanged(
                    stats.warmTiles, stats.capacity, stats.fineFaces, stats.evictions);
                title += " · G mesh";
                if (stats.capacity)
                    title += QString(" · %1/%2 tiles · %3 contact faces").arg(stats.warmTiles)
                                 .arg(stats.capacity).arg(stats.fineFaces);
            }
        }
        if (m_gpuFrameMs > 0) m_shownGpuMs += (m_gpuFrameMs - m_shownGpuMs) * (m_shownGpuMs > 0 ? .1f : 1.f);
        title += QString(" · %1 ms GPU").arg(m_shownGpuMs, 0, 'f', 1);
        if (const auto lamps = m_lights.emissiveCount()) title += QString(" · %1 lamps").arg(lamps);
        if (m_shadowPass && !m_field.room) title += QString(" · %1 shadow cells").arg(m_feedback[4 * m_window->currentFrame() + 3]);
        title += lightMemoryStatus();
        title += levelStatus();
        if (m_worldTree && (m_exposure || meter() != 0)) title += QString(" · exposure %1%2").arg(m_exposure, 0, 'f', 1).arg(!m_eyeAdapts ? " fixed" : m_centered ? " camera" : "");
        if (m_showSplats) title += m_livePass ? QString(" · %1 live splats").arg(liveSplatCount()) : " · placing splats…";
        // Changing a decorated title can invalidate the desktop every frame.
        // Keep per-frame counters and logging independent of title updates.
        if (!m_lastFrameTitle || !interval || now - m_lastFrameTitle >= 250000000) {
            m_window->setTitle(title);
            m_lastFrameTitle = now;
        }
        if (qEnvironmentVariableIsSet("RAY_LOG_TITLE") && m_totalFrames % 20 == 0) qInfo("%s", qPrintable(title));
    }

    if (m_field.room) {
        m_window->setTitle(QString("Ray · %1 · %2 passes · R finish · M move · G coverage · V caustics · C clear · Home")
            .arg(m_field.bounce ? "Indirect" : m_field.coverage ? "Coverage" : m_field.flux ? "Caustics" : m_field.polished ? "Polished" : "Room field")
            .arg(std::min(1024u,m_field.frame+1)));
    }
    VkCommandBuffer cmdBuf = m_window->currentCommandBuffer();
    const auto recording = m_frameTimer.nsecsElapsed();
    m_frameLog.step("begin");
    recordComputeCommands(cmdBuf);
    // The first picture can create additional display and HUD pipelines.
    // Keep the flag per device, since the frame counter survives a reset.
    if (std::exchange(m_checkpointVisible, false))
        m_cacheFile.checkpoint(m_devFuncs, m_window->device());
    m_recordedPlace = place(); // only now, since recording can take the camera elsewhere
    m_outdated = false;

    m_frameIndex++;
    m_totalFrames++;

    const auto recorded = m_frameTimer.nsecsElapsed();
    m_frameLog.step("submit");
    const auto submitted = view();
    if (m_frameLog) {
        m_frameLog.count("scene-serial", m_sceneSerial);
        m_frameLog.count("recorded-frame", submitted.frame);
        if (submitted.windTime) m_frameLog.count("wind-us", std::llround(*submitted.windTime * 1e6));
        m_frameLog.count("handoff-ns", FrameLog::monotonicNs());
    }
    const bool loading = m_openingSurface.isValid();
    if (m_presentation) {
        if (loading) m_presentation->request("loading", 0, m_scenePath);
        else m_presentation->request("frame", submitted.frame, m_scenePath, cameraReport());
    }
    m_window->frameReady();
    if (!loading && !exporting() && m_window->isExposed() && m_window->isValid() &&
        m_renderSize == submitted.pixels)
        m_submitted = submitted;
    else
        m_submitted.reset();
    if (preview && m_pendingEpoch) fenceEpoch();
    if (m_timeFirstSubmit && m_submitted) {
        m_timeFirstSubmit = false;
        shaderTiming::event("submitted", 0);
    }
    if (restoring) m_restore.reset();
    if (restoring && !loading) {
        const bool completed = m_submitted && m_devFuncs->vkQueueWaitIdle(m_window->graphicsQueue()) == VK_SUCCESS;
        if (opening) m_openingView = completed;
        else emit static_cast<RayWindow*>(m_window)->viewRestored(completed);
    }
    m_frameLog.step("between"); // until the next frame, in whose line it shows
    // Milliseconds: from frame to frame, before recording, recording, submitting, and on the GPU,
    // which is that of an earlier frame. Then the steps of frame_log.h.
    if (m_frameLog) printf("frame %.2f %.2f %.2f %.2f %.2f %s%s\n", interval, (recording - now) * 1e-6, (recorded - recording) * 1e-6,
                          (m_frameTimer.nsecsElapsed() - recorded) * 1e-6, m_gpuFrameMs, qPrintable(m_frameNotes), m_frameLog.take().c_str());
    m_frameNotes.clear();
    if (loading) {
        m_window->requestUpdate();
        return;
    }
    if (opening) emit static_cast<RayWindow*>(m_window)->firstFrame();
    if (m_capturePending && m_captureFrames && captureProgress() >= m_captureFrames) {
        // Read back only after Qt has submitted the final frame of this stop.
        if (exporting() && !m_readbackQueued) {
            m_readbackQueued = true;
            auto* window = static_cast<RayWindow*>(m_window);
            const auto size = m_renderSize;
            const auto pose = m_camera;
            QTimer::singleShot(0, window, [window, size, pose, serial=m_exportSerial] {
                auto* r = window->renderer();
                if (!r || !r->exporting() || serial != r->m_exportSerial) return;
                r->m_readbackQueued = false;
                const auto path = r->m_exportPath;
                bool ok = r->renderSize() == size && r->camera() == pose && r->saveScreenshot(path);
                if (ok && r->nextBakeView()) {
                    emit window->exportProgress(r->m_bakeView, r->m_bakeViews);
                    return;
                }
                r->finishCapture();
                emit window->exportFinished(path, ok);
            });
        }
        return;
    }
    // For tests/live_splats.py: hide the window for a second.
    static const int hides = qEnvironmentVariableIntValue("RAY_TEST_HIDE");
    if (hides && m_totalFrames == uint32_t(hides))
        QTimer::singleShot(0, m_window, [this, window = m_window] {
            window->hide();
            QTimer::singleShot(1000, window, [this, window, before = m_totalFrames] {
                printf("Hidden for a second with %u frames\n", uint32_t(m_totalFrames - before)), fflush(stdout);
                window->show();
            });
        });
    // For tests/turned_view.py: the first frame of each new view. Here and now,
    // since another frame may already be asked for.
    static const QString firstFrames = qEnvironmentVariable("RAY_SAVE_FIRST");
    static RayCamera saved;
    if (!firstFrames.isEmpty() && !(m_camera == saved)) {
        saved = m_camera;
        saveScreenshot(firstFrames);
    }
    // Allow four stagger phases and a fifth sweep to reclaim unseen slots.
    // Always complete the first full-resolution sweep, even on a short timer.
    const bool photons = photonsPending();
    const bool refine = (m_displaySlices > 1 && m_frameIndex <= m_displaySlices) ||
        ((photons || m_quietFrames < 5 * m_displaySlices || (m_aaFrames && m_aaRounds)) &&
         (!m_budgetMs || m_frameTimer.elapsed() - m_refineStart < m_budgetMs));
    if (trackClockRuns() ||
        (m_physics && m_physics->running()) || m_capturePending || autoOrbit() || travelling() || (m_walking && m_walkBusy) || (m_autoSpin && !m_meshInstances.empty()) ||
        m_field.probes.pending || m_placing.valid() || (m_memoryPass && ++m_memoryRest < 120) || levelsSettling() || lampsSettling() || windy() || (m_land && (m_landChanged || m_land->busy() || m_falls->running())) || refine) {
        m_window->requestUpdate();
        // The next update comes when the screen has taken this frame. A GPU
        // that misses a refresh would then rest until the one after, and lower
        // its clock as well. When a quarter of the frames come late, one frame
        // more keeps it at work, until frames take less than half a refresh.
        // No others follow until the screen asks, so a hidden window rests. A
        // Wayland desktop without fifo-v1 may hold that one frame, and with it
        // this thread, until the window shows again.
        const double refresh = 1000 / std::max(30., m_window->screen() ? double(m_window->screen()->refreshRate()) : 60.);
        m_late = m_late << 1 | uint32_t(interval > 1.3 * refresh);
        if (qPopulationCount(m_late) >= 8) m_hurry = true;
        else if (m_gpuFrameMs < .5 * refresh) m_hurry = false;
        if (!m_ahead && m_hurry && !m_capturePending) {
            m_ahead = true;
            auto* window = m_window;
            QTimer::singleShot(0, window, [window] {
                QEvent more(QEvent::UpdateRequest);
                QCoreApplication::sendEvent(window, &more);
            });
        } else
            m_ahead = false;
    } else {
        if (!title.isEmpty()) m_window->setTitle(title);
        m_lastFrameTime = 0;
    }
}

VkShaderModule RayRenderer::createShaderModule(const QString& path, bool optional) {
    const auto code = ShaderCache::bytecode(path);
    if (optional && code.isEmpty()) return VK_NULL_HANDLE;
    if (code.isEmpty())
        qFatal("Missing, unreadable or invalid SPIR-V at startup: %s. Finish building shaders and restart Ray.", qPrintable(path));

    VkShaderModuleCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    createInfo.codeSize = code.size();
    createInfo.pCode = reinterpret_cast<const uint32_t*>(code.constData());

    VkShaderModule shaderModule;
    if (m_devFuncs->vkCreateShaderModule(m_window->device(), &createInfo, nullptr, &shaderModule) != VK_SUCCESS) {
        if (optional) return VK_NULL_HANDLE;
        qFatal("Failed to create shader module: %s", qPrintable(path));
    }
    return shaderModule;
}

void RayRenderer::createStorageImage() {
    QSize sz = m_renderSize;

    // Output image (8-bit for display)
    if (!m_storageImage) {
        createImage(sz.width(), sz.height(), VK_FORMAT_R8G8B8A8_UNORM,
                    VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                    m_storageImage, m_storageImageMemory);
        m_storageImageView = createImageView(m_storageImage, VK_FORMAT_R8G8B8A8_UNORM);
    }

    // The live focus controls can open the aperture without a scene reload.
    // If a viewport exceeds the storage range, keep the physical lens.
    const auto& limits = m_window->physicalDeviceProperties()->limits;
    const VkDeviceSize pixels = VkDeviceSize(sz.width()) * sz.height();
    const VkDeviceSize masks = VkDeviceSize((sz.width()+31)/32) * sz.height();
    // Open-pupil work and pinhole AA never coexist. The second plane holds
    // the running estimates, with 32768 queue slots after it (lens.glsl).
    const VkDeviceSize aaBytes = 20 + (2*pixels + 32768) * 16;
    m_aaStorage = !m_field.room && aaBytes <= limits.maxStorageBufferRange;
    m_aaFrames = 0;
    const VkDeviceSize lensBytes = m_aaStorage ? aaBytes : 20 + (pixels + masks) * 16;
    if (lensBytes <= limits.maxStorageBufferRange)
        createBuffer(lensBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT |
                     VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                     VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                     m_lensBuffer, m_lensMemory);

    if (!m_cameraHistoryBuffer) {
        // The fixed probe, per-owner lookup table and local cubes share
        // the camera binding and survive window resizes.
        const VkDeviceSize header = cameraHeader;
        const VkDeviceSize bytes = m_radianceProbe.sizeInBytes();
        VkDeviceSize total = header + bytes;
        if (m_splats && (!m_probeRoots.empty() ||
            std::any_of(m_meshInstances.begin(), m_meshInstances.end(), [](const auto& m){ return m.updateProbe; }) ||
            (m_physics && std::any_of(m_physics->scene().bodies.begin(), m_physics->scene().bodies.end(),
                [](const auto& b){ return b.second.updateProbe; })))) {
            size_t owners = m_csgScene.nodeCount() + (m_physics ? PhysicsWorld::capacity + 1 : m_meshInstances.size());
            using Probes = LightField::ProbeSchedule;
            size_t extra = owners*sizeof(Probes::Entry) + (owners+1)*6*Probes::faceWords*4;
            if (total + extra <= limits.maxStorageBufferRange) {
                m_field.probes.init(owners, bytes/4);
                total += extra;
            } else qWarning("Local probes exceed the device buffer range, using the fixed environment");
        }
        createBuffer(total, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                     bytes ? VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT
                           : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                     m_cameraHistoryBuffer, m_cameraHistoryBufferMemory);
        if (bytes) {
            void* data;
            if (m_devFuncs->vkMapMemory(m_window->device(), m_cameraHistoryBufferMemory, 0,
                                        header + bytes, 0, &data) != VK_SUCCESS)
                qFatal("Failed to upload environment probe");
            memcpy(static_cast<char*>(data) + header, m_radianceProbe.constBits(), bytes);
            m_devFuncs->vkUnmapMemory(m_window->device(), m_cameraHistoryBufferMemory);
        }
    }
    m_prevCamValid = false;

    m_needsImageTransition = true;
}

void RayRenderer::createSceneBuffers() {
    // Create CSG, material, and light buffers
    createCSGBuffers();
    createMaterialBuffer();
    if (!m_field.room) createImageBuffer();
    createLightBuffer();
    createEmissiveLightBuffer();
    createGaussianBuffer();
    createMeshBuffers();

    // Hardware ray tracing acceleration structures
    if (!m_field.room) {
        scanCausticSources();
        loadRayTracingFunctions();
        buildAccelerationStructures();
        createWorldTree();
        if (m_land) m_land->createBuffers();
    }
}

// Keep one local bound per asset for lens culling and field invalidation.
// The device builds the actual triangle hierarchy once, independent of poses.
uint32_t RayRenderer::appendLocalMesh(const parametric::Mesh& mesh) {
    const auto verts = mesh.toGPUVertices();
    const auto tris = mesh.toGPUTriangles();
    const auto vertBase = uint32_t(m_meshVertices.size());
    const auto triBase = uint32_t(m_meshTriangles.size());
    parametric::AABB box;
    for (const auto& v : verts) box.expand(parametric::Vec3(v.px, v.py, v.pz));
    m_meshVertices.insert(m_meshVertices.end(), verts.begin(), verts.end());
    for (auto t : tris) {
        t.v0 += vertBase;
        t.v1 += vertBase;
        t.v2 += vertBase;
        m_meshTriangles.push_back(t);
    }
    m_meshBounds.push_back({box.min.x, box.min.y, box.min.z, triBase,
                            box.max.x, box.max.y, box.max.z, uint32_t(tris.size())});
    static const bool spectralDetail = qEnvironmentVariable("RAY_SHAPE_DETAIL", "1").toInt() == 1;
    const uint8_t spectrum = spectralDetail ? mesh.spectrum : 0;
    if (spectrum && qEnvironmentVariableIsSet("RAY_LOG_LAND"))
        printf("mesh %zu detail bands %u %u\n", m_meshRanges.size(), spectrum & 7u, spectrum >> 3u);
    m_meshRanges.push_back({vertBase, uint32_t(verts.size()), triBase, uint32_t(tris.size()), mesh.opticalPieces, spectrum, mesh.aggregate && !mesh.opticalPieces.empty()});
    return uint32_t(m_meshRanges.size() - 1);
}


// Order small dynamic buffer updates between compute dispatches. Multiple
// input events in one frame coalesce into a single upload.
void RayRenderer::updateStorage(QVulkanDeviceFunctions* dev,VkCommandBuffer cmd,
                                VkBuffer buffer,size_t size,const void* data, VkDeviceSize start) {
    VkMemoryBarrier sync{};
    sync.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    sync.srcAccessMask=VK_ACCESS_SHADER_READ_BIT;
    sync.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
    dev->vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT,0,1,&sync,0,nullptr,0,nullptr);
    for (size_t offset=0;offset<size;offset+=65536) {
        dev->vkCmdUpdateBuffer(cmd,buffer,start+offset,std::min<size_t>(65536,size-offset),
                               static_cast<const char*>(data)+offset);
    }
    sync.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
    sync.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
    dev->vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,1,&sync,0,nullptr,0,nullptr);
}

void RayRenderer::applyCamera(const parametric::SceneCamera& camera) {
    const auto& target = camera.target;
    const double x = camera.eye[0] - target[0], y = camera.eye[1] - target[1], z = camera.eye[2] - target[2];
    m_camera.circle(QVector3D(target[0], target[1], target[2]), std::hypot(x, y, z), std::atan2(x, z), std::atan2(y, std::hypot(x, z)));
    if (m_land) m_land->cameraFromStart(&camera.eye);
}

void RayRenderer::uploadLights(VkCommandBuffer cmd) {
    const auto lights = m_lights.buildBuffer();
    updateStorage(m_devFuncs, cmd, m_lightBuffer, lights.size() * sizeof(lights[0]), lights.data());
}

void RayRenderer::applyTrackCamera(const parametric::SceneData& frame) {
    const auto& changed = m_scene->animated;
    if (changed.count("camera") && !autoOrbit()) applyCamera(*frame.camera);
    if (changed.count("aperture")) m_render.aperture = frame.render.aperture;
    if (changed.count("focus-distance")) m_render.focusDistance = frame.render.focusDistance;
    if (changed.count("focal-length")) {
        m_render.focalLength = frame.render.focalLength;
        m_camera.filmScale = 24.f / m_render.focalLength;
    }
}

bool RayRenderer::trackClockRuns() const {
    return m_scene && !m_tracksPaused && m_scene->playing(m_trackTime) && (!m_physics || !m_physics->paused());
}

void RayRenderer::advanceTracks(VkCommandBuffer cmd, double dt) {
    if (!m_seeking) m_trackTime += std::min(dt, .1);
    m_tracksPaused = m_seeking;
    m_seeking = false;
    parametric::SceneData frame;
    try {
        frame = parametric::SceneLoader::sample(*m_scene, m_trackTime);
        if (frame.csg.rootCount() != m_csgScene.rootCount() ||
            frame.csg.primitiveCount() != m_csgScene.primitiveCount() ||
            frame.materials.count() > m_materials.count() ||
            frame.lights.pointLights.size() > m_lights.pointLights.size() ||
            (m_scene->animated.count("camera") && !frame.camera) ||
            (m_scene->animated.count("instance") && frame.patchInstances.size() != ownInstances()))
            throw std::runtime_error("Track changed the scene layout");
    } catch (const std::exception& ex) {
        qWarning("Animation stopped at %.3fs: %s", m_trackTime, ex.what());
        m_scene.reset();
        return;
    }
    const auto& changed = m_scene->animated;
    if (!m_walking) applyTrackCamera(frame);
    if (changed.count("background")) m_background = frame.background;
    auto upload = [&](VkBuffer buffer, const auto& values) {
        if (!values.empty())
            updateStorage(m_devFuncs, cmd, buffer, values.size() * sizeof(values[0]), values.data());
    };
    if (changed.count("instance")) {
        std::map<std::string, std::vector<const parametric::PatchInstance*>> groups;
        for (const auto& p : frame.patchInstances)
            groups[m_scene->objMeshes.count(p.patchGroupName) ? p.patchGroupName : ""].push_back(&p);
        size_t i = 0, first = ownInstances(), end = 0;
        for (const auto& group : groups) {
            for (const auto* p : group.second) {
                auto& x = m_meshInstances.at(i).xform;
                const auto before = x;
                x.px = p->x;
                x.py = p->y;
                x.pz = p->z;
                x.scale = p->scale;
                x.rotation = parametric::Quat::fromEulerXYZ(p->rotX, p->rotY, p->rotZ);
                if (m_land && i < m_land->authored.size()) {
                    m_land->authored[i] = x;
                    if (m_land->frame.at != m_land->placement.at)
                        x = m_land->frame.placed(m_land->placement, x);
                }
                if (memcmp(&before, &x, sizeof(x))) {
                    meshMoved(i);
                    first = std::min(first, i);
                    end = i + 1;
                }
                ++i;
            }
        }
        if (end) {
            if (m_land) {
                // Land appends its own terrain, plant and falling-body slots.
                // Update the same instance records and TLAS as live bodies.
                moveInstances(cmd, uint32_t(first), uint32_t(end - first));
                m_treeDirty = true;
                if (m_causticsActive) updateCausticGridBounds();
            } else m_meshDirty = true;
            m_causticsNeedUpdate = true;
        }
    }
    const bool shapes = changed.count("shape");
    const bool materials = changed.count("material") || changed.count("materials");
    const bool lights = changed.count("sun") || changed.count("light");
    // Emitters that move or change their glow leave every receiver in place.
    // A track that holds still leaves everything in place.
    bool onlyLights = true, anything = false;
    if (materials) {
        frame.materials.overrideDispersion(m_dispersionOverride);
        // A liquid can change its scattering without changing the glass
        // material that shapes use. Water reads its own table each frame.
        if (m_land && !frame.liquids.empty()) {
            bool waves = false;
            auto sample = [&](LiveLand::Lake& lake) {
                const auto found = frame.liquids.find(lake.name);
                if (found == frame.liquids.end()) return;
                const auto& a = lake.liquid;
                const auto& b = found->second;
                const auto ior = frame.materials.materials().at(frame.materials.find(lake.name)).ior;
                const bool motion = a.density != b.density || a.tension != b.tension;
                if (!motion && a.absorb == b.absorb && a.scatter == b.scatter && a.ahead == b.ahead && a.deep == b.deep && lake.ior == ior) return;
                waves |= motion;
                lake.liquid = b;
                lake.ior = ior;
                anything = true;
                onlyLights = false;
            };
            if (m_land->sea) sample(*m_land->sea);
            for (auto& lake : m_land->lakes) sample(lake);
            if (waves) m_land->makeWaves();
        }
        const uint32_t emissive = uint32_t(parametric::MaterialType::Emissive);
        for (size_t i = 0; i < frame.materials.count(); ++i) {
            const auto &before = m_materials.materials()[i], &after = frame.materials.materials()[i];
            anything |= memcmp(&before, &after, sizeof(after)) != 0;
            if ((before.type != emissive || after.type != emissive) && memcmp(&before, &after, sizeof(after)))
                onlyLights = false;
        }
    }
    if (shapes) {
        const auto& before = m_csgScene;
        bool moved = false;
        std::vector<char> glows(before.primitiveCount());
        for (const auto& node : before.nodes())
            if (node.type == uint32_t(parametric::CSGNodeType::Primitive))
                glows[node.left] = m_materials.materials()[node.materialId].type == uint32_t(parametric::MaterialType::Emissive);
        for (size_t i = 0; i < glows.size(); ++i) {
            if (!memcmp(&before.primitives()[i], &frame.csg.primitives()[i], sizeof(before.primitives()[i])) &&
                !memcmp(&before.transforms()[i], &frame.csg.transforms()[i], sizeof(before.transforms()[i]))) continue;
            moved = anything = true;
            if (!glows[i]) onlyLights = false;
        }
        // Cached sun and lamp tests include these solids. Change their key
        // without filling the entire landscape ray buffer on every step.
        // A unit step would reuse the previous key of an adjacent splat.
        if (moved && m_worldTree) m_worldTree->shapeRevision += 0x9e3779b9u;
    }
    if (shapes) {
        m_csgScene = std::move(frame.csg);
        m_csgBVH.build(m_csgScene);
        std::vector<uint32_t> roots;
        for (auto index : m_csgBVH.rootIndices)
            roots.push_back(m_csgScene.roots()[index]);
        upload(m_csgRootBuffer, roots);
        upload(m_csgBVHBuffer, m_csgBVH.nodes);
        upload(m_csgPrimitiveBuffer, m_csgScene.primitives());
        upload(m_csgTransformBuffer, m_csgScene.transforms());
    }
    if (materials) {
        // The renderer may have appended fallback physics materials.
        upload(m_materialBuffer, frame.materials.materials());
        m_materials.updatePrefix(frame.materials);
    }
    if (lights) {
        const auto before = m_lights.buildBuffer();
        // The size of the sun and the sky are not in that buffer.
        anything |= m_lights.skyAmbient() != frame.lights.skyAmbient() ||
                    m_lights.sunAngularRadius() != frame.lights.sunAngularRadius();
        m_lights.sun = frame.lights.sun;
        if (m_land) m_land->sunFromStart();
        std::copy(frame.lights.pointLights.begin(), frame.lights.pointLights.end(), m_lights.pointLights.begin());
        const auto after = m_lights.buildBuffer();
        anything |= memcmp(before.data(), after.data(), after.size() * sizeof(after[0])) != 0;
        upload(m_lightBuffer, after);
    }
    if (anything) {
        findEmissiveLights();
        upload(m_emissiveLightBuffer, m_lights.emissiveBuffer());
        // The indirect-light cache is invalid once a surface moves.
        if (onlyLights && !m_field.room && !m_field.clear) {
            m_field.follow = true;
            m_field.remembered = m_memoryPass && !lights;
            m_memoryRest = 0;
        }
        else m_field.clear = true;
        m_sheetBands = 0;
        m_causticsNeedUpdate = true;
        if (m_causticsActive) updateCausticGridBounds();
    }
    markCameraMotion();
}

// Project the asset box with the absolute value of each transform row.
// The padding covers surface offsets and boundary roundoff.
RayRenderer::WorldBounds RayRenderer::worldBounds(uint32_t meshId, const float* matrix) const {
    const auto& b = m_meshBounds[meshId];
    WorldBounds result{};
    for (int j = 0; j < 3; ++j) {
        const float* row = matrix + 4 * j;
        const float center = row[3] + .5f * (row[0] * (b.minX + b.maxX) + row[1] * (b.minY + b.maxY) +
                                             row[2] * (b.minZ + b.maxZ));
        const float radius =
            .5f * (std::abs(row[0]) * (b.maxX - b.minX) + std::abs(row[1]) * (b.maxY - b.minY) +
                   std::abs(row[2]) * (b.maxZ - b.minZ)) + .002f;
        result.lo[j] = center - radius;
        result.hi[j] = center + radius;
    }
    return result;
}

void RayRenderer::markReflectionChange(const parametric::GPUMeshInstance& instance) {
    auto& grid = m_field.changes;
    const auto box = worldBounds(instance.meshId, instance.worldFromLocal);
    int lo[3], hi[3];
    for (int j = 0; j < 3; ++j) {
        auto cell = [&](float v) {
            return int(std::clamp((v - grid.origin[j]) * grid.scale[j], 0.f, 7.f));
        };
        lo[j] = cell(box.lo[j]);
        hi[j] = cell(box.hi[j]);
    }
    const uint32_t row = ((1u << (hi[0] - lo[0] + 1)) - 1u) << lo[0];
    for (int z = lo[2]; z <= hi[2]; ++z)
        for (int y = lo[1]; y <= hi[1]; ++y)
            grid.words[2 * z + y / 4] |= row << (8 * (y % 4));
}

// Put instances that no frame in flight shows at another place.
void RayRenderer::moveInstances(VkCommandBuffer cmd, uint32_t first, uint32_t count) {
    std::vector<parametric::GPUMeshInstance> gpu(count);
    for (uint32_t i = 0; i < count; ++i) {
        const auto& rec = m_meshInstances[first + i];
        rec.xform.localFromWorld(gpu[i].localFromWorld);
        rec.xform.worldFromLocal(gpu[i].worldFromLocal);
        gpu[i].meshId = rec.meshId;
        gpu[i].materialId = rec.materialId;
        gpu[i].flags = (rec.moves ? 2u : 0u) | (rec.ground ? 8u : 0u) | (rec.plant ? 16u : 0u) | (rec.falls ? 32u : 0u) | (rec.awake ? 64u : 0u) | rec.tile << 8;
        gpu[i].changedPose = 0;
        if (m_worldTree) m_worldTree->write(first + i);
    }
    if (m_uploadedInstances.size() >= first + count) std::copy(gpu.begin(), gpu.end(), m_uploadedInstances.begin() + first);
    updateStorage(m_devFuncs, cmd, m_meshInstanceBuffer, count * sizeof(gpu[0]), gpu.data(), first * sizeof(gpu[0]));
}

void RayRenderer::uploadMeshInstances(VkCommandBuffer cmd) {
    if (!m_meshDirty || !m_meshInstanceBuffer) return;
    m_meshDirty = false;
    // Track which receiving surfaces actually moved. Selection and unchanged
    // Bullet transforms should not invalidate a converged reflection.
    auto& grid = m_field.changes;
    if (!m_field.pose) {
        // Freeze the grid in world space across orbits. Its outer cells
        // also contain everything beyond the initial scene enclosure.
        const auto target = m_camera.target();
        const float radius = std::max(.01f, m_camera.distance());
        for (int j = 0; j < 3; ++j) {
            grid.origin[j] = target[j] - radius;
            grid.scale[j] = 4.f / radius;
            if (m_physics && m_physics->scene().bounds) {
                const auto& box = *m_physics->scene().bounds;
                grid.origin[j] = box.min[j];
                grid.scale[j] = 8.f / (box.max[j] - box.min[j]);
            }
        }
    }
    std::fill_n(grid.words, 16, 0u);
    auto& gpu = m_uploadedInstances;
    const auto prevCount = gpu.size();
    bool changed = prevCount != m_meshInstances.size() || !m_field.pose;
    for (size_t i = m_meshInstances.size(); i < prevCount; ++i) markReflectionChange(gpu[i]);
    gpu.resize(m_meshInstances.size());
    for (size_t i = 0; i < m_meshInstances.size(); i++) {
        const auto& rec = m_meshInstances[i];
        auto& inst = gpu[i];
        float transform[12];
        rec.xform.worldFromLocal(transform);
        if (i >= prevCount || inst.meshId != rec.meshId || inst.materialId != rec.materialId ||
            std::memcmp(inst.worldFromLocal, transform, sizeof(transform)) != 0) {
            changed = true;
            if (i < prevCount) markReflectionChange(inst);
            inst.changedPose = m_field.pose + 1;
            std::memcpy(inst.worldFromLocal, transform, sizeof(transform));
            rec.xform.localFromWorld(inst.localFromWorld);
            inst.meshId = rec.meshId;
            inst.materialId = rec.materialId;
            markReflectionChange(inst);
        }
        inst.flags = (m_physics && m_physics->selected() == int(i) ? 1u : 0u) | (rec.moves ? 2u : 0u) | (rec.ground ? 8u : 0u) | (rec.plant ? 16u : 0u) | (rec.falls ? 32u : 0u) | (rec.awake ? 64u : 0u) | rec.tile << 8 |
                     (i < m_placed.size() && m_placed[i] == std::pair(rec.meshId, rec.materialId) ? 4u : 0u);
    }

    if (changed) ++m_field.pose;
    if (m_physics) {
        // Traversal stops at the first sentinel, but cached receivers can
        // address any removed slot directly after a clear or restart.
        const auto end = std::max(prevCount, std::min(gpu.size() + 1, PhysicsWorld::capacity + 1));
        while (gpu.size() < end) gpu.emplace_back().meshId = UINT32_MAX;
    }
    if (gpu.empty()) gpu.emplace_back();
    updateStorage(m_devFuncs,cmd,m_meshInstanceBuffer,gpu.size()*sizeof(gpu[0]),gpu.data());
    gpu.resize(m_meshInstances.size()); // exclude the end marker from the next pose comparison
}

void RayRenderer::createMeshBuffers() {
    VkDevice dev = m_window->device();

    size_t vertSize = std::max(m_meshVertices.size() * sizeof(parametric::GPUVertex), size_t(32));
    size_t triSize = std::max(m_meshTriangles.size() * sizeof(parametric::GPUTriangle), size_t(16));
    size_t nodeSize = std::max(m_meshBounds.size() * sizeof(MeshBounds), size_t(32));

    createBuffer(vertSize, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | (m_land ? VK_BUFFER_USAGE_TRANSFER_DST_BIT : 0) |
                 VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR |
                 VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                 m_meshVertexBuffer, m_meshVertexBufferMemory);
    createBuffer(triSize, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                 m_meshTriBuffer, m_meshTriBufferMemory);
    createBuffer(nodeSize, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                 m_meshBoundsBuffer, m_meshBoundsBufferMemory);

    // Upload the latest transforms before the light and eye dispatches.
    size_t instSize = (m_physics ? PhysicsWorld::capacity + 1 : std::max(m_meshInstances.size(), size_t(1))) * sizeof(parametric::GPUMeshInstance);
    createBuffer(instSize, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                 VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                 m_meshInstanceBuffer, m_meshInstanceBufferMemory);
    m_meshDirty = true;

    void* data;
    m_devFuncs->vkMapMemory(dev, m_meshVertexBufferMemory, 0, vertSize, 0, &data);
    if (!m_meshVertices.empty())
        memcpy(data, m_meshVertices.data(), m_meshVertices.size() * sizeof(parametric::GPUVertex));
    else
        memset(data, 0, vertSize);
    m_devFuncs->vkUnmapMemory(dev, m_meshVertexBufferMemory);

    m_devFuncs->vkMapMemory(dev, m_meshTriBufferMemory, 0, triSize, 0, &data);
    if (!m_meshTriangles.empty())
        memcpy(data, m_meshTriangles.data(), m_meshTriangles.size() * sizeof(parametric::GPUTriangle));
    else
        memset(data, 0, triSize);
    m_devFuncs->vkUnmapMemory(dev, m_meshTriBufferMemory);

    m_devFuncs->vkMapMemory(dev, m_meshBoundsBufferMemory, 0, nodeSize, 0, &data);
    if (!m_meshBounds.empty())
        memcpy(data, m_meshBounds.data(), m_meshBounds.size() * sizeof(MeshBounds));
    else
        memset(data, 0, nodeSize);
    m_devFuncs->vkUnmapMemory(dev, m_meshBoundsBufferMemory);

    if (!m_meshTriangles.empty()) {
        printf("Uploaded mesh: %zu verts, %zu tris, %u assets (%.1f KB)\n",
               m_meshVertices.size(), m_meshTriangles.size(), uint32_t(m_meshRanges.size()),
               (vertSize + triSize + nodeSize) / 1024.0f);
    }
}

void RayRenderer::createDescriptorSet() {
    VkDevice dev = m_window->device();

    std::array<VkDescriptorPoolSize, 5> poolSizes{};
    poolSizes[3] = {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, m_pictureSlots};
    poolSizes[4] = {VK_DESCRIPTOR_TYPE_SAMPLER, 1};
    poolSizes[2] = {VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 2};
    poolSizes[0] = {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1};
    poolSizes[1] = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 35};

    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.poolSizeCount = m_field.room ? 2 : poolSizes.size();
    poolInfo.pPoolSizes = poolSizes.data();
    poolInfo.maxSets = 1;

    if (m_devFuncs->vkCreateDescriptorPool(dev, &poolInfo, nullptr, &m_descriptorPool) != VK_SUCCESS) {
        qFatal("Failed to create descriptor pool");
    }

    VkDescriptorSetAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorPool = m_descriptorPool;
    allocInfo.descriptorSetCount = 1;
    allocInfo.pSetLayouts = &m_descriptorSetLayout;

    if (m_devFuncs->vkAllocateDescriptorSets(dev, &allocInfo, &m_descriptorSet) != VK_SUCCESS) {
        qFatal("Failed to allocate descriptor set");
    }

    // Descriptor infos
    VkDescriptorImageInfo outputImageInfo{};
    outputImageInfo.imageView = m_storageImageView;
    outputImageInfo.imageLayout = VK_IMAGE_LAYOUT_GENERAL;

    const VkBuffer buffers[] = {
        m_meshVertexBuffer, m_meshTriBuffer, m_meshBoundsBuffer, m_meshInstanceBuffer, m_cameraHistoryBuffer,
        m_csgPrimitiveBuffer, m_csgNodeBuffer, m_csgRootBuffer, m_materialBuffer, m_csgBVHBuffer,
        m_lightBuffer, m_emissiveLightBuffer, m_gaussianBuffer, m_csgTransformBuffer,
        m_field.room && m_lensBuffer ? m_lensBuffer :
            (m_causticsActive ? m_causticHashBuffer : m_gaussianBuffer)
    };
    std::array<VkDescriptorBufferInfo, std::size(buffers)> info{};
    std::array<VkWriteDescriptorSet, std::size(buffers)+1> writes{};
    for (uint32_t binding = 0; binding < writes.size(); ++binding) {
        auto& write = writes[binding];
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = m_descriptorSet;
        write.dstBinding = binding;
        write.descriptorCount = 1;
        if (!binding) {
            write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
            write.pImageInfo = &outputImageInfo;
        } else {
            info[binding-1] = {buffers[binding-1], 0, VK_WHOLE_SIZE};
            write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            write.pBufferInfo = &info[binding-1];
        }
    }
    m_devFuncs->vkUpdateDescriptorSets(dev, writes.size(), writes.data(), 0, nullptr);
    if (!m_field.room) {
        const VkDescriptorBufferInfo extra[] = {
            {m_lensBuffer ? m_lensBuffer : m_gaussianBuffer, 0, VK_WHOLE_SIZE},
            {m_imageBuffer, 0, VK_WHOLE_SIZE}
        };
        VkWriteDescriptorSet extraWrite{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        extraWrite.dstSet = m_descriptorSet;
        extraWrite.descriptorCount = 1;
        extraWrite.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        for (uint32_t i = 0; i < std::size(extra); ++i) {
            extraWrite.dstBinding = 17 + i;
            extraWrite.pBufferInfo = &extra[i];
            m_devFuncs->vkUpdateDescriptorSets(dev, 1, &extraWrite, 0, nullptr);
        }
        bindPictures();
        VkWriteDescriptorSetAccelerationStructureKHR as{};
        as.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR;
        as.accelerationStructureCount = 1;
        as.pAccelerationStructures = &m_topLevel.handle;
        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.pNext = &as;
        write.dstSet = m_descriptorSet;
        write.dstBinding = 16;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
        m_devFuncs->vkUpdateDescriptorSets(dev, 1, &write, 0, nullptr);
        write.dstBinding = 24;
        if (m_worldTree) as.pAccelerationStructures = &m_worldTree->tree.handle;
        m_devFuncs->vkUpdateDescriptorSets(dev, 1, &write, 0, nullptr);
        const VkDescriptorBufferInfo canopy{m_worldTree ? m_worldTree->canopy : m_gaussianBuffer, 0, VK_WHOLE_SIZE};
        extraWrite.dstBinding = 30;
        extraWrite.pBufferInfo = &canopy;
        m_devFuncs->vkUpdateDescriptorSets(dev, 1, &extraWrite, 0, nullptr);
        const VkDescriptorBufferInfo lamps{m_worldTree ? m_worldTree->lamps : m_gaussianBuffer, 0, VK_WHOLE_SIZE};
        extraWrite.dstBinding = 33;
        extraWrite.pBufferInfo = &lamps;
        m_devFuncs->vkUpdateDescriptorSets(dev, 1, &extraWrite, 0, nullptr);
        // Room for 16,384 pixels each way.
        if (!m_blockBuffer)
            createBuffer(m_land ? VkDeviceSize(4) << 20 : 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, m_blockBuffer, m_blockMemory);
        const VkDescriptorBufferInfo blocks{m_blockBuffer, 0, VK_WHOLE_SIZE};
        extraWrite.dstBinding = 34;
        extraWrite.pBufferInfo = &blocks;
        m_devFuncs->vkUpdateDescriptorSets(dev, 1, &extraWrite, 0, nullptr);
        const VkDescriptorBufferInfo distant{m_distant ? distantBuffer() : m_gaussianBuffer, 0, VK_WHOLE_SIZE};
        extraWrite.dstBinding = 35;
        extraWrite.pBufferInfo = &distant;
        m_devFuncs->vkUpdateDescriptorSets(dev, 1, &extraWrite, 0, nullptr);
        if (!m_lakeBuffer)
            createBuffer(m_land ? LiveLand::lakeBytes : 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, m_lakeBuffer, m_lakeMemory);
        const VkDescriptorBufferInfo lakes{m_lakeBuffer, 0, VK_WHOLE_SIZE};
        extraWrite.dstBinding = 39;
        extraWrite.pBufferInfo = &lakes;
        m_devFuncs->vkUpdateDescriptorSets(dev, 1, &extraWrite, 0, nullptr);
        if (m_land && !m_land->lakes.empty() && !m_lakePicture) createLakePicture();
        const VkDescriptorBufferInfo lakePicture{m_lakePicture ? m_lakePicture : m_lakeBuffer, 0, VK_WHOLE_SIZE};
        extraWrite.dstBinding = 38;
        extraWrite.pBufferInfo = &lakePicture;
        m_devFuncs->vkUpdateDescriptorSets(dev, 1, &extraWrite, 0, nullptr);
        bindLiveSplats();
        bindLightMemory();
        bindShadowCache();
    }
}

void RayRenderer::createComputePipeline() {
    VkDevice dev = m_window->device();

    std::vector<VkDescriptorSetLayoutBinding> bindings(36);
    bindings[24] = {24, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    for (uint32_t i : {19u, 20u, 21u, 22u, 23u, 25u, 26u, 27u, 28u, 29u, 30u, 31u, 32u, 33u, 34u, 35u}) bindings[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[18] = {18, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[17] = {17, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[16] = {16, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[0] = {0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1,
                   VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    for (uint32_t i = 1; i < 16; ++i)
        bindings[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};

    bindings.push_back({36, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, m_pictureSlots, VK_SHADER_STAGE_COMPUTE_BIT, nullptr});
    bindings.push_back({37, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr});
    for (uint32_t i : {38u, 39u}) bindings.push_back({i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr});

    VkDescriptorSetLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.bindingCount = m_field.room ? 16 : bindings.size();
    layoutInfo.pBindings = bindings.data();

    if (m_devFuncs->vkCreateDescriptorSetLayout(dev, &layoutInfo, nullptr, &m_descriptorSetLayout) != VK_SUCCESS) {
        qFatal("Failed to create descriptor set layout");
    }

    VkPushConstantRange pushConstantRange{};
    pushConstantRange.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    pushConstantRange.offset = 0;
    pushConstantRange.size = sizeof(RayPushConstants);

    VkPipelineLayoutCreateInfo pipelineLayoutInfo{};
    pipelineLayoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pipelineLayoutInfo.setLayoutCount = 1;
    pipelineLayoutInfo.pSetLayouts = &m_descriptorSetLayout;
    pipelineLayoutInfo.pushConstantRangeCount = 1;
    pipelineLayoutInfo.pPushConstantRanges = &pushConstantRange;

    if (m_devFuncs->vkCreatePipelineLayout(dev, &pipelineLayoutInfo, nullptr, &m_pipelineLayout) != VK_SUCCESS) {
        qFatal("Failed to create pipeline layout");
    }

    QString shaderPath = shaderFile(m_field.room ? "room.spv" : "ray.spv");
    const bool lakes = m_land && !m_land->lakes.empty();
    const auto dryModule = createShaderModule(shaderPath);
    const auto waterModule = lakes || (m_land && m_land->hasSeaOptics()) ? createShaderModule(shaderFile("lake.spv")) : VK_NULL_HANDLE;
    if (waterModule) m_makingFrom.push_back(waterModule);
    const auto shaderModule = lakes ? waterModule : dryModule;

    m_makingFrom.push_back(dryModule);
    // Specialize on immutable scene topology, never the live instance count.
    // The latter can be zero while the physics dispenser is waiting to drop.
    struct DisplaySettings {
        float cell;
        VkBool32 booleanSolids;
        VkBool32 meshAssets;
        uint32_t probeSide;
        VkBool32 imageTextures;
        VkBool32 manyInstances;
        uint32_t onlyPass;
        VkBool32 bare;
        VkBool32 shares;
        VkBool32 matteShapes;
        uint32_t ownMeshes;
        VkBool32 hasLand;
        VkBool32 shapesMove;
        VkBool32 bodies;
        uint32_t show;
        VkBool32 lakeLooks;
        VkBool32 standaloneView = false;
    };
    const auto& nodes = m_csgScene.nodes();
    DisplaySettings settings{
        m_render.causticCellSize,
        std::any_of(nodes.begin(), nodes.end(), [](const auto& node) {
            return node.type != uint32_t(parametric::CSGNodeType::Primitive);
        }),
        !m_meshRanges.empty(),
        uint32_t(m_radianceProbe.width()),
        !m_materials.images().empty(),
        bool(m_worldTree),
        UINT32_MAX,
        false,
        false,
        false,
        m_land ? uint32_t(ownInstances()) : 0,
        bool(m_land),
        m_scene && m_scene->animated.count("shape"),
        false,
        uint32_t(showing()),
        false
    };
    const std::vector<VkSpecializationMapEntry> entries = {
        {0, offsetof(DisplaySettings, cell), sizeof(float)},
        {1, offsetof(DisplaySettings, booleanSolids), sizeof(VkBool32)},
        {2, offsetof(DisplaySettings, meshAssets), sizeof(VkBool32)},
        {3, offsetof(DisplaySettings, probeSide), sizeof(uint32_t)},
        {4, offsetof(DisplaySettings, imageTextures), sizeof(VkBool32)},
        {5, offsetof(DisplaySettings, manyInstances), sizeof(VkBool32)},
        {6, offsetof(DisplaySettings, onlyPass), sizeof(uint32_t)},
        {7, offsetof(DisplaySettings, bare), sizeof(VkBool32)},
        {8, offsetof(DisplaySettings, shares), sizeof(VkBool32)},
        {9, offsetof(DisplaySettings, matteShapes), sizeof(VkBool32)},
        {10, offsetof(DisplaySettings, ownMeshes), sizeof(uint32_t)},
        {11, offsetof(DisplaySettings, hasLand), sizeof(VkBool32)},
        {12, offsetof(DisplaySettings, shapesMove), sizeof(VkBool32)},
        {13, offsetof(DisplaySettings, bodies), sizeof(VkBool32)},
        {20, offsetof(DisplaySettings, show), sizeof(uint32_t)},
        {21, offsetof(DisplaySettings, lakeLooks), sizeof(VkBool32)}
    };
    const auto whole = [this](VkPipeline p) {
        if (!p) qFatal("Failed to create compute pipeline");
        m_computePipeline = p;
    };
    // Bodies only matter to some passes, which light and show the picture. Those get
    // a second version, each of its own, which is quicker to make than all in one.
    static constexpr uint32_t bodyPasses[] = {RAY_BODY_PASSES}; // from CMakeLists.txt
    const auto forBodies = [&](DisplaySettings own, uint32_t pass, bool shape = false) {
        own.onlyPass = pass, own.bodies = true;
        auto job = std::make_unique<BodyShaders::Job>();
        const auto* bytes = reinterpret_cast<const char*>(&own);
        job->entries = entries, job->constants.assign(bytes, bytes + sizeof(own)), job->pass = pass, job->shape = shape;
        if (m_falls) m_bodyShaders.plan.push_back(std::move(job));
    };
    const auto& materials = m_materials.materials();
    // Only what covers the land has to be matte. Shapes may be of anything, and
    // so may meshes that an instance gives a material. The one on their
    // triangles is then never asked for.
    std::set<uint32_t> ownColors;
    for (const auto& i : m_meshInstances)
        if (i.materialId == UINT32_MAX) ownColors.insert(i.meshId);
    const auto matte = [&](uint32_t id) { return id >= materials.size() || materials[id].type == uint32_t(parametric::MaterialType::Diffuse); };
    // A lake alone needs no shader for shapes.
    const bool onlyLakes = lakes && !m_csgScene.rootCount() && !settings.ownMeshes;
    // Everything through the whole shader, to compare the picture with.
    const bool together = qEnvironmentVariableIntValue("RAY_ONE_SHADER") != 0;
    const bool split = !together && m_worldTree && !m_floor.enabled && !m_lights.emissiveCount() && m_lights.pointLights.empty() && m_lights.spotLights.empty() &&
        std::all_of(ownColors.begin(), ownColors.end(), [&](uint32_t id) {
            const auto first = m_meshTriangles.begin() + m_meshRanges[id].triBase;
            return std::all_of(first, first + m_meshRanges[id].triCount, [&](const auto& t) { return matte(t.materialId); });
        }) &&
        (m_land || !m_csgScene.rootCount()) &&
        (m_land || std::all_of(m_meshInstances.begin(), m_meshInstances.end(), [&](const auto& i) { return matte(i.materialId); }));
    const bool shares = m_land && (m_csgScene.rootCount() || settings.ownMeshes || lakes);
    // Both terrain families require a fixed set of scene geometry and no
    // lake reflections. Recheck on every scene change. The distant and sea
    // passes never run the block classifier or trace camera rays.
    const bool terrain = split && m_land && !lakes && !m_scene && !m_physics && !m_field.room &&
                         qEnvironmentVariable("RAY_TERRAIN_PIPELINES") != "0";
    const auto plain = terrain ? TerrainModules::Plain : TerrainModules::None;
    const auto modules = terrain && shares ? TerrainModules::Mixed : plain;
    if (m_field.room) makePipeline({"room"}, shaderModule, m_pipelineLayout, {}, nullptr, 0, whole);
    else if (!together && !m_land && !m_worldTree && !m_window->property("splatExport").toBool()) {
        // A normal view never measures directional splat appearance. Compile
        // that second camera trace only for an actual export. Direct PLY
        // launches already need both, so keep their single combined pipeline.
        auto view = settings;
        view.standaloneView = true;
        auto inputs = entries;
        inputs.push_back({22, offsetof(DisplaySettings, standaloneView), sizeof(VkBool32)});
        makePipeline({"standalone"}, shaderModule, m_pipelineLayout, std::move(inputs), &view, sizeof(view), whole);
        m_exportPass.defer([this,shaderPath,settings,entries] {
            // Retain the recipe, not the Vulkan module. A cancelled bake
            // may be immediately followed by another while the job finishes.
            const auto module = createShaderModule(shaderPath, true);
            if (!module) {
                qWarning("Cannot load the shader for standalone export");
                return false;
            }
            m_makingFrom.push_back(module);
            auto appearance = settings;
            appearance.onlyPass = 13;
            m_makingSince.restart();
            makePipeline({"appearance",13}, module, m_pipelineLayout, entries, &appearance, sizeof(appearance),
                         [this](VkPipeline p) {
                if (p) m_passPipelines[13] = p;
                else qWarning("Cannot create standalone export pipeline");
                m_exportPass.finish(p != VK_NULL_HANDLE);
            });
            return true;
        });
    } else makePipeline({lakes ? "lake-full" : "full"}, shaderModule, m_pipelineLayout, entries, &settings, sizeof(settings), whole, modules);
    if (m_distant) {
        DisplaySettings own = settings;
        own.onlyPass = 36;
        makePipeline({"distant", 36}, shaderModule, m_pipelineLayout, entries, &own, sizeof(own), [this, terrain](VkPipeline p) {
            if (p) m_passPipelines[36] = p;
            else if (terrain) qFatal("Failed to create the distant pipeline");
        }, plain);
    }
    if (split) {
        const auto make = [&](uint32_t pass, bool bare, bool matteShapes, std::function<void(VkPipeline)> keep) {
            DisplaySettings own = settings;
            own.onlyPass = pass;
            own.bare = bare;
            own.shares = shares;
            own.matteShapes = matteShapes;
            // A plain camera can fall back to the unsplit shader. A mixed
            // camera must keep its exact partition, including shared masks.
            const auto& fallback = terrain && !shares && !pass ? settings : own;
            makePipeline({bare ? "bare" : matteShapes ? "matte" : "field", int(pass)},
                         bare ? dryModule : shaderModule, m_pipelineLayout, entries, &fallback, sizeof(fallback), std::move(keep), modules);
            if ((!lakes || pass != 0) && std::count(std::begin(bodyPasses), std::end(bodyPasses), pass)) forBodies(own, pass, pass == 0 && !bare);
        };
        const auto forPass = [this, terrain](uint32_t pass) {
            return [this, terrain, pass](VkPipeline p) {
                if (p) m_passPipelines[pass] = p;
                else if (terrain && (pass == 0 || pass == 2 || pass == 6 || pass == 9 || pass == 13))
                    qFatal("Failed to create terrain and original shaders for camera pass %u", pass);
            };
        };
        // The terrain support shader stops before tracing camera rays.
        // Keep the original fallbacks and moving-body recipes unchanged.
        if (terrain) for (uint32_t pass : {2u, 6u, 9u})
            makePipeline({"field", int(pass)}, shaderModule, m_pipelineLayout, entries, &settings, sizeof(settings), forPass(pass), modules);
        if (modules == TerrainModules::Mixed)
            makePipeline({"field", 13}, shaderModule, m_pipelineLayout, entries, &settings, sizeof(settings), forPass(13), modules);
        // The other passes ask for the shadows of shapes everywhere.
        for (uint32_t pass : {0u, 25u, 26u, 29u, 30u, 31u, 35u})
            if (!shares || onlyLakes || !pass) make(pass, true, false, forPass(pass));
        if (shares) {
            // Mixed support retains the dynamic classifier (pass 33).
            if (!terrain) make(33, false, false, forPass(33));
            const auto shape = [this,terrain](VkPipeline p) {
                if (p) m_shapePipelines.push_back(p);
                else if (terrain) qFatal("Failed to create both shaders for a mixed camera partition");
            };
            if (onlyLakes) {
                DisplaySettings own = settings;
                own.onlyPass = 0;
                own.bare = own.shares = true;
                makePipeline({"lake", 0}, waterModule, m_pipelineLayout, entries, &own, sizeof(own), shape);
            } else {
                for (bool matteShapes : {true, false}) make(0, false, matteShapes, shape);
            }
        }
    }
    for (uint32_t pass : bodyPasses)
        if (std::none_of(m_bodyShaders.plan.begin(), m_bodyShaders.plan.end(), [&](const auto& job) { return job->pass == pass; })) forBodies(settings, pass);
    if (lakes) {
        DisplaySettings looking = settings;
        looking.onlyPass = 0;
        looking.lakeLooks = true;
        looking.bodies = true; // off-screen reflections can meet moving meshes
        looking.bare = onlyLakes;
        makePipeline({"reflection", 0}, waterModule, m_pipelineLayout, entries, &looking, sizeof(looking), [this](VkPipeline p) {
            if (!p) qFatal("Failed to create the pipeline that looks from lakes");
            m_lakeLooks = p;
        });
    }
    if (m_land && m_land->hasSeaOptics()) {
        DisplaySettings own = settings;
        own.onlyPass = 37;
        own.bare = true;
        makePipeline({"sea", 37}, waterModule, m_pipelineLayout, entries, &own, sizeof(own), [this](VkPipeline p) {
            if (!p) qFatal("Failed to create the pipeline of the sea");
            m_seaPass = p;
        }, plain);
    }
}

// The pipeline made for this pass if there is one, or the one for all.
void RayRenderer::bindPass(VkCommandBuffer cmd, uint32_t pass) const {
    if (bodiesShow())
        if (const auto own = m_bodyShaders.pass.find(pass); own != m_bodyShaders.pass.end()) return m_devFuncs->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, own->second);
    const auto own = m_passPipelines.find(pass);
    m_devFuncs->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, own == m_passPipelines.end() ? m_computePipeline : own->second);
}

// Push constants for caustics shader
// Must match caustics.comp exactly!
struct CausticsPushConstants {
    uint32_t gridWidth;
    uint32_t gridHeight;
    uint32_t numPrimitives;
    uint32_t numMaterials;
    float lightPosX, lightPosY, lightPosZ;
    float lightDirX, lightDirY, lightDirZ;
    float lightIntensity;
    uint32_t lightType;  // 0=directional, 1=point, 2=spot
    float lightRadius;
    float floorY;
    uint32_t band;
    uint32_t bands;
    uint32_t passIndex;
    // Light grid centred on the refractive geometry's bounding sphere
    float gridCenterX, gridCenterY, gridCenterZ;
    uint32_t numMeshes;
    uint32_t mode;  // 0 trace, 1 deposit, 2 reverse queue, 3/4 mesh, 5 deposit with edge coverage
    float gridExtent;
    uint32_t verifySheets;
    float jitterScale;  // 0 = fixed grid, 1 = random per-pass offset
    // Mesh caster sheet (modes 3 and 4)
    uint32_t meshVertBase, meshVertCount, meshTriBase, meshTriCount;
    uint32_t meshInstance;
    uint32_t meshRecordBase;
    uint32_t guideEnabled;
};
static_assert(sizeof(CausticsPushConstants) == 128);

bool RayRenderer::photonsPending() const {
    return m_field.room ? m_field.frame < 1024 || m_field.glassFrame < 1024
                        : m_causticsActive && !m_physics && m_causticPasses < sunPassLimit && sunIsUp();
}

// Below the horizon the sun of a land gives no light, and its rays would come
// up through the ground.
bool RayRenderer::sunIsUp() const {
    float x, y, z;
    m_lights.sun.getDirection(x, y, z);
    return !m_land || y > 0;
}

// Meshes that cannot move reflect diffuse light. A moving one would leave a
// permanent shadow in the field, so it only receives light.
bool RayRenderer::meshBounce() const {
    return !m_physics && std::any_of(m_meshInstances.begin(), m_meshInstances.end(),
                                     [](const auto& mesh) { return !mesh.moves; });
}

// Tracks and commands may move a mesh every frame. Drop the light it has
// reflected so far once, and from then on let it only receive light.
void RayRenderer::meshMoved(size_t index) {
    auto& mesh = m_meshInstances.at(index);
    if (!mesh.moves) m_field.clear = true;
    mesh.moves = true;
}

bool RayRenderer::hasDispersiveGlass() const {
    const auto& materials = m_materials.materials();
    auto dispersive = [&](uint32_t id) {
        if (id >= materials.size()) return false;
        const auto& m = materials[id];
        return m.type == uint32_t(parametric::MaterialType::Glass) && m.dispersion > 0 && m.ior > 1.001f;
    };
    for (const auto& mesh : m_meshInstances)
        if (dispersive(mesh.materialId)) return true;
    for (auto root : m_csgScene.roots())
        if (dispersive(m_csgScene.nodes()[root].materialId)) return true;
    return false;
}

// Projector mode reuses the mesh pass slots for source, sheet offset and
// dependency mask. Stretch the grid along a slit without increasing ray count.
static void projectorGrid(CausticsPushConstants& pc, const parametric::PhysicsScene& lamp) {
    if (lamp.sourceRadius <= 0) return;
    pc.gridWidth = pc.gridHeight = std::max(1u, pc.gridWidth / 2);
    if (pc.gridWidth % 2 != 0) return;
    if (lamp.apertureY > 4 * lamp.apertureX) {
        pc.gridWidth /= 2;
        pc.gridHeight *= 2;
    } else if (lamp.apertureX > 4 * lamp.apertureY) {
        pc.gridHeight /= 2;
        pc.gridWidth *= 2;
    }
}

// Rasterize both old and new world bounds of every changed instance. The
// shader records the same 8x8 XY cells for each straight photon segment.
// Ignoring depth can cause extra work but cannot hide a new occluder.
uint64_t RayRenderer::changedFootprint() const {
    if (!m_sheetBands || m_meshInstances.size() != m_sheetInstances.size()) return UINT64_MAX;
    const auto& box = *m_physics->scene().bounds;
    uint64_t cells = 0;
    auto include = [&](const MeshInstanceRecord& rec) {
        float matrix[12];
        rec.xform.worldFromLocal(matrix);
        const auto bounds = worldBounds(rec.meshId, matrix);
        int lo[2], hi[2];
        for (int j = 0; j < 2; ++j) {
            auto cell = [&](float v) {
                return int(std::clamp(8 * (v - box.min[j]) / (box.max[j] - box.min[j]), 0., 7.));
            };
            lo[j] = cell(bounds.lo[j]);
            hi[j] = cell(bounds.hi[j]);
        }
        for (int y = lo[1]; y <= hi[1]; ++y)
            for (int x = lo[0]; x <= hi[0]; ++x)
                cells |= uint64_t(1) << (8 * y + x);
    };
    for (size_t i = 0; i < m_meshInstances.size(); ++i) {
        const auto& old = m_sheetInstances[i];
        const auto& now = m_meshInstances[i];
        if (old.meshId == now.meshId && old.materialId == now.materialId &&
            !memcmp(&old.xform, &now.xform, sizeof(old.xform)))
            continue;
        include(old);
        include(now);
    }
    return cells;
}

bool RayRenderer::indexedSun() const {
    return m_land && m_causticsActive && ownInstances() >= 32 && qEnvironmentVariable("RAY_WORLD_TREE") != "0";
}

void RayRenderer::createCausticsPipeline() {
    VkDevice dev = m_window->device();

    // Create caustic hash buffer (spatial hash for atomic accumulation)
    // Two transform vectors and two 512-bit photon occupancy masks.
    VkDeviceSize hashBufSize = (CAUSTIC_HASH_SIZE + 40) * sizeof(uint32_t);
    createBuffer(hashBufSize, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                 VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                 VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                 m_causticHashBuffer, m_causticHashBufferMemory);
    printf("  Created caustic hash buffer: %u cells, RGB (%.1f KB)\n", CAUSTIC_HASH_CELLS, hashBufSize / 1024.0f);

    // Sheet vertex buffer sized for the largest grid: 48 bytes per vertex
    m_sheetBytes = VkDeviceSize(CAUSTIC_MAX_GRID + 1) * (CAUSTIC_MAX_GRID + 1) * 48;
    m_sheetBands = 0;
    if (m_physics && m_physics->scene().bounds) {
        const auto& lamp = m_physics->scene();
        CausticsPushConstants pc{};
        pc.gridWidth = pc.gridHeight = causticPhotonGrid();
        projectorGrid(pc, lamp);
        VkDeviceSize bytes = VkDeviceSize(pc.gridWidth+1)*(pc.gridHeight+1)*48 *
            (lamp.sourceRadius > 0 ? 4 : 1) * lamp.bands;
        // Keep the single scratch sheet for large grids.
        // Include the border vertices of an eight-band, four-origin 512 grid.
        if (bytes <= 100 * 1024 * 1024) m_sheetBytes = std::max(m_sheetBytes, bytes);
    }
    m_verifySheets = qEnvironmentVariableIsSet("RAY_VERIFY_SHEETS") && (!m_physics || m_physics->scene().bounds);
    // The optional final three records hold verification counters.
    createBuffer(m_sheetBytes + (m_verifySheets ? 3*48 : 0), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                 VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                 VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                 m_causticSheetBuffer, m_causticSheetBufferMemory);

    // Sunlight needs the per-mesh sheet. Projectors reuse its allocation
    // as a compact queue with one possible request per retained vertex.
    const bool guide = m_physics && m_physics->scene().bounds && m_physics->scene().sourceRadius > 0;
    VkDeviceSize meshRecords = 1;
    for (size_t i = 0; i < ownInstances(); ++i) meshRecords += m_meshRanges[m_meshInstances[i].meshId].vertCount;
    const VkDeviceSize queueBytes = 16 + (m_sheetBytes / 48) * sizeof(uint32_t);
    createBuffer(guide ? queueBytes : meshRecords * 48, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                 VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                 VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, m_causticMeshSheetBuffer, m_causticMeshSheetBufferMemory);

    // One 32-byte ReceiverGuide per retained area-source vertex. The buffer
    // only needs a valid descriptor for scenes that use scratch sheets.
    createBuffer(guide ? m_sheetBytes / 48 * 32 : 32, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                 VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, m_guideBuffer, m_guideMemory);

    std::array<VkDescriptorSetLayoutBinding, 15> bindings{};
    for (uint32_t i = 0; i < bindings.size(); ++i) {
        const auto type = (i == 5 || i == 14) ? VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        bindings[i] = {i, type, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    }

    VkDescriptorSetLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.bindingCount = static_cast<uint32_t>(bindings.size());
    layoutInfo.pBindings = bindings.data();

    if (m_devFuncs->vkCreateDescriptorSetLayout(dev, &layoutInfo, nullptr, &m_causticsDescriptorSetLayout) != VK_SUCCESS) {
        qWarning("Failed to create caustics descriptor set layout");
        return;
    }

    // Create descriptor pool (13 storage buffers and the local and world trees)
    std::array<VkDescriptorPoolSize, 2> poolSizes{};
    poolSizes[0].type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    poolSizes[0].descriptorCount = uint32_t(bindings.size()) - 2;
    poolSizes[1].type = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
    poolSizes[1].descriptorCount = 2;

    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.maxSets = 1;
    poolInfo.poolSizeCount = static_cast<uint32_t>(poolSizes.size());
    poolInfo.pPoolSizes = poolSizes.data();

    if (m_devFuncs->vkCreateDescriptorPool(dev, &poolInfo, nullptr, &m_causticsDescriptorPool) != VK_SUCCESS) {
        qWarning("Failed to create caustics descriptor pool");
        return;
    }

    // Allocate descriptor set
    VkDescriptorSetAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorPool = m_causticsDescriptorPool;
    allocInfo.descriptorSetCount = 1;
    allocInfo.pSetLayouts = &m_causticsDescriptorSetLayout;

    if (m_devFuncs->vkAllocateDescriptorSets(dev, &allocInfo, &m_causticsDescriptorSet) != VK_SUCCESS) {
        qWarning("Failed to allocate caustics descriptor set");
        return;
    }

    // Create primitive-to-material mapping buffer
    // Map each primitive to its material ID by scanning root nodes
    size_t numPrims = m_csgScene.primitiveCount();
    std::vector<uint32_t> primToMaterial(numPrims, 0xFFFFFFFF);  // Invalid = no material

    const auto& nodes = m_csgScene.nodes();
    const auto& roots = m_csgScene.roots();
    for (uint32_t rootIdx : roots) {
        const auto& node = nodes[rootIdx];
        // For primitive nodes, left is the primitive index
        if (node.type == static_cast<uint32_t>(parametric::CSGNodeType::Primitive)) {
            uint32_t primIdx = node.left;
            if (primIdx < numPrims) {
                primToMaterial[primIdx] = node.materialId;
            }
        }
    }

    if (m_physics)
        for (const auto& [primitive, material] : m_physics->scene().photonMaterials)
            primToMaterial.at(primitive) = material;

    size_t primMatBufSize = std::max(numPrims, size_t(1)) * sizeof(uint32_t);
    createBuffer(primMatBufSize, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                 m_causticsPrimMaterialBuffer, m_causticsPrimMaterialBufferMemory);

    // Upload mapping
    if (numPrims > 0) {
        void* primMatData;
        m_devFuncs->vkMapMemory(dev, m_causticsPrimMaterialBufferMemory, 0, primMatBufSize, 0, &primMatData);
        memcpy(primMatData, primToMaterial.data(), primToMaterial.size() * sizeof(uint32_t));
        m_devFuncs->vkUnmapMemory(dev, m_causticsPrimMaterialBufferMemory);
    }

    const VkBuffer buffers[] = {
        m_csgPrimitiveBuffer, m_csgTransformBuffer, m_materialBuffer, m_causticHashBuffer,
        m_causticsPrimMaterialBuffer, VK_NULL_HANDLE, m_meshVertexBuffer, m_meshTriBuffer,
        m_meshBoundsBuffer, m_meshInstanceBuffer, m_causticSheetBuffer, m_causticMeshSheetBuffer, m_guideBuffer,
        m_causticMeshSheetBuffer, VK_NULL_HANDLE
    };
    static_assert(std::size(buffers) == bindings.size());
    VkWriteDescriptorSetAccelerationStructureKHR as{};
    as.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR;
    as.accelerationStructureCount = 1;
    as.pAccelerationStructures = &m_topLevel.handle;
    auto world = as;
    if (m_worldTree) world.pAccelerationStructures = &m_worldTree->tree.handle;
    std::array<VkDescriptorBufferInfo, std::size(buffers)> info{};
    std::array<VkWriteDescriptorSet, std::size(buffers)> writes{};
    for (uint32_t i = 0; i < writes.size(); ++i) {
        auto& write = writes[i];
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = m_causticsDescriptorSet;
        write.dstBinding = i;
        write.descriptorType = bindings[i].descriptorType;
        write.descriptorCount = 1;
        if (write.descriptorType == VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR) {
            write.pNext = i == 14 ? &world : &as;
        } else {
            info[i] = {buffers[i], 0, VK_WHOLE_SIZE};
            write.pBufferInfo = &info[i];
        }
    }
    m_devFuncs->vkUpdateDescriptorSets(dev, writes.size(), writes.data(), 0, nullptr);

    // Create pipeline layout
    VkPushConstantRange pushConstantRange{};
    pushConstantRange.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    pushConstantRange.offset = 0;
    pushConstantRange.size = sizeof(CausticsPushConstants);

    VkPipelineLayoutCreateInfo pipelineLayoutInfo{};
    pipelineLayoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pipelineLayoutInfo.setLayoutCount = 1;
    pipelineLayoutInfo.pSetLayouts = &m_causticsDescriptorSetLayout;
    pipelineLayoutInfo.pushConstantRangeCount = 1;
    pipelineLayoutInfo.pPushConstantRanges = &pushConstantRange;

    if (m_devFuncs->vkCreatePipelineLayout(dev, &pipelineLayoutInfo, nullptr, &m_causticsPipelineLayout) != VK_SUCCESS) {
        qWarning("Failed to create caustics pipeline layout");
        return;
    }

    // Create compute pipeline
    QString shaderPath = shaderFile("caustics.spv");
    VkShaderModule shaderModule = createShaderModule(shaderPath);

    m_makingFrom.push_back(shaderModule);
    // Photon deposits and camera gathers must use identical world-space cells.
    struct Settings { float cell; uint32_t mode; VkBool32 indexed; };
    const bool indexed = indexedSun();
    Settings settings{m_render.causticCellSize, 0u, VkBool32(indexed)};
    const std::vector<VkSpecializationMapEntry> entries{
        {0, offsetof(Settings, cell), sizeof(float)}, {1, offsetof(Settings, mode), sizeof(uint32_t)},
        {2, offsetof(Settings, indexed), sizeof(VkBool32)}};
    makePipeline({"caustics"}, shaderModule, m_causticsPipelineLayout, entries, &settings, sizeof(settings), [this](VkPipeline p) {
        if (!p) qWarning("Failed to create caustics compute pipeline");
        m_causticsPipeline = p;
        m_causticsActive = p != VK_NULL_HANDLE;
        if (!p) dropSplatCaustics();
    });

    // Specialize away the reverse walk in the much wider forward pass.
    if (guide || m_solarMesh) {
        settings.mode = m_solarMesh ? 2u : 1u;
        makePipeline({"caustics-reverse"}, shaderModule, m_causticsPipelineLayout, entries, &settings, sizeof(settings), [this](VkPipeline p) {
            if (!p) qWarning("Reverse caustic pipeline unavailable, keeping forward deposits");
            m_reversePipeline = p;
        });
    }
    printf("  Caustics pipeline requested%s\n", guide || m_solarMesh ? " with reverse guidance" : "");
}

// Without the slots that a land fills with ground, plants and clouds.
size_t RayRenderer::ownInstances() const { return m_land ? m_land->others : m_meshInstances.size(); }

void RayRenderer::scanCausticSources() {
    m_causticsActive = false;
    m_solarMesh = false;
    m_interleaveSun = false;
    m_causticsNeedUpdate = true;
    m_causticPasses = 0;
    if (!m_render.caustics) return;

    // Count refractive primitives - dielectrics with real/rational IOR > 1.0
    // This includes glass, water, plastic, jello, gems, etc. - any transparent material
    // Metals have complex IOR (real + imaginary parts) and only reflect, not refract
    int refractiveCount = 0;
    const auto& prims = m_csgScene.primitives();
    const auto& nodes = m_csgScene.nodes();
    const auto& roots = m_csgScene.roots();
    for (uint32_t rootIdx : roots) {
        const auto& node = nodes[rootIdx];
        if (node.type == static_cast<uint32_t>(parametric::CSGNodeType::Primitive)) {
            uint32_t primIdx = node.left;
            uint32_t matId = node.materialId;
            if (primIdx < prims.size() && matId < m_materials.count()) {
                const auto& mat = m_materials.materials()[matId];
                if (mat.type == 2 && mat.ior > 1.001f) {
                    refractiveCount++;
                    printf("  Caustics: refractive prim %u (IOR=%.2f) at (%.1f, %.1f, %.1f)\n",
                           primIdx, mat.ior, prims[primIdx].x, prims[primIdx].y, prims[primIdx].z);
                }
            }
        }
    }
    if (m_floor.enabled) {
        printf("  Caustics: %d refractive primitives out of %zu total, floor Y=%.1f\n",
               refractiveCount, prims.size(), m_floor.y);
    } else {
        printf("  Caustics: %d refractive primitives out of %zu total (no floor, using geometry)\n",
               refractiveCount, prims.size());
    }

    const auto& mats = m_materials.materials();
    // Count refractive mesh instances (dragon, tessellated patch instances)
    int refractiveMeshMats = 0;
    for (const auto& rec : m_meshInstances) {
        if (!rec.castsCaustics || !m_render.meshCaustics) continue;
        if (rec.materialId < mats.size() && mats[rec.materialId].type == 2 && mats[rec.materialId].ior > 1.001f) {
            refractiveMeshMats++;
            printf("  Caustics: refractive mesh instance %s (IOR=%.2f)\n", rec.name.c_str(), mats[rec.materialId].ior);
        }
    }

    if (!m_physics && refractiveCount + refractiveMeshMats == 0) {
        printf("  Caustics: no refractive materials (IOR > 1.0), skipping pass\n");
        return;
    }

    m_causticsActive = true;
    m_lightGridNeeded = m_physics || refractiveCount > 0;
    m_solarMesh = !m_physics && refractiveMeshMats > 0;
    updateCausticGridBounds();
    printf("  Caustics: sheet pass, light grid %ux%u -> %u cell 3D hash\n",
           causticPhotonGrid(), causticPhotonGrid(), CAUSTIC_HASH_CELLS);
}

// Bounding sphere of every refractive object, so the light grid spends its
// resolution on glass rather than on the whole scene.
void RayRenderer::updateCausticGridBounds() {
    float mn[3] = {1e30f, 1e30f, 1e30f}, mx[3] = {-1e30f, -1e30f, -1e30f};
    bool any = false;
    auto grow = [&](float x, float y, float z, float r) {
        mn[0] = std::min(mn[0], x - r); mx[0] = std::max(mx[0], x + r);
        mn[1] = std::min(mn[1], y - r); mx[1] = std::max(mx[1], y + r);
        mn[2] = std::min(mn[2], z - r); mx[2] = std::max(mx[2], z + r);
        any = true;
    };

    const auto& mats = m_materials.materials();
    const auto& prims = m_csgScene.primitives();
    const auto& transforms = m_csgScene.transforms();
    const auto& nodes = m_csgScene.nodes();
    for (uint32_t rootIdx : m_csgScene.roots()) {
        const auto& node = nodes[rootIdx];
        if (node.type != static_cast<uint32_t>(parametric::CSGNodeType::Primitive)) continue;
        uint32_t primIdx = node.left;
        if (primIdx >= prims.size() || node.materialId >= mats.size()) continue;
        const auto& mat = mats[node.materialId];
        if (!(mat.type == 2 && mat.ior > 1.001f)) continue;
        const auto& p = prims[primIdx];
        float scale = primIdx < transforms.size() ? transforms[primIdx].scale : 1.0f;
        float r = std::max({p.param0, p.param1, p.param2, 0.1f}) * scale * 1.75f;  // Covers box diagonals, torus tubes
        grow(p.x, p.y, p.z, r);
    }

    for (const auto& rec : m_meshInstances) {
        if (rec.materialId >= mats.size()) continue;
        const auto& mat = mats[rec.materialId];
        if (!(mat.type == 2 && mat.ior > 1.001f)) continue;
        const auto& root = m_meshBounds[rec.meshId];
        float cx = 0.5f * (root.minX + root.maxX), cy = 0.5f * (root.minY + root.maxY), cz = 0.5f * (root.minZ + root.maxZ);
        float dx = root.maxX - root.minX, dy = root.maxY - root.minY, dz = root.maxZ - root.minZ;
        float localR = 0.5f * std::sqrt(dx * dx + dy * dy + dz * dz);
        float m[9];
        rec.xform.rotation.toMatrix(m);
        float wx = rec.xform.px + rec.xform.scale * (m[0] * cx + m[1] * cy + m[2] * cz);
        float wy = rec.xform.py + rec.xform.scale * (m[3] * cx + m[4] * cy + m[5] * cz);
        float wz = rec.xform.pz + rec.xform.scale * (m[6] * cx + m[7] * cy + m[8] * cz);
        grow(wx, wy, wz, localR * rec.xform.scale);
    }

    if (!any) { m_causticGridExtent = 10.0f; return; }
    for (int i = 0; i < 3; i++) m_causticGridCenter[i] = 0.5f * (mn[i] + mx[i]);
    float dx = mx[0] - mn[0], dy = mx[1] - mn[1], dz = mx[2] - mn[2];
    m_causticGridExtent = 0.5f * std::sqrt(dx * dx + dy * dy + dz * dz) * 1.05f;

}

// Record one photon pass into the frame's command buffer, ahead of the eye pass.
// The hash accumulates across frames; a scene or sun change clears it first.
void RayRenderer::recordCausticsPass(VkCommandBuffer cmdBuf) {
    if (!m_causticsActive) return;
    if (!sunIsUp()) return;
    float sunDirX, sunDirY, sunDirZ;
    m_lights.sun.getDirection(sunDirX, sunDirY, sunDirZ);

    const auto* lamp = m_physics ? &m_physics->scene() : nullptr;
    const bool cacheable = lamp && lamp->bounds;
    // A switch between full-color and spectral sheets changes the meaning
    // of every layer, including paths outside the moved object's bounds.
    // Continuous sunlight integrates all strata per pass. The gather
    // divides by completed passes, just as for a full-colour sheet.
    static const bool continuousSun = qgetenv("RAY_SUN_SPECTRUM") == "continuous";
    const uint32_t sunBands = continuousSun ? 8u : 3u;
    const uint32_t bands = hasDispersiveGlass() ? (lamp ? lamp->bands : sunBands) : 1;
    m_interleaveSun = m_solarMesh && bands == 3;
    if (!cacheable || m_sheetBands != bands) m_sheetBands = 0;
    static const bool retrace = qEnvironmentVariableIsSet("RAY_RETRACE_PROJECTOR");
    const uint64_t dirty = cacheable && !retrace ? changedFootprint() : UINT64_MAX;
    if (!dirty && m_causticPasses) {
        m_causticsNeedUpdate = false;
        return;
    }

    // Projectors retain coherent sheets. Sunlight samples a different point
    // of the solar disk each pass, independent of the camera.
    if (!m_causticsNeedUpdate && m_causticPasses >= (lamp ? 1u : sunPassLimit)) return;

    // Previous frame's eye pass read the hash; order that before this frame's writes
    VkMemoryBarrier warBarrier{};
    warBarrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    warBarrier.srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT |
                               VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
    warBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
    m_devFuncs->vkCmdPipelineBarrier(cmdBuf,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
        0, 1, &warBarrier, 0, nullptr, 0, nullptr);

    if (m_causticsNeedUpdate) {
        // Preserve the last receiver footprint so disappearing caustics
        // invalidate reflections as well as newly illuminated cells.
        m_photonRegion ^= 1u;
        auto transform = m_field.changes;
        transform.origin[3] = float(m_photonRegion * 16u);
        m_devFuncs->vkCmdUpdateBuffer(cmdBuf, m_causticHashBuffer, 0, 32, &transform);
        if (!m_causticPasses)
            m_devFuncs->vkCmdFillBuffer(cmdBuf, m_causticHashBuffer, 32, 128, 0);
        else
            m_devFuncs->vkCmdFillBuffer(cmdBuf, m_causticHashBuffer, 32 + 64 * m_photonRegion, 64, 0);
        m_devFuncs->vkCmdFillBuffer(cmdBuf, m_causticHashBuffer, 160, VK_WHOLE_SIZE, 0);
        if (m_verifySheets)
            m_devFuncs->vkCmdFillBuffer(cmdBuf, m_causticSheetBuffer, m_sheetBytes, 3*48, 0);

        VkMemoryBarrier clearBarrier{};
        clearBarrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        clearBarrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        clearBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        m_devFuncs->vkCmdPipelineBarrier(cmdBuf,
            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            0, 1, &clearBarrier, 0, nullptr, 0, nullptr);

        m_causticPasses = 0;
        m_causticsNeedUpdate = false;
    }

    CausticsPushConstants pc{};
    pc.gridWidth = pc.gridHeight = causticPhotonGrid();
    pc.numPrimitives = m_csgScene.primitiveCount();
    pc.numMaterials = m_materials.count();
    pc.lightPosX = 0.0f;
    pc.lightPosY = 100.0f;
    pc.lightPosZ = 0.0f;
    pc.lightDirX = -sunDirX;
    pc.lightDirY = -sunDirY;
    pc.lightDirZ = -sunDirZ;
    pc.lightIntensity = m_lights.sun.intensity;
    pc.lightType = 0;  // Directional
    pc.lightRadius = 0.0f;
    if (m_physics) {
        const auto& lamp = m_physics->scene();
        pc.lightType = lamp.pattern == "grid" ? 4 : lamp.pattern == "stripes" ? 5 : 3;
        // Projectors use the directional light slots for aperture and pitch.
        pc.lightDirX = m_physics->scene().apertureX;
        pc.lightDirY = m_physics->scene().apertureY;
        pc.lightDirZ = m_physics->scene().pitch;
        pc.lightPosX = lamp.lightX;
        pc.lightPosY = lamp.lightY;
        pc.lightPosZ = lamp.lightZ;
        pc.lightRadius = lamp.sourceRadius;
        if (pc.lightRadius > 0) {
            // Four coherent surface samples per wavelength at equal total grid cost.
            projectorGrid(pc, lamp);
            pc.meshRecordBase = lamp.sourceMaterial;
            pc.meshTriCount = lamp.sourcePrimitive; // Projectors do not run mesh sheet passes.
            pc.lightIntensity = lamp.intensity / 4;
        } else
            pc.lightIntensity = lamp.intensity;
    }
    pc.floorY = m_floor.enabled ? m_floor.y : -1001.f;
    pc.passIndex = m_causticPasses;
    pc.gridCenterX = m_causticGridCenter[0];
    pc.gridCenterY = m_causticGridCenter[1];
    pc.gridCenterZ = m_causticGridCenter[2];
    pc.gridExtent = m_causticGridExtent;
    pc.numMeshes = uint32_t(ownInstances());

    m_devFuncs->vkCmdBindPipeline(cmdBuf, VK_PIPELINE_BIND_POINT_COMPUTE, m_causticsPipeline);
    m_devFuncs->vkCmdBindDescriptorSets(cmdBuf, VK_PIPELINE_BIND_POINT_COMPUTE,
                                         m_causticsPipelineLayout, 0, 1, &m_causticsDescriptorSet, 0, nullptr);
    pc.jitterScale = lamp ? 0.f : 1.f;
    if (!lamp && m_causticPasses) {
        // A low discrepancy disk sequence changes the incident angle for
        // the entire sheet together, preserving neighboring ray footprints.
        const auto axis = QVector3D(sunDirX, sunDirY, sunDirZ).normalized();
        const auto u = QVector3D::crossProduct(axis, std::abs(axis.y()) > .95f ?
            QVector3D(1,0,0) : QVector3D(0,1,0)).normalized();
        const auto v = QVector3D::crossProduct(axis,u);
        const float theta = 2.39996323f * m_causticPasses;
        const float radius = std::sqrt(std::fmod(.754877666 * m_causticPasses, 1.)) *
                             std::tan(m_lights.sunAngularRadius() * .01745329252f);
        const auto d = (axis + radius * (std::cos(theta)*u + std::sin(theta)*v)).normalized();
        pc.lightDirX = -d.x();
        pc.lightDirY = -d.y();
        pc.lightDirZ = -d.z();
    }

    // A scratch sheet must finish splatting before the next band writes.
    // Retained sheets have independent storage for every band and origin.
    pc.bands = bands;
    const uint32_t sourceSamples = pc.lightRadius > 0 ? 4u : 1u;
    const uint32_t vertices = (pc.gridWidth+1)*(pc.gridHeight+1);
    const auto bytes = VkDeviceSize(vertices)*48*pc.bands*sourceSamples;
    m_sheetBands = cacheable && bytes <= m_sheetBytes ? bands : 0;
    if (!lamp && m_reversePipeline) {
        pc.verifySheets = m_verifySheets;
        pc.lightPosX = sunDirX;
        pc.lightPosY = sunDirY;
        pc.lightPosZ = sunDirZ;
        pc.lightRadius = std::cos(m_lights.sunAngularRadius() * .01745329252f);
    }
    if (m_sheetBands) {
        pc.verifySheets = m_verifySheets;
        // Keep the existing guide ABI. Only finite, retained projectors use it.
        static const uint32_t guideMode = [] {
            const auto mode = qgetenv("RAY_PROJECTOR_GUIDE");
            if (mode == "off") return 0u;
            if (mode == "analytic") return 2u;
            if (mode == "reference") return 3u;
            return 1u;
        }();
        pc.guideEnabled = m_reversePipeline && pc.lightRadius > 0 ? guideMode : 0u;
        m_sheetInstances = m_meshInstances;
        const auto& box = *lamp->bounds;
        pc.gridCenterX = box.min[0];
        pc.gridCenterY = box.min[1];
        pc.gridCenterZ = 8. / (box.max[0] - box.min[0]);
        pc.gridExtent = 8. / (box.max[1] - box.min[1]);
        pc.meshVertBase = uint32_t(dirty);
        pc.meshVertCount = uint32_t(dirty >> 32);
    }
    // Retained sheets never alias. Dispatch their layers together, with
    // one barrier between tracing and deposition for the whole projector.
    const uint32_t layers = m_sheetBands ? pc.bands * sourceSamples : 1;
    // After two complete RGB passes, spend one band per frame on mesh
    // sunlight. All three channels get 44 samples by pass 128. The gather
    // divides by the exact count for each channel, including partial cycles.
    const bool rotate = m_interleaveSun && m_causticPasses >= 2;
    const uint32_t first = rotate ? (m_causticPasses - 2) % 3 : 0;
    const uint32_t end = rotate ? first + 1 : pc.bands * sourceSamples;
    for (uint32_t pass = first; pass < end; pass += layers) {
        if (m_sheetBands) pc.meshTriBase = vertices;
        pc.band = pass / sourceSamples;
        pc.meshInstance = m_sheetBands ? sourceSamples : pass % sourceSamples;
        if (pass != first) {
            VkMemoryBarrier reuse{};
            reuse.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
            reuse.srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
            reuse.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
            m_devFuncs->vkCmdPipelineBarrier(cmdBuf, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &reuse, 0, nullptr, 0, nullptr);
        }
        // The grid rejects mesh-first paths. Skip it for a mesh-only sun scene.
        if (m_lightGridNeeded) {
            // Pass 1: trace the (grid+1)^2 sheet vertices
            pc.mode = 0;
            m_devFuncs->vkCmdPushConstants(cmdBuf, m_causticsPipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT,
                                            0, sizeof(CausticsPushConstants), &pc);
            m_devFuncs->vkCmdDispatch(cmdBuf, (pc.gridWidth + 1 + 15) / 16, (pc.gridHeight + 1 + 15) / 16, layers);

            VkMemoryBarrier sheetBarrier{};
            sheetBarrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
            sheetBarrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
            sheetBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
            m_devFuncs->vkCmdPipelineBarrier(cmdBuf,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                0, 1, &sheetBarrier, 0, nullptr, 0, nullptr);

            if (m_frameLog && m_sheetBands) mark(cmdBuf, "projector-trace");
            // Compact sparse requests before the much more expensive reverse walk.
            if (pc.guideEnabled) {
                const uint32_t emptyQueue[] = {0, 1, 1, 0};
                m_devFuncs->vkCmdUpdateBuffer(cmdBuf, m_causticMeshSheetBuffer, 0, sizeof(emptyQueue), emptyQueue);
                auto reset = sheetBarrier;
                reset.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
                m_devFuncs->vkCmdPipelineBarrier(cmdBuf, VK_PIPELINE_STAGE_TRANSFER_BIT,
                    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &reset, 0, nullptr, 0, nullptr);
                pc.mode = 2;
                m_devFuncs->vkCmdPushConstants(cmdBuf, m_causticsPipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT,
                                               0, sizeof(pc), &pc);
                m_devFuncs->vkCmdDispatch(cmdBuf, (pc.gridWidth + 16) / 16, (pc.gridHeight + 16) / 16, layers);
                auto ready = sheetBarrier;
                ready.srcAccessMask |= VK_ACCESS_TRANSFER_WRITE_BIT;
                ready.dstAccessMask |= VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
                m_devFuncs->vkCmdPipelineBarrier(cmdBuf, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                    VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                    0, 1, &ready, 0, nullptr, 0, nullptr);
                m_devFuncs->vkCmdBindPipeline(cmdBuf, VK_PIPELINE_BIND_POINT_COMPUTE, m_reversePipeline);
                m_devFuncs->vkCmdDispatchIndirect(cmdBuf, m_causticMeshSheetBuffer, 0);
                m_devFuncs->vkCmdPipelineBarrier(cmdBuf, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &sheetBarrier, 0, nullptr, 0, nullptr);
                m_devFuncs->vkCmdBindPipeline(cmdBuf, VK_PIPELINE_BIND_POINT_COMPUTE, m_causticsPipeline);
            }

            if (m_frameLog && m_sheetBands) mark(cmdBuf, "projector-guide");
            // Both deposits consume the same sheet and visibility guides.
            static const bool edgeCoverage = qgetenv("RAY_PROJECTOR_FOOTPRINT") == "edge";
            pc.mode = edgeCoverage && m_sheetBands && pc.lightRadius > 0 ? 5u : 1u;
            m_devFuncs->vkCmdPushConstants(cmdBuf, m_causticsPipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT,
                                            0, sizeof(CausticsPushConstants), &pc);
            // Spectral integration also visits the last row and column of vertices.
            const uint32_t edge = m_sheetBands ? 1u : 0u;
            m_devFuncs->vkCmdDispatch(cmdBuf, (pc.gridWidth + edge + 15) / 16, (pc.gridHeight + edge + 15) / 16, layers);
        }

        // The projector traces one shared grid through the whole pile.
        if (m_physics) continue;
        // Mesh casters: trace each refractive mesh instance's vertices, then splat its triangles
        {
            VkMemoryBarrier rw{};
            rw.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
            rw.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
            rw.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;

            const auto& mats = m_materials.materials();
            uint32_t recordBase = 0;
            for (uint32_t i = 0; i < ownInstances(); i++) {
                const auto& rec = m_meshInstances[i];
                const auto& range = m_meshRanges[rec.meshId];
                bool refractive = rec.materialId < mats.size() && mats[rec.materialId].type == 2 && mats[rec.materialId].ior > 1.001f;
                if (!refractive || !rec.castsCaustics || !m_render.meshCaustics) { recordBase += range.vertCount; continue; }

                pc.meshVertBase = range.vertBase;
                pc.meshVertCount = range.vertCount;
                pc.meshTriBase = range.triBase;
                pc.meshTriCount = range.triCount;
                pc.meshInstance = i;
                pc.meshRecordBase = recordBase;
                recordBase += range.vertCount;

                pc.mode = 3;
                m_devFuncs->vkCmdPushConstants(cmdBuf, m_causticsPipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT,
                                                0, sizeof(CausticsPushConstants), &pc);
                m_devFuncs->vkCmdDispatch(cmdBuf, (range.vertCount + 255) / 256, 1, 1);
                m_devFuncs->vkCmdPipelineBarrier(cmdBuf, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                                 0, 1, &rw, 0, nullptr, 0, nullptr);

                if (m_reversePipeline)
                    m_devFuncs->vkCmdBindPipeline(cmdBuf, VK_PIPELINE_BIND_POINT_COMPUTE, m_reversePipeline);
                pc.mode = 4;
                m_devFuncs->vkCmdPushConstants(cmdBuf, m_causticsPipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT,
                                                0, sizeof(CausticsPushConstants), &pc);
                m_devFuncs->vkCmdDispatch(cmdBuf, (range.triCount + 255) / 256, 1, 1);
                if (m_reversePipeline)
                    m_devFuncs->vkCmdBindPipeline(cmdBuf, VK_PIPELINE_BIND_POINT_COMPUTE, m_causticsPipeline);
                m_devFuncs->vkCmdPipelineBarrier(cmdBuf, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                                 0, 1, &rw, 0, nullptr, 0, nullptr);
            }
        }
    }

    // Hash writes must land before the eye pass reads them
    VkMemoryBarrier readBarrier{};
    readBarrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    readBarrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    readBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    m_devFuncs->vkCmdPipelineBarrier(cmdBuf,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        0, 1, &readBarrier, 0, nullptr, 0, nullptr);

    m_causticPasses++;
}

// ============================================================================
// Hardware Ray Tracing (VK_KHR_ray_query)
// ============================================================================

void RayRenderer::loadRayTracingFunctions() {
    VkDevice dev = m_window->device();
    auto inst = m_window->vulkanInstance();
    auto getDeviceProcAddr = reinterpret_cast<PFN_vkGetDeviceProcAddr>(
        inst->getInstanceProcAddr("vkGetDeviceProcAddr"));

    m_vkCreateAccelerationStructureKHR = reinterpret_cast<PFN_vkCreateAccelerationStructureKHR>(
        getDeviceProcAddr(dev, "vkCreateAccelerationStructureKHR"));
    m_vkDestroyAccelerationStructureKHR = reinterpret_cast<PFN_vkDestroyAccelerationStructureKHR>(
        getDeviceProcAddr(dev, "vkDestroyAccelerationStructureKHR"));
    m_vkGetAccelerationStructureBuildSizesKHR = reinterpret_cast<PFN_vkGetAccelerationStructureBuildSizesKHR>(
        getDeviceProcAddr(dev, "vkGetAccelerationStructureBuildSizesKHR"));
    m_vkCmdBuildAccelerationStructuresKHR = reinterpret_cast<PFN_vkCmdBuildAccelerationStructuresKHR>(
        getDeviceProcAddr(dev, "vkCmdBuildAccelerationStructuresKHR"));
    m_vkGetBufferDeviceAddressKHR = reinterpret_cast<PFN_vkGetBufferDeviceAddressKHR>(
        getDeviceProcAddr(dev, "vkGetBufferDeviceAddressKHR"));
    m_vkGetAccelerationStructureDeviceAddressKHR = reinterpret_cast<PFN_vkGetAccelerationStructureDeviceAddressKHR>(
        getDeviceProcAddr(dev, "vkGetAccelerationStructureDeviceAddressKHR"));


    if (!m_vkCreateAccelerationStructureKHR || !m_vkGetAccelerationStructureBuildSizesKHR ||
        !m_vkCmdBuildAccelerationStructuresKHR || !m_vkGetAccelerationStructureDeviceAddressKHR ||
        !m_vkDestroyAccelerationStructureKHR || !m_vkGetBufferDeviceAddressKHR)
        qFatal("Vulkan ray query support is required");
}

void RayRenderer::buildAccelerationStructures() {
    VkDevice dev = m_window->device();
    auto address = [&](VkBuffer buffer) {
        VkBufferDeviceAddressInfo info{};
        info.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
        info.buffer = buffer;
        return m_vkGetBufferDeviceAddressKHR(dev, &info);
    };

    VkPhysicalDeviceAccelerationStructurePropertiesKHR props{};
    props.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR;
    VkPhysicalDeviceProperties2 physical{};
    physical.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    physical.pNext = &props;
    auto properties = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(
        m_window->vulkanInstance()->getInstanceProcAddr("vkGetPhysicalDeviceProperties2"));
    properties(m_window->physicalDevice(), &physical);
    const VkDeviceSize alignment = props.minAccelerationStructureScratchOffsetAlignment;

    // Builds wait in a list until the scratch memory for all of them is large,
    // then the GPU makes them together. The input has to stay until then.
    struct Waiting {
        VkAccelerationStructureGeometryKHR geometry;
        VkAccelerationStructureBuildGeometryInfoKHR info;
        VkAccelerationStructureBuildRangeInfoKHR range;
        VkDeviceSize scratch; // where its part begins
    };
    std::vector<Waiting> waiting;
    VkDeviceSize scratchBytes = 0;
    auto finishBuilds = [&] {
        if (waiting.empty()) return;
        VkBuffer scratchBuffer;
        VkDeviceMemory scratchMemory;
        createBuffer(scratchBytes + alignment - 1,
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
            VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
            scratchBuffer, scratchMemory);
        const auto scratchAddress = (address(scratchBuffer) + alignment - 1) & ~(alignment - 1);
        std::vector<VkAccelerationStructureBuildGeometryInfoKHR> infos;
        std::vector<const VkAccelerationStructureBuildRangeInfoKHR*> ranges;
        for (auto& w : waiting) {
            w.info.pGeometries = &w.geometry;
            w.info.scratchData.deviceAddress = scratchAddress + w.scratch;
            infos.push_back(w.info);
            ranges.push_back(&w.range);
        }

        VkCommandBuffer cmdBuf;
        VkCommandBufferAllocateInfo allocInfo{};
        allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        allocInfo.commandPool = m_window->graphicsCommandPool();
        allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocInfo.commandBufferCount = 1;
        m_devFuncs->vkAllocateCommandBuffers(dev, &allocInfo, &cmdBuf);

        VkCommandBufferBeginInfo beginInfo{};
        beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        m_devFuncs->vkBeginCommandBuffer(cmdBuf, &beginInfo);
        m_vkCmdBuildAccelerationStructuresKHR(cmdBuf, uint32_t(infos.size()), infos.data(), ranges.data());
        m_devFuncs->vkEndCommandBuffer(cmdBuf);

        // Submit and wait
        VkSubmitInfo submitInfo{};
        submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        submitInfo.commandBufferCount = 1;
        submitInfo.pCommandBuffers = &cmdBuf;

        VkFenceCreateInfo fenceInfo{};
        fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        VkFence fence;
        m_devFuncs->vkCreateFence(dev, &fenceInfo, nullptr, &fence);
        if (m_devFuncs->vkQueueSubmit(m_window->graphicsQueue(), 1, &submitInfo, fence) != VK_SUCCESS ||
            m_devFuncs->vkWaitForFences(dev, 1, &fence, VK_TRUE, UINT64_MAX) != VK_SUCCESS)
            qFatal("Acceleration structure build failed");

        // Cleanup
        m_devFuncs->vkDestroyFence(dev, fence, nullptr);
        m_devFuncs->vkFreeCommandBuffers(dev, m_window->graphicsCommandPool(), 1, &cmdBuf);
        m_devFuncs->vkDestroyBuffer(dev, scratchBuffer, nullptr);
        m_devFuncs->vkFreeMemory(dev, scratchMemory, nullptr);
        waiting.clear();
        scratchBytes = 0;
    };
    auto build = [&](const VkAccelerationStructureGeometryKHR& geometry, uint32_t primitiveCount,
                     AccelerationStructure& out) {
        const auto type = geometry.geometryType == VK_GEOMETRY_TYPE_INSTANCES_KHR
            ? VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR : VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
        // Get build sizes
        VkAccelerationStructureBuildGeometryInfoKHR buildInfo{};
        buildInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
        buildInfo.type = type;
        buildInfo.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
        buildInfo.geometryCount = 1;
        buildInfo.pGeometries = &geometry;

        VkAccelerationStructureBuildSizesInfoKHR sizeInfo{};
        sizeInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
        m_vkGetAccelerationStructureBuildSizesKHR(dev, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
            &buildInfo, &primitiveCount, &sizeInfo);

        // Create structure buffer
        createBuffer(sizeInfo.accelerationStructureSize,
            VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR |
            VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
            VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
            out.buffer, out.memory);

        // Create structure
        VkAccelerationStructureCreateInfoKHR createInfo{};
        createInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR;
        createInfo.buffer = out.buffer;
        createInfo.size = sizeInfo.accelerationStructureSize;
        createInfo.type = type;
        if (m_vkCreateAccelerationStructureKHR(dev, &createInfo, nullptr, &out.handle) != VK_SUCCESS)
            qFatal("Failed to create acceleration structure");

        buildInfo.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
        buildInfo.dstAccelerationStructure = out.handle;
        waiting.push_back({geometry, buildInfo, {primitiveCount, 0, 0, 0}, scratchBytes});
        scratchBytes = (scratchBytes + sizeInfo.buildScratchSize + alignment - 1) & ~(alignment - 1);
        if (scratchBytes > VkDeviceSize(128) << 20) finishBuilds();
    };

    // A build is fenced before the temporary input buffer is reused.
    VkBuffer input{};
    VkDeviceMemory memory{};
    auto upload = [&](const auto& values) {
        const auto bytes = sizeof(values[0]) * values.size();
        createBuffer(bytes, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR |
                     VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                     input, memory);
        void* dst;
        m_devFuncs->vkMapMemory(dev, memory, 0, bytes, 0, &dst);
        memcpy(dst, values.data(), bytes);
        m_devFuncs->vkUnmapMemory(dev, memory);
        return address(input);
    };
    auto releaseInput = [&] {
        finishBuilds();
        m_devFuncs->vkDestroyBuffer(dev, input, nullptr);
        m_devFuncs->vkFreeMemory(dev, memory, nullptr);
    };

    // On a land this tree serves the caustics, and pictures on the scene's own
    // meshes when light is baked. It leaves out plants and ground, which have a
    // tree of their own and change while it stays.
    std::set<uint32_t> own;
    // Indexed sunlight uses world-space intersections between objects.
    // Only glass interiors and texture lookups need the local-space copy.
    // Coincident unrelated assets here cost a traversal at every reflection.
    const bool compact = indexedSun() && !(m_scene && (m_scene->animated.count("material") ||
                                                       m_scene->animated.count("materials")));
    const auto& materials = m_materials.materials();
    const auto local = [&](uint32_t id) {
        return id >= materials.size() || materials[id].ior > 1.001f || materials[id].baseMap;
    };
    std::set<uint32_t> inspected;
    for (size_t i = 0; m_land && i < ownInstances(); ++i) {
        const auto& inst = m_meshInstances[i];
        if (!compact || inst.materialId != UINT32_MAX) {
            if (!compact || local(inst.materialId)) own.insert(inst.meshId);
        } else if (inspected.insert(inst.meshId).second) {
            const auto& mesh = m_meshRanges[inst.meshId];
            const auto first = m_meshTriangles.begin() + mesh.triBase;
            if (std::any_of(first, first + mesh.triCount, [&](const auto& tri) { return local(tri.materialId); }))
                own.insert(inst.meshId);
        }
    }
    std::set<uint32_t> ownMasks;
    for (uint32_t id : own) ownMasks.insert(id % 7);
    const bool sharedMasks = ownMasks.size() < own.size();

    std::vector<VkAccelerationStructureInstanceKHR> instances;
    auto add = [&](VkAccelerationStructureGeometryKHR geometry, uint32_t count, uint32_t mask, uint32_t id) {
        geometry.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
        auto& as = m_bottomLevels.emplace_back();
        build(geometry, count, as);
        const bool mesh = geometry.geometryType == VK_GEOMETRY_TYPE_TRIANGLES_KHR;
        if (m_land && mesh && !own.count(id)) return;
        VkAccelerationStructureDeviceAddressInfoKHR info{};
        info.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR;
        info.accelerationStructure = as.handle;
        VkAccelerationStructureInstanceKHR inst{};
        inst.transform.matrix[0][0] = inst.transform.matrix[1][1] = inst.transform.matrix[2][2] = 1;
        inst.mask = mask;
        inst.instanceCustomIndex = id;
        // Meshes of a land are opaque. Where two share a mask, mesh.glsl has
        // to see each candidate to tell them apart.
        if (m_land && mesh && sharedMasks) inst.flags = VK_GEOMETRY_INSTANCE_FORCE_NO_OPAQUE_BIT_KHR;
        inst.accelerationStructureReference = m_vkGetAccelerationStructureDeviceAddressKHR(dev, &info);
        instances.push_back(inst);
    };

    // Mask 1 covers procedural roots and the invisible surface in world space.
    // The hierarchy is built once, so a shape on a track needs room to turn.
    const bool turning = m_scene && m_scene->animated.count("shape");
    std::vector<VkAabbPositionsKHR> boxes;
    for (uint32_t i = 0; m_causticsActive && i < m_csgScene.primitiveCount(); ++i) {
        const auto b = m_csgScene.computePrimitiveAABB(i, turning);
        boxes.push_back({b.min.x, b.min.y, b.min.z, b.max.x, b.max.y, b.max.z});
    }
    if (!boxes.empty()) {
        VkAccelerationStructureGeometryKHR geom{};
        geom.geometryType = VK_GEOMETRY_TYPE_AABBS_KHR;
        auto& data = geom.geometry.aabbs;
        data.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_AABBS_DATA_KHR;
        data.data.deviceAddress = upload(boxes);
        data.stride = sizeof(VkAabbPositionsKHR);
        add(geom, uint32_t(boxes.size()), 1, 0);
        releaseInput();
    }

    // One hierarchy per asset. Both passes transform rays to its local space.
    // Seven disjoint masks allow automatic closest hits. Beyond seven assets
    // mesh.glsl checks the custom index on candidates sharing the same mask.
    if (!m_meshTriangles.empty()) {
        std::vector<uint32_t> indices;
        indices.reserve(3 * m_meshTriangles.size());
        for (const auto& t : m_meshTriangles) indices.insert(indices.end(), {t.v0, t.v1, t.v2});
        const auto base = upload(indices);
        for (uint32_t id = 0; id < m_meshRanges.size(); ++id) {
            const auto& mesh = m_meshRanges[id];
            m_meshLevels.push_back(uint32_t(m_bottomLevels.size()));
            if (!mesh.triCount) continue;
            VkAccelerationStructureGeometryKHR geom{};
            geom.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
            const auto first = m_meshTriangles.begin() + mesh.triBase;
            const bool holes = id != m_surfaceMesh && std::any_of(first, first + mesh.triCount,
                [&](const auto& t) { return m_materials.hasMask(t.materialId); });
            // The tree over many instances tells meshes apart by itself.
            if (id == m_surfaceMesh || ((m_meshRanges.size() <= 7 || manyInstances()) && !holes)) geom.flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
            auto& data = geom.geometry.triangles;
            data.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
            data.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
            data.vertexData.deviceAddress = address(m_meshVertexBuffer);
            data.vertexStride = sizeof(parametric::GPUVertex);
            data.maxVertex = uint32_t(m_meshVertices.size() - 1);
            data.indexType = VK_INDEX_TYPE_UINT32;
            data.indexData.deviceAddress = base + 3 * sizeof(uint32_t) * mesh.triBase;
            add(geom, mesh.triCount, id == m_surfaceMesh ? 1u : 2u << (id % 7u), id);
        }
        releaseInput();
    }

    VkAccelerationStructureGeometryKHR top{};
    top.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
    top.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
    top.geometry.instances.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
    // An empty scene still needs a valid descriptor for the eye shader.
    const auto count = uint32_t(instances.size());
    if (!count) instances.emplace_back();
    top.geometry.instances.data.deviceAddress = upload(instances);
    build(top, count, m_topLevel);
    releaseInput();
    printf("  Built ray query hierarchy for %zu primitive bounds and %zu meshes\n", boxes.size(), m_meshRanges.size());
}

void RayRenderer::recordComputeCommands(VkCommandBuffer cmdBuf) {
    const bool openingWalk = !m_totalFrames && m_needsImageTransition && !m_capturePending && !m_captureFrames &&
        m_restore && m_restore->walking && !m_restore->flying && !m_restore->cartesian &&
        m_ground && m_land && m_land->regions && m_land->vegetated();
    QSize sz = m_renderSize;

    if (m_needsImageTransition) {
        // Output image transition
        transitionImageLayout(cmdBuf, m_storageImage,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
            0, VK_ACCESS_SHADER_WRITE_BIT,
            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
        m_needsImageTransition = false;
    }

    // Finish the previous presentation and field writes before reusing their storage.
    {
        VkMemoryBarrier frameBarrier{};
        frameBarrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        frameBarrier.srcAccessMask = VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT;
        frameBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
        m_devFuncs->vkCmdPipelineBarrier(cmdBuf, VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                                         0, 1, &frameBarrier, 0, nullptr, 0, nullptr);
    }

    // A restored landscape may replace the previous frame's shadow maps.
    if (m_restore) applyView(cmdBuf);

    // GPU frame time: read the pool written TIMESTAMP_RING frames ago, then
    // reuse it for this frame. Both passes are bracketed.
    int slot = int(m_totalFrames % TIMESTAMP_RING);
    VkQueryPool pool = m_timestampPools[slot];
    if (pool && m_timestampWritten[slot]) {
        uint64_t ts[2] = {0, 0};
        if (m_devFuncs->vkGetQueryPoolResults(m_window->device(), pool, 0, 2, sizeof(ts), ts,
                                              sizeof(uint64_t), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS && ts[1] > ts[0]) {
            float period = m_window->physicalDeviceProperties()->limits.timestampPeriod;
            m_gpuFrameMs = float(ts[1] - ts[0]) * period / 1.0e6f;
            // The legacy column keeps the previous value on a miss. Only
            // attach an identity to a query that actually returned data.
            if (m_frameLog) {
                m_frameLog.count("gpu-frame", m_totalFrames + 1 - TIMESTAMP_RING);
                m_frameLog.count("gpu-us", std::llround(m_gpuFrameMs * 1000.));
            }
            m_gpuMsSum += m_gpuFrameMs;
            m_gpuMsCount++;
            if (m_stats) m_stats->gpu(m_gpuFrameMs);
        }
    }
    if (pool) {
        m_devFuncs->vkCmdResetQueryPool(cmdBuf, pool, 0, 2);
        m_devFuncs->vkCmdWriteTimestamp(cmdBuf, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, pool, 0);
        m_timestampWritten[slot] = true;
    }

    QString parts;
    m_marking = m_markPools[slot] && (m_stats || m_frameLog);
    if (m_marking) {
        auto& marks = m_marks[slot];
        uint64_t at[mostMarks];
        const float period = m_window->physicalDeviceProperties()->limits.timestampPeriod;
        if (marks.size() > 1 && m_devFuncs->vkGetQueryPoolResults(m_window->device(), m_markPools[slot], 0, uint32_t(marks.size()), sizeof(at), at,
                                                                 sizeof(uint64_t), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
            if (m_frameLog) m_frameLog.count("gpu-mark-frame", m_totalFrames + 1 - TIMESTAMP_RING);
            for (size_t i = 1; i < marks.size(); ++i) {
                const double ms = (at[i] - at[i - 1]) * period * 1e-6;
                if (m_stats) m_stats->pass(marks[i], ms);
                parts += QString(" gpu-%1 %2").arg(marks[i]).arg(ms, 0, 'f', 2);
            }
        }
        marks.clear();
        m_devFuncs->vkCmdResetQueryPool(cmdBuf, m_markPools[slot], 0, mostMarks);
        mark(cmdBuf, "start");
    }
    if (m_meshDirty && m_causticsActive) updateCausticGridBounds();
    const auto previousPose = m_field.pose;
    QElapsedTimer part;
    part.start();
    if (m_land) {
        uploadMeshInstances(cmdBuf);
        m_land->update(cmdBuf, m_camera.position(), openingWalk || m_openingSurface.isValid());
        // A fresh visibility map restarts refinement even if all traced
        // instances are unchanged.
        m_landChanged = m_land->replanted || m_land->mapsPublished();
        m_landMoved |= m_landChanged;
        m_treeDirty |= m_land->replanted;
        m_frameLog.step("bodies");
        m_falls->place(cmdBuf);
        m_frameNotes = QString("land %1 ").arg(part.nsecsElapsed() * 1e-6, 0, 'f', 2);
        part.restart();
    }
    m_frameLog.step("pick");
    if (m_levelPass) pickLevels();
    if (m_levelPass) reopenView(cmdBuf);
    m_frameLog.step("tree");
    const auto picked = part.nsecsElapsed();
    const bool buildTree = m_worldTree && (m_meshDirty || m_treeDirty);
    if (m_frameLog) m_frameLog.count("tlas", buildTree);
    if (buildTree) recordWorldTree(cmdBuf);
    if (m_worldTree) m_worldTree->recordLamps(cmdBuf);
    mark(cmdBuf, "trees");
    if (m_levelPass) m_frameNotes += QString("pick %1 tree %2").arg(picked * 1e-6, 0, 'f', 2).arg((part.nsecsElapsed() - picked) * 1e-6, 0, 'f', 2);
    m_treeDirty = false;
    m_frameNotes += parts;
    m_frameLog.step("record");
    uploadMeshInstances(cmdBuf);
    auto& probes = m_field.probes;
    if (m_splatPass && !probes.table.empty()) {
        scheduleProbes(cmdBuf);
        if (probes.dirty) {
            updateStorage(m_devFuncs, cmdBuf, m_cameraHistoryBuffer, probes.table.size()*sizeof(probes.table[0]),
                          probes.table.data(), cameraHeader + m_radianceProbe.sizeInBytes());
            probes.dirty = false;
        }
    }
    // One photon batch per frame, accumulated into the caustic hash
    recordCausticsPass(cmdBuf);
    if (m_frameLog && m_sheetBands) mark(cmdBuf, "projector-deposit");

    m_devFuncs->vkCmdBindPipeline(cmdBuf, VK_PIPELINE_BIND_POINT_COMPUTE, m_computePipeline);
    m_devFuncs->vkCmdBindDescriptorSets(cmdBuf, VK_PIPELINE_BIND_POINT_COMPUTE,
        m_pipelineLayout, 0, 1, &m_descriptorSet, 0, nullptr);

    const RayCamera view = shiftView();
    RayPushConstants pc{};
    pc.width = sz.width();
    pc.height = sz.height();

    // Dense meshes can spend far more on the lens than on lighting.
    // Refresh the entire pose immediately, then distribute exact pixels over
    // an odd number of frames so each pixel visits all four field phases.
    const bool dense = !liveSplats() && !m_splats && !m_physics && !m_scene && !m_levelPass && std::any_of(m_meshInstances.begin(), m_meshInstances.end(),
        [&](const auto& instance) { return m_meshRanges[instance.meshId].triCount >= 65536; });
    const bool capture = m_capturePending && captureProgress() + 1 >= m_captureFrames;
    const bool preview = dense && !m_frameIndex && !capture;
    const uint32_t rays = m_render.aperture > 0 ? m_render.lensSamples : 1;
    const uint64_t pixels = uint64_t(pc.width) * pc.height;
    constexpr uint64_t batch = 600000;
    const uint32_t slices = std::min(31u, uint32_t((pixels * rays + batch - 1) / batch) | 1u);
    m_displaySlices = dense ? slices : 1u;
    pc.sliceCount = preview || capture ? 1u : m_displaySlices;
    pc.sliceIndex = m_frameIndex ? (m_frameIndex - 1) % pc.sliceCount : 0;
    pc.pixelStride = preview ? std::max(1u, uint32_t(std::round(std::sqrt(double(pixels) / batch)))) : 1u;

    m_camera.getPosition(pc.camPosX, pc.camPosY, pc.camPosZ);
    const auto aim = m_camera.aim();
    pc.camTargetX = aim.x();
    pc.camTargetY = aim.y();
    pc.camTargetZ = aim.z();
    pc.numCSGPrimitives = m_csgScene.primitiveCount();
    pc.numCSGNodes = m_csgScene.nodeCount();
    pc.numCSGRoots = m_csgScene.rootCount();
    pc.numCSGBVHNodes = static_cast<uint32_t>(m_csgBVH.nodeCount());
    pc.numMaterials = m_materials.count();
    pc.numLights = m_lights.totalCount();
    pc.sunAngularRadius = m_lights.sunAngularRadius() * 3.14159265f / 180.0f;  // Convert to radians
    pc.floorEnabled = m_floor.enabled ? 1 : 0;
    pc.floorY = m_floor.y;
    pc.floorMaterialId = m_materials.find(m_floor.materialName);
    pc.numEmissiveLights = m_lights.emissiveCount();
    pc.numSpotLights = m_lights.spotLightCount();
    pc.bgR = m_background.r;
    pc.bgG = m_background.g;
    pc.bgB = m_background.b;
    pc.skyAmbient = m_lights.skyAmbient();
    pc.updateGI = 0;
    if (m_field.clear) m_field.frame = 0, m_shadowReset = true;
    if (m_field.clear || m_field.relight) m_field.glassFrame = 0;
    pc.fieldFrame = m_field.frame;
    pc.fieldFlags = m_field.flags(getenv("RAY_FIELD_DUMP") != nullptr);
    if (m_splatPass && !probes.table.empty()) pc.fieldFlags |= 8192u;
    if (m_field.clear) m_field.lightFrame = 0;
    else if (m_field.follow && !m_field.remembered) m_field.lightFrame = m_field.frame + 1;
    if (m_field.follow && !m_field.clear && !m_field.remembered) pc.fieldFlags |= 32768u;
    if (m_memoryPass) pc.fieldFlags |= 131072u;
    if (liveSplats()) pc.fieldFlags |= 65536u;
    if (previousPose != m_field.pose) pc.fieldFlags |= 64u;
    if (m_interleaveSun) pc.fieldFlags |= 512u;
    if (m_levelPass) pc.fieldFlags |= 524288u;
    const bool drawSea = m_seaPass && m_levelPass && showing() == Show::Picture;
    if (drawSea) pc.fieldFlags |= RayPushConstants::seaFlag;
    const bool lakePicture = m_lakeLooks && m_levelPass && m_lakePicture && (preview || m_render.aperture == 0);
    if (lakePicture) pc.fieldFlags |= RayPushConstants::lakeFlag;
    if (const auto& light = m_lights.directional; light && light->enabled()) {
        pc.fieldFlags |= RayPushConstants::directionalFlag;
        if (light->shadow) pc.fieldFlags |= RayPushConstants::directionalShadowFlag;
    }
    pc.fieldFlags |= levelsSeen({pc.camPosX, pc.camPosY, pc.camPosZ});
    if (drawsSun()) pc.fieldFlags |= 4194304u;
    if (distantShown()) pc.fieldFlags |= 8388608u;
    if (m_land) {
        // Rays cached before a tile came late count as 4 at most. Their age
        // is known in steps of 128 frames, see sunSlot in field/landscape.glsl.
        if (m_land->late) m_lateFrame = pc.fieldFrame;
        else if (pc.fieldFrame < m_lateFrame) m_lateFrame = 1; // frames count from 0 again
        if (const uint32_t steps = (pc.fieldFrame >> 7) - (m_lateFrame >> 7); m_lateFrame && steps < 15)
            pc.fieldFlags |= (steps + 1) << RayPushConstants::lateShift;
        // Places on the ground forget them altogether, see cellSun there. When
        // many tiles come one after the other they get some frames in between,
        // or none would ever have more than a ray or two.
        m_forgets |= m_land->late;
        if (m_forgets && m_totalFrames - m_forgotFrame >= 16) ++m_forgot, m_forgotFrame = m_totalFrames, m_forgets = false;
    }
    pc.numMeshes = uint32_t(m_meshRanges.size());
    pc.causticPasses = m_field.room ? m_field.glassFrame : m_causticPasses;

    m_devFuncs->vkCmdPushConstants(cmdBuf, m_pipelineLayout,
        VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(RayPushConstants), &pc);

    // Previous position is used only to prioritize world-space refinement.
    {
        const QVector3D cur[3]{{pc.camPosX, pc.camPosY, pc.camPosZ}, aim, m_camera.over()};
        if (!m_prevCamValid) { std::copy_n(cur, 3, m_prevCam); m_prevCamValid = true; }
        struct {
            float prevPos[4], prevTarget[4], projector[4];
            uint32_t source, lensSampling, lensSamples, pose;
            float up[4], prevUp[4];
            LightField::Changes changes;
        } hist{};
        static_assert(sizeof(hist) == cameraHeader);
        for (int k = 0; k < 3; ++k) hist.prevPos[k] = m_prevCam[0][k], hist.prevTarget[k] = m_prevCam[1][k], hist.prevUp[k] = m_prevCam[2][k], hist.up[k] = cur[2][k];
        hist.prevPos[3] = m_camera.filmScale;
        hist.prevTarget[3] = m_render.focusDistance;
        hist.projector[3] = preview ? 0.f : m_render.aperture * .5f;
        hist.lensSampling = uint32_t(m_render.lensSampling);
        hist.lensSamples = m_render.lensSamples;
        hist.pose = m_field.pose;
        hist.changes = m_field.changes;
        memcpy(&hist.changes.origin[3], &m_field.lightFrame, sizeof(uint32_t));
        hist.up[3] = float(m_forgot);
        if (m_worldTree) memcpy(&hist.prevUp[3], &m_worldTree->shapeRevision, sizeof(uint32_t));
        hist.source = m_physics ? m_physics->scene().sourcePrimitive : UINT32_MAX;
        if (m_physics) {
            const auto& s = m_physics->scene();
            hist.projector[0] = s.apertureX;
            hist.projector[1] = s.apertureY;
            hist.projector[2] = s.pitch;
        }
        updateStorage(m_devFuncs,cmdBuf,m_cameraHistoryBuffer,sizeof(hist),&hist);
        std::copy_n(cur, 3, m_prevCam);
    }

    // Never import camera samples from another view, edit, or pupil.
    // No shader for bodies smooths edges, since a land has levels of splats instead.
    const bool aa = showing() == Show::Picture && !bodiesShow() && !liveSplats() && !m_levelPass && m_aaStorage && m_antialias && m_frameIndex && m_render.aperture == 0 &&
        !m_field.clear && !m_field.relight && !m_field.follow && !m_field.coverage && !m_field.bounce && previousPose == m_field.pose;
    if (aa && !m_aaFrames) {
        // A sliced first sweep leaves some pixels untouched for several
        // frames. An empty owner there prevents reading the previous view.
        m_devFuncs->vkCmdFillBuffer(cmdBuf,m_lensBuffer,0,VK_WHOLE_SIZE,0);
    }
    m_aaFrames = aa ? m_aaFrames+1 : 0;
    // Subpixel samples keep the light they were taken in. Replace them at
    // growing intervals while it settles, then twice more once it is quiet.
    bool refresh = false;
    if (!aa) m_lightQuiet = m_lightBusy = 0;
    if (!aa || m_lightBusy > 8) m_aaRounds = 2;
    if (m_lightQuiet < 4) {
        for (uint32_t at = 24; at <= m_aaFrames; at *= 4) refresh |= at == m_aaFrames;
    } else if (m_aaRounds && (m_aaRounds == 2 || (m_aaFrames > m_aaRefreshed + 8 &&
                                                  !m_feedback[4 * m_window->currentFrame() + 2]))) {
        --m_aaRounds;
        refresh = true;
    }
    if (refresh) {
        m_aaRefreshed = m_aaFrames;
        m_quietFrames = 0; // the demand of this round is a few frames away
    }
    // Approximate directional matches are for navigation only. A stationary
    // sweep always replaces those estimates with exact primary paths.
    const bool optics = m_field.optics && !m_field.coverage && !m_field.bounce &&
        m_render.aperture == 0 && previousPose == m_field.pose;
    if (optics) pc.fieldFlags |= 2048u;
    if (!m_frameIndex && (!capture || autoOrbit())) pc.fieldFlags |= 4096u;
    recordField(cmdBuf, pc);
    mark(cmdBuf, "field");
    if (m_shadowPass && !m_field.room && pc.numEmissiveLights + pc.numLights > 1 && (!m_capturePending || showing() == Show::Shadows) && !(m_worldTree && m_worldTree->lampCount)) {
        recordShadowCache(cmdBuf, pc, m_shadowReset || previousPose != m_field.pose);
        m_shadowReset = false;
        mark(cmdBuf, "shadows");
        pc.fieldFlags |= 262144u;
        m_devFuncs->vkCmdPushConstants(cmdBuf, m_pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
    }
    const uint32_t spanX = 16 * pc.pixelStride * pc.sliceCount;
    const uint32_t spanY = 16 * pc.pixelStride;
    uint32_t groupCountX = (pc.width + spanX - 1) / spanX;
    uint32_t groupCountY = (pc.height + spanY - 1) / spanY;
    // A sliced dense-mesh update cannot gather neighbors from another pose.
    // Water needs the ray depth. Lens projection would reuse that word for
    // packed color, so trace the pupil directly in these views.
    const bool water = m_lakeLooks || (m_seaPass && m_levelPass);
    const bool projectLens = !water && m_lensBuffer && !preview && pc.sliceCount == 1 && m_render.aperture > 0;
    // Like defocus, the aa gather needs a complete neighborhood from one pose.
    const bool fringe = showing() == Show::Picture && !m_field.room && m_lensBuffer && !preview && pc.sliceCount == 1 && m_render.aperture == 0 &&
        !m_field.coverage && !m_field.bounce && hasDispersiveGlass() && (!m_levelPass || m_aaStorage); // see pass 34
    if (aa || fringe || projectLens) {
        if (aa) pc.fieldFlags |= 1024u;
        if (aa || fringe) pc.fieldFlags |= 256u;
        else pc.fieldFlags |= 128u;
        m_devFuncs->vkCmdPushConstants(cmdBuf, m_pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
    }
    if (m_worldTree) {
        if (windy()) {
            // With the colors of distant forest: how far clouds have moved, and the time.
            float words[3][4];
            const auto drift = cloudDrift();
            for (int k = 0; k < 3; ++k) {
                std::copy_n(m_worldTree->colors[size_t(k) + 1].data(), 3, words[k]);
                words[k][3] = k == 0 ? drift.x() : k == 1 ? drift.z() : float(std::fmod(m_windTime, 36000.));
            }
            updateStorage(m_devFuncs, cmdBuf, m_worldTree->canopy, sizeof(words), words, 32 + 16);
        }
        if (m_exposureChanged) {
            const float eye[4] = {std::exp2(m_exposure), meter(), m_land && m_land->weather ? 0.f : 1.f, sheetsAbove()};
            updateStorage(m_devFuncs, cmdBuf, m_worldTree->canopy, sizeof(eye), eye, 32 + 8 * 16);
            m_exposureChanged = false;
        }
        if (m_land && m_land->planet) {
            // Where the scene lies, so that the grain of the ground stays when it moves.
            float words[3][4];
            for (int k = 0; k < 3; ++k) {
                std::copy_n(m_worldTree->colors[size_t(k) + 5].data(), 3, words[k]);
                const double at = m_land->frame.at[k];
                words[k][3] = float(at - 4096 * std::floor(at / 4096));
            }
            updateStorage(m_devFuncs, cmdBuf, m_worldTree->canopy, sizeof(words), words, 32 + 5 * 16);
            if (const auto& origin = m_worldTree->mixOrigin) {
                float offset[4]{};
                for (int k = 0; k < 3; ++k) offset[k] = float(m_land->frame.at[k] - (*origin)[k]);
                updateStorage(m_devFuncs, cmdBuf, m_worldTree->canopy, sizeof(offset), offset,
                              WorldTree::canopyHead - sizeof(WorldTree::Ground) + offsetof(WorldTree::Ground, mixOrigin));
            }
            if (const auto& origin = m_worldTree->fineOrigin) {
                // Subtract before conversion. The shader recovers the exact
                // tile offset by rounding the difference of two metre origins.
                float offset[4]{};
                for (int k = 0; k < 3; ++k) offset[k] = float(m_land->frame.at[k] - (*origin)[k]);
                updateStorage(m_devFuncs, cmdBuf, m_worldTree->canopy, sizeof(offset), offset, WorldTree::canopyHead - sizeof(offset));
            }
        }
        if (m_land && (!m_land->lakes.empty() || m_land->hasSeaOptics())) {
            const auto& words = m_land->lakeWords({pc.camPosX, pc.camPosY, pc.camPosZ});
            updateStorage(m_devFuncs, cmdBuf, m_lakeBuffer, words.size() * 4, words.data());
            if (m_lakePicture) clearLakePicture(cmdBuf);
        }
        // Light the air before the pixels that look through it: first the shade
        // of the clouds along lines from the eye, then blocks of the picture.
        for (const auto& [pass, groups] : {std::pair(35u, WorldTree::shaftLines), std::pair(30u, (((pc.width + 7) / 8 + 1) * ((pc.height + 7) / 8 + 1) + 192 * 108 + 1 + 255) / 256)}) {
            RayPushConstants air = pc;
            air.updateGI = pass;
            if (pass == 30) air.sliceIndex = m_meterMicros; // airBlocks covers the entire view
            bindPass(cmdBuf, pass);
            m_devFuncs->vkCmdPushConstants(cmdBuf, m_pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(air), &air);
            m_devFuncs->vkCmdDispatch(cmdBuf, groups, 1, 1);
            VkMemoryBarrier lit{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT};
            m_devFuncs->vkCmdPipelineBarrier(cmdBuf, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &lit, 0, nullptr, 0, nullptr);
        }
        m_devFuncs->vkCmdPushConstants(cmdBuf, m_pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
    }
    if (!m_shapePipelines.empty()) {
        RayPushConstants blocks = pc;
        blocks.updateGI = 33;
        bindPass(cmdBuf, 33);
        m_devFuncs->vkCmdPushConstants(cmdBuf, m_pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(blocks), &blocks);
        m_devFuncs->vkCmdDispatch(cmdBuf, (pc.width / (16 * pc.pixelStride) + 16) / 16, (pc.height / (16 * pc.pixelStride) + 16) / 16, 1);
        VkMemoryBarrier told{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT};
        m_devFuncs->vkCmdPipelineBarrier(cmdBuf, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &told, 0, nullptr, 0, nullptr);
        m_devFuncs->vkCmdPushConstants(cmdBuf, m_pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
    }
    mark(cmdBuf, "air");
    bindPass(cmdBuf, 0);
    m_devFuncs->vkCmdDispatch(cmdBuf, groupCountX, groupCountY, 1);
    for (auto pipeline : bodiesShow() ? m_bodyShaders.shapes : m_shapePipelines) {
        m_devFuncs->vkCmdBindPipeline(cmdBuf, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
        m_devFuncs->vkCmdDispatch(cmdBuf, groupCountX, groupCountY, 1);
    }
    if (lakePicture) {
        VkMemoryBarrier seen{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT};
        m_devFuncs->vkCmdPipelineBarrier(cmdBuf, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &seen, 0, nullptr, 0, nullptr);
        m_devFuncs->vkCmdBindPipeline(cmdBuf, VK_PIPELINE_BIND_POINT_COMPUTE, m_lakeLooks);
        // One ray for a block of 4 x 4 pixels, then 2304 to all sides.
        const uint32_t across = ((pc.width + 3) / 4 + 15) / 16;
        m_devFuncs->vkCmdDispatch(cmdBuf, across, ((pc.height + 3) / 4 + 15) / 16 + (2304 + 256 * across - 1) / (256 * across), 1);
    }
    mark(cmdBuf, "camera");
    if (drawSea) {
        VkMemoryBarrier seen{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT};
        m_devFuncs->vkCmdPipelineBarrier(cmdBuf, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &seen, 0, nullptr, 0, nullptr);
        m_devFuncs->vkCmdBindPipeline(cmdBuf, VK_PIPELINE_BIND_POINT_COMPUTE, m_seaPass);
        m_devFuncs->vkCmdDispatch(cmdBuf, (pc.width + 15) / 16, (pc.height + 15) / 16, 1);
        mark(cmdBuf, "sea");
    }
    bindPass(cmdBuf, UINT32_MAX);
    const bool depthPass = m_splatPass || liveSplats() || (capture && m_window->property("splatExport").toBool() && m_lensBuffer);
    m_spectrum = spectralView();
    if (projectLens || fringe || aa || optics || depthPass || m_spectrum.emission()) {
        auto post = [&](uint32_t pass, bool indirect = false) {
            VkMemoryBarrier ready{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
            ready.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
            ready.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
            VkPipelineStageFlags stages = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
            if (indirect) {
                stages |= VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT;
                ready.dstAccessMask |= VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
            }
            m_devFuncs->vkCmdPipelineBarrier(cmdBuf, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                stages, 0, 1, &ready, 0, nullptr, 0, nullptr);
            pc.updateGI = pass;
            bindPass(cmdBuf, pass);
            m_devFuncs->vkCmdPushConstants(cmdBuf, m_pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
            if (pass == 10)
                m_devFuncs->vkCmdDispatch(cmdBuf, LightField::opticalBudget / 256, 1, 1);
            else if (indirect)
                m_devFuncs->vkCmdDispatchIndirect(cmdBuf, m_lensBuffer, 0);
            else
                m_devFuncs->vkCmdDispatch(cmdBuf, (pc.width+15)/16, (pc.height+15)/16, 1);
        };
        pc.sliceCount = 1;
        if (m_spectrum.emission()) {
            // This dispatch only consumes camera depth. The pass-local
            // background slots carry the three sensor wavelengths in nm.
            const auto prior = pc;
            const auto bands = m_spectrum.request.nm;
            pc.bgR = bands[0], pc.bgG = bands[1], pc.bgB = bands[2];
            post(38);
            pc = prior;
        } else if (projectLens) {
            post(4); // silhouettes
            post(5); // gather and queue pupil rays
            post(6,true);
        } else if (aa || fringe) {
            if (aa) {
                if (refresh) pc.fieldFlags |= 16384u;
                post(8); // measure neighboring paths and queue subpixel samples
                // Later rounds only read light. Glass scatters their rays over
                // new patches, and measuring those would never end.
                pc.fieldFlags &= ~16384u;
                if (m_aaFrames >= 96) pc.fieldFlags |= 16384u;
                post(9,true);
                pc.fieldFlags &= ~16384u;
            }
            post(7); // combine transmission, dispersion and front reflection
            if (m_levelPass && !aa) post(34); // splats need the depth of glass again
        }
        if (optics) post(10); // publish after all readers finish
        if (depthPass) {
            pc.pixelStride = 1;
            m_bakePC = pc;
            m_bakePC.fieldFlags &= 4u | 16u | 512u | 8192u; // scene state, no display filters or debug overlays
            post(11);
        }
        bindPass(cmdBuf, UINT32_MAX); // live splats bind none of their own
    }

    mark(cmdBuf, "edges");
    // Distant pictures and the stellar disc have no sampled temperature.
    recordDistant(cmdBuf, pc); // also clears stale guides and submission flags when skipped
    if (m_splatPass) recordSplatPass(cmdBuf, pc);
    if (liveSplats()) recordLiveSplats(cmdBuf, pc);
    if (m_worldTree && (m_worldTree->lampCount || !m_levelPass)) sendRays(cmdBuf, pc, false);
    if (m_levelPass) {
        if (m_spectrum.emission()) sendRays(cmdBuf, pc, true);
        else recordLevels(cmdBuf, pc);
    }
    m_camera = view;
    if (m_levelPass) smoothEdges(cmdBuf);
    mark(cmdBuf, "smooth");
    if (pool) {
        m_devFuncs->vkCmdWriteTimestamp(cmdBuf, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, pool, 1);
    }

    // The Qt swapchain is a color attachment. Read the display image directly
    // in a fullscreen triangle and copy just the work count to the fenced slot.
    VkMemoryBarrier ready{};
    ready.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    ready.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    ready.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT;
    m_devFuncs->vkCmdPipelineBarrier(cmdBuf, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
        0, 1, &ready, 0, nullptr, 0, nullptr);
    const auto offset = m_window->currentFrame() * 4 * sizeof(uint32_t);
    VkBufferCopy feedback[] = {{0, offset, 4}, {LightField::glossOffset, offset+4, 4}};
    m_devFuncs->vkCmdCopyBuffer(cmdBuf, m_gaussianBuffer, m_feedbackBuffer, m_field.room ? 1 : 2, feedback);
    if (aa) {
        VkBufferCopy demand{12,offset+8,4};
        m_devFuncs->vkCmdCopyBuffer(cmdBuf,m_lensBuffer,m_feedbackBuffer,1,&demand);
    }
    if (pc.fieldFlags & 262144u) copyShadowCount(cmdBuf, offset + 12);
    ready.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    ready.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    m_devFuncs->vkCmdPipelineBarrier(cmdBuf, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
        0, 1, &ready, 0, nullptr, 0, nullptr);

    // Never wait for global convergence. A barred page, a failed
    // provider or a tight device budget must still allow exploration.
    if (openingWalk || m_openingSurface.isValid()) {
        if (!m_land->showingHome()) {
            if (openingWalk) m_openingSurface.start();
            if (!m_openingSurface.hasExpired(1500)) {
                if (m_frameLog) m_frameLog.count("loading", 1);
                return recordNotice(QCoreApplication::translate("RayWindow", "Growing the landscape."), false);
            }
            qWarning("Revealing saved view while local detail is still loading");
        }
        m_openingSurface.invalidate();
    }
    VkClearValue clear[2]{};
    clear[1].depthStencil = {1.f, 0};
    VkRenderPassBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    begin.renderPass = m_window->defaultRenderPass();
    begin.framebuffer = m_window->currentFramebuffer();
    const auto display = m_window->swapChainImageSize();
    begin.renderArea.extent = {uint32_t(display.width()), uint32_t(display.height())};
    begin.clearValueCount = 2;
    begin.pClearValues = clear;
    m_devFuncs->vkCmdBeginRenderPass(cmdBuf, &begin, VK_SUBPASS_CONTENTS_INLINE);
    presentImage(cmdBuf, begin.renderArea);
    if (m_frameLog) mark(cmdBuf, "present");
    if (m_statsPlate) {
        drawStats(cmdBuf, begin.renderArea.extent.width, begin.renderArea.extent.height);
        if (m_frameLog) mark(cmdBuf, "plate");
    }
    m_devFuncs->vkCmdEndRenderPass(cmdBuf);
}

void RayRenderer::presentImage(VkCommandBuffer cmd, const VkRect2D& area) {
    VkViewport viewport{0, 0, float(area.extent.width), float(area.extent.height), 0, 1};
    m_devFuncs->vkCmdSetViewport(cmd, 0, 1, &viewport);
    m_devFuncs->vkCmdSetScissor(cmd, 0, 1, &area);
    m_devFuncs->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_presentPipeline);
    m_devFuncs->vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
        m_pipelineLayout, 0, 1, &m_descriptorSet, 0, nullptr);
    m_devFuncs->vkCmdDraw(cmd, 3, 1, 0, 0);
}

void RayRenderer::createPresentPipeline() {
    m_presentPipeline = graphicsPipeline(m_window->defaultRenderPass(), m_pipelineLayout, "present_vertex", "present_color", Draws::Window);
}

VkPipeline RayRenderer::graphicsPipeline(VkRenderPass pass, VkPipelineLayout layout, const QString& vertexName, const QString& colorName,
                                         Draws draws, const VkSpecializationInfo* constants) {
    const bool splats = draws != Draws::Window && draws != Draws::OverWindow && draws != Draws::TracedDepth;
    VkPipelineShaderStageCreateInfo stages[2]{};
    for (auto& stage : stages) {
        stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stage.pName = "main";
    }
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = createShaderModule(shaderFile(vertexName + ".spv"));
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = createShaderModule(shaderFile(colorName + ".spv"));
    stages[1].pSpecializationInfo = constants;

    VkPipelineVertexInputStateCreateInfo vertex{};
    vertex.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    VkPipelineInputAssemblyStateCreateInfo assembly{};
    assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    assembly.topology = splats ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo viewport{};
    viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewport.viewportCount = viewport.scissorCount = 1;
    VkDynamicState states[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{};
    dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = states;
    VkPipelineRasterizationStateCreateInfo raster{};
    raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    raster.lineWidth = 1.f;
    VkPipelineMultisampleStateCreateInfo samples{};
    samples.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo depth{};
    depth.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depth.depthTestEnable = draws == Draws::TracedDepth || draws == Draws::SplatsInFront || draws == Draws::Wrong || draws == Draws::Planted;
    depth.depthWriteEnable = draws == Draws::TracedDepth;
    depth.depthCompareOp = draws == Draws::TracedDepth ? VK_COMPARE_OP_ALWAYS : draws == Draws::Wrong ? VK_COMPARE_OP_GREATER : VK_COMPARE_OP_LESS_OR_EQUAL;
    VkPipelineColorBlendAttachmentState attachment{};
    attachment.colorWriteMask = draws == Draws::TracedDepth || draws == Draws::Wrong || draws == Draws::Planted ? 0 : 0xf;
    VkPipelineColorBlendStateCreateInfo blend{};
    blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    if (splats) {
        attachment.blendEnable = VK_TRUE;
        // The shader has multiplied by alpha. Alpha gathers what still passes, see splat_share.glsl.
        attachment.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
        attachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        attachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        attachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    }
    if (draws == Draws::OverWindow) { // the same for the color, and the window stays opaque
        attachment.blendEnable = VK_TRUE;
        attachment.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
        attachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        attachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        attachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    }
    const VkPipelineColorBlendAttachmentState attachments[] = {attachment, attachment};
    blend.attachmentCount = draws == Draws::Window || draws == Draws::OverWindow ? 1 : 2;
    blend.pAttachments = attachments;

    VkGraphicsPipelineCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    info.stageCount = 2;
    info.pStages = stages;
    info.pVertexInputState = &vertex;
    info.pInputAssemblyState = &assembly;
    info.pViewportState = &viewport;
    info.pRasterizationState = &raster;
    info.pMultisampleState = &samples;
    info.pDepthStencilState = &depth;
    info.pColorBlendState = &blend;
    info.pDynamicState = &dynamic;
    info.layout = layout;
    info.renderPass = pass;
    VkPipeline pipeline;
    auto dev = m_window->device();
    auto result = m_devFuncs->vkCreateGraphicsPipelines(dev, m_cacheFile.handle, 1, &info, nullptr, &pipeline);
    for (auto& stage : stages) m_devFuncs->vkDestroyShaderModule(dev, stage.module, nullptr);
    if (result != VK_SUCCESS) qFatal("Failed to create graphics pipeline");
    return pipeline;
}

void RayRenderer::createMaterialBuffer() {
    VkDevice dev = m_window->device();

    const auto& mats = m_materials.materials();
    size_t matSize = std::max(mats.size() * sizeof(Material), sizeof(Material));

    createBuffer(matSize, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                 m_materialBuffer, m_materialBufferMemory);

    if (!mats.empty()) {
        void* data;
        m_devFuncs->vkMapMemory(dev, m_materialBufferMemory, 0, matSize, 0, &data);
        memcpy(data, mats.data(), mats.size() * sizeof(Material));
        m_devFuncs->vkUnmapMemory(dev, m_materialBufferMemory);
    }
}

void RayRenderer::createLightBuffer() {
    VkDevice dev = m_window->device();

    std::vector<Light> lights = m_lights.buildBuffer();
    size_t lightSize = std::max(lights.size() * sizeof(Light), size_t(32));

    createBuffer(lightSize, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                 m_lightBuffer, m_lightBufferMemory);

    if (!lights.empty()) {
        void* data;
        m_devFuncs->vkMapMemory(dev, m_lightBufferMemory, 0, lightSize, 0, &data);
        memcpy(data, lights.data(), lights.size() * sizeof(Light));
        m_devFuncs->vkUnmapMemory(dev, m_lightBufferMemory);
    }
}

bool RayRenderer::moveMesh(int index,float x,float y,float z) {
    if (index<0 || size_t(index)>=m_meshInstances.size()) return false;
    meshMoved(index);
    auto& transform=m_meshInstances[index].xform;
    transform.px=x;
    transform.py=y;
    transform.pz=z;
    if (m_land && size_t(index) < m_land->authored.size()) {
        const auto local = m_land->placement.toScene(m_land->frame.toWorld({x, y, z}));
        auto& saved = m_land->authored[index];
        saved.px = local.x();
        saved.py = local.y();
        saved.pz = local.z();
    }
    m_meshDirty = true;
    m_causticsNeedUpdate = true;
    markCameraMotion();
    return true;
}

void RayRenderer::rotateFirstMeshInstance(float ax, float ay, float az, float degrees) {
    if (m_meshInstances.empty()) return;
    meshMoved(0);
    auto& rec = m_meshInstances.front();
    rec.xform.rotateWorld(ax, ay, az, degrees * 3.14159265f / 180.0f);
    if (m_land && !m_land->authored.empty())
        m_land->authored.front().rotation = m_land->placement.placed(m_land->frame, rec.xform).rotation;
    m_meshDirty = true;
    m_frameIndex = 0;
    m_causticsNeedUpdate = true;
    m_window->requestUpdate();
}

void RayRenderer::createEmissiveLightBuffer() {
    VkDevice dev = m_window->device();

    const auto& emissive = m_lights.emissiveBuffer();
    size_t bufSize = std::max(m_csgScene.roots().size() * sizeof(parametric::EmissiveLight), size_t(32));

    createBuffer(bufSize, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                 m_emissiveLightBuffer, m_emissiveLightBufferMemory);

    if (!emissive.empty()) {
        void* data;
        m_devFuncs->vkMapMemory(dev, m_emissiveLightBufferMemory, 0, bufSize, 0, &data);
        memcpy(data, emissive.data(), emissive.size() * sizeof(parametric::EmissiveLight));
        m_devFuncs->vkUnmapMemory(dev, m_emissiveLightBufferMemory);
    }
}

void RayRenderer::findEmissiveLights() {
    // Scan CSG roots for emissive materials
    // For now, only support single-primitive roots (not CSG combinations)
    const auto& nodes = m_csgScene.nodes();
    const auto& roots = m_csgScene.roots();
    const auto& mats = m_materials.materials();

    m_lights.emissiveLights.clear();

    for (uint32_t rootIdx : roots) {
        const auto& node = nodes[rootIdx];

        // Only support primitive nodes for now
        if (node.type != static_cast<uint32_t>(parametric::CSGNodeType::Primitive)) {
            continue;
        }

        // Check if material is emissive
        if (node.materialId >= mats.size()) continue;
        const auto& mat = mats[node.materialId];

        if (mat.type == static_cast<uint32_t>(parametric::MaterialType::Emissive) &&
            mat.emissive > 0.0f) {
            // Found an emissive primitive
            parametric::EmissiveLight light;
            light.primitiveIndex = node.left;  // For primitive nodes, left = prim index
            light.nodeIndex = rootIdx;
            light.area = m_csgScene.computePrimitiveSurfaceArea(node.left);
            m_lights.emissiveLights.push_back(light);
        }
    }
}

void RayRenderer::createGaussianBuffer() {
    const auto feedbackBytes = raysAsked(QVulkanWindow::MAX_CONCURRENT_FRAME_COUNT);
    createBuffer(feedbackBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                 m_feedbackBuffer, m_feedbackMemory);
    void* mapped = nullptr;
    if (m_devFuncs->vkMapMemory(m_window->device(), m_feedbackMemory, 0, feedbackBytes, 0, &mapped) != VK_SUCCESS)
        qFatal("Cannot map field request counters");
    m_feedback = static_cast<uint32_t*>(mapped);
    memset(m_feedback, 0, feedbackBytes);

    using parametric::MaterialType;
    const auto& materials = m_materials.materials();
    m_field.optics = !m_field.room && !qEnvironmentVariableIsSet("RAY_DISABLE_OPTICS") &&
        (m_physics || std::any_of(materials.begin(), materials.end(), [](const auto& m) {
            return m.type == uint32_t(MaterialType::Glass) || m.type == uint32_t(MaterialType::Metal);
        }));
    createBuffer(m_field.bytes() + (m_field.optics ? LightField::opticalBytes : 0),
                 VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                     VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                 VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, m_gaussianBuffer, m_gaussianBufferMemory);
    m_field.clear = true;
}

void RayRenderer::recordField(VkCommandBuffer cmdBuf, RayPushConstants& pc) {
    // Consume the previous eye pass's requests before shading the next view.
    constexpr auto compute = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    constexpr auto indirect = VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT;
    constexpr auto transfer = VK_PIPELINE_STAGE_TRANSFER_BIT;
    constexpr auto readWrite = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    auto sync = [&](VkPipelineStageFlags from, VkAccessFlags src, VkPipelineStageFlags to, VkAccessFlags dst) {
        VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        barrier.srcAccessMask = src;
        barrier.dstAccessMask = dst;
        m_devFuncs->vkCmdPipelineBarrier(cmdBuf, from, to, 0, 1, &barrier, 0, nullptr, 0, nullptr);
    };
    if (m_field.follow && !m_field.clear) {
        // Reflections and exact glass paths have no such memory. Start them over.
        sync(compute, readWrite, transfer, VK_ACCESS_TRANSFER_WRITE_BIT);
        m_devFuncs->vkCmdFillBuffer(cmdBuf, m_gaussianBuffer, LightField::glossOffset, VK_WHOLE_SIZE, 0);
        sync(transfer, VK_ACCESS_TRANSFER_WRITE_BIT, compute | transfer, readWrite | VK_ACCESS_TRANSFER_WRITE_BIT);
    }
    m_field.follow = false;
    if (m_field.clear) {
        forgetLight();
        sync(compute, readWrite, transfer, VK_ACCESS_TRANSFER_WRITE_BIT);
        m_devFuncs->vkCmdFillBuffer(cmdBuf, m_gaussianBuffer, 0, VK_WHOLE_SIZE, 0);
        sync(transfer, VK_ACCESS_TRANSFER_WRITE_BIT, transfer, VK_ACCESS_TRANSFER_WRITE_BIT);
        m_devFuncs->vkCmdFillBuffer(cmdBuf, m_gaussianBuffer, 4, 8, 1);
        m_field.clear = m_field.relight = false;
    } else if (m_field.relight) {
        // Preserve mirror flux, direct visibility and spatial dependencies.
        sync(compute | transfer, readWrite | VK_ACCESS_TRANSFER_WRITE_BIT, transfer, VK_ACCESS_TRANSFER_WRITE_BIT);
        m_devFuncs->vkCmdFillBuffer(cmdBuf, m_gaussianBuffer, LightField::glassOffset, LightField::glassBytes, 0);
        m_devFuncs->vkCmdFillBuffer(cmdBuf, m_gaussianBuffer, 0, 4, 0);
        m_devFuncs->vkCmdFillBuffer(cmdBuf, m_gaussianBuffer, 12, 20, 0);
        sync(compute, readWrite, compute, readWrite);
    } else {
        sync(compute | transfer, readWrite | VK_ACCESS_TRANSFER_WRITE_BIT, indirect | compute,
             VK_ACCESS_INDIRECT_COMMAND_READ_BIT | readWrite);
        // Movable instances are live geometry. A swinging body must never
        // leave a permanent shadow in the static gallery's radiance cache.
        const auto meshes = pc.numMeshes;
        if (!meshBounce()) pc.numMeshes = 0;
        pc.updateGI = 1;
        m_devFuncs->vkCmdPushConstants(cmdBuf, m_pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
        m_devFuncs->vkCmdDispatchIndirect(cmdBuf, m_gaussianBuffer, 0);
        sync(indirect | compute, VK_ACCESS_INDIRECT_COMMAND_READ_BIT | readWrite, transfer | compute,
             VK_ACCESS_TRANSFER_WRITE_BIT | readWrite);
        m_devFuncs->vkCmdFillBuffer(cmdBuf, m_gaussianBuffer, 0, 4, 0);
        m_devFuncs->vkCmdFillBuffer(cmdBuf, m_gaussianBuffer, 12, 20, 0);
        pc.numMeshes = meshes;
        pc.updateGI = 0;
        m_devFuncs->vkCmdPushConstants(cmdBuf, m_pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
    }
    sync(transfer, VK_ACCESS_TRANSFER_WRITE_BIT, compute, readWrite);
    if (m_memoryPass) recordLightMemory(cmdBuf, pc);

    if (!m_field.room) {
        if ((pc.fieldFlags & 64u) && pc.fieldFrame) {
            // Carry unaffected samples across this edit before consuming
            // the previous frame's requests. No CPU readback or retrace.
            pc.updateGI = 3;
            m_devFuncs->vkCmdPushConstants(cmdBuf, m_pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
            m_devFuncs->vkCmdDispatch(cmdBuf, LightField::glossCapacity / 256, 1, 1);
            sync(compute, readWrite, compute, readWrite);
        }
        // Directional estimates see live meshes and can queue the diffuse
        // patches reached by their reflection rays. Publish before display.
        pc.updateGI = 2;
        const bool ownGloss = m_passPipelines.count(2);
        if (ownGloss) bindPass(cmdBuf, 2);
        m_devFuncs->vkCmdPushConstants(cmdBuf, m_pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
        m_devFuncs->vkCmdDispatch(cmdBuf, LightField::glossBudget / 16, 1, 1);
        if (ownGloss) bindPass(cmdBuf, UINT32_MAX);
        sync(compute, readWrite, transfer | compute, VK_ACCESS_TRANSFER_WRITE_BIT | readWrite);
        m_devFuncs->vkCmdFillBuffer(cmdBuf, m_gaussianBuffer, LightField::glossOffset, LightField::glossCounters, 0);
        if (m_field.optics)
            m_devFuncs->vkCmdFillBuffer(cmdBuf, m_gaussianBuffer, LightField::opticalOffset, 16, 0);
        sync(transfer, VK_ACCESS_TRANSFER_WRITE_BIT, compute, readWrite);
    } else {
        auto dispatch = [&](uint32_t pass, uint32_t x, uint32_t y, uint32_t z) {
            pc.updateGI = pass;
            m_devFuncs->vkCmdPushConstants(cmdBuf, m_pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc),
                                           &pc);
            m_devFuncs->vkCmdDispatch(cmdBuf, x, y, z);
            sync(compute, readWrite, compute, readWrite);
        };
        if (!m_field.frame) dispatch(2, 16, 16, 5); // direct coverage for all walls
        if (m_field.relight) {
            dispatch(5, 16, 16, 5);
            m_field.relight = false;
        }
        if (m_field.frame < 1024 || m_field.glassFrame < 1024) dispatch(3, 16, 16, 2); // mirror + glass photons
        dispatch(4, 64, 1, 1);                       // independent of camera visibility
        if (!m_field.polished) dispatch(6, 2, 1, 1); // fixed quadrature of cached incident light
        ++m_field.glassFrame;
    }
    ++m_field.frame;
    pc.updateGI = 0;
    m_devFuncs->vkCmdPushConstants(cmdBuf, m_pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
}

void RayRenderer::createCSGBuffers() {
    VkDevice dev = m_window->device();

    const auto& prims = m_csgScene.primitives();
    const auto& transforms = m_csgScene.transforms();
    const auto& nodes = m_csgScene.nodes();
    const auto& roots = m_csgScene.roots();
    const auto& bvhNodes = m_csgBVH.nodes;
    const auto& bvhRootIndices = m_csgBVH.rootIndices;

    // Minimum size to avoid empty buffer issues
    size_t primSize = std::max(prims.size() * sizeof(CSGPrimitive), size_t(32));
    size_t transformSize = std::max(transforms.size() * sizeof(CSGTransform), size_t(16));
    size_t nodeSize = std::max(nodes.size() * sizeof(CSGNode), size_t(16));
    size_t rootSize = std::max(bvhRootIndices.size() * sizeof(uint32_t), size_t(4));
    size_t bvhSize = std::max(bvhNodes.size() * sizeof(CSGBVHNode), size_t(32));

    // Create buffers
    createBuffer(primSize, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                 m_csgPrimitiveBuffer, m_csgPrimitiveBufferMemory);

    createBuffer(nodeSize, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                 m_csgNodeBuffer, m_csgNodeBufferMemory);

    createBuffer(rootSize, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                 m_csgRootBuffer, m_csgRootBufferMemory);

    createBuffer(bvhSize, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                 m_csgBVHBuffer, m_csgBVHBufferMemory);

    createBuffer(transformSize, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                 m_csgTransformBuffer, m_csgTransformBufferMemory);

    // Upload data
    void* data;

    if (!prims.empty()) {
        m_devFuncs->vkMapMemory(dev, m_csgPrimitiveBufferMemory, 0, primSize, 0, &data);
        memcpy(data, prims.data(), prims.size() * sizeof(CSGPrimitive));
        m_devFuncs->vkUnmapMemory(dev, m_csgPrimitiveBufferMemory);
    }

    if (!nodes.empty()) {
        m_devFuncs->vkMapMemory(dev, m_csgNodeBufferMemory, 0, nodeSize, 0, &data);
        memcpy(data, nodes.data(), nodes.size() * sizeof(CSGNode));
        m_devFuncs->vkUnmapMemory(dev, m_csgNodeBufferMemory);
    }

    // Nonempty scenes always have a BVH.
    // Note: bvhRootIndices contains indices INTO roots[], not actual node indices
    // We need to dereference: reorderedRoots[i] = roots[bvhRootIndices[i]]
    if (!bvhRootIndices.empty()) {
        std::vector<uint32_t> reorderedRoots(bvhRootIndices.size());
        for (size_t i = 0; i < bvhRootIndices.size(); i++) {
            reorderedRoots[i] = roots[bvhRootIndices[i]];
        }
        m_devFuncs->vkMapMemory(dev, m_csgRootBufferMemory, 0, rootSize, 0, &data);
        memcpy(data, reorderedRoots.data(), reorderedRoots.size() * sizeof(uint32_t));
        m_devFuncs->vkUnmapMemory(dev, m_csgRootBufferMemory);

    }

    if (!bvhNodes.empty()) {
        m_devFuncs->vkMapMemory(dev, m_csgBVHBufferMemory, 0, bvhSize, 0, &data);
        memcpy(data, bvhNodes.data(), bvhNodes.size() * sizeof(CSGBVHNode));
        m_devFuncs->vkUnmapMemory(dev, m_csgBVHBufferMemory);
    }

    if (!transforms.empty()) {
        m_devFuncs->vkMapMemory(dev, m_csgTransformBufferMemory, 0, transformSize, 0, &data);
        memcpy(data, transforms.data(), transforms.size() * sizeof(CSGTransform));
        m_devFuncs->vkUnmapMemory(dev, m_csgTransformBufferMemory);
    }

    printf("Uploaded CSG: %zu primitives (%.1f KB), %zu nodes, %zu roots, %zu BVH nodes\n",
           prims.size(), primSize / 1024.0f, nodes.size(), bvhRootIndices.size(), bvhNodes.size());
}

uint32_t RayRenderer::findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties) {
    VkPhysicalDeviceMemoryProperties memProperties;
    m_window->vulkanInstance()->functions()->vkGetPhysicalDeviceMemoryProperties(
        m_window->physicalDevice(), &memProperties);

    for (uint32_t i = 0; i < memProperties.memoryTypeCount; i++) {
        if ((typeFilter & (1 << i)) &&
            (memProperties.memoryTypes[i].propertyFlags & properties) == properties) {
            return i;
        }
    }
    qFatal("Failed to find suitable memory type");
    return 0;
}

// A buffer in video memory that the CPU can write (resizable BAR). False, with
// nothing created, when the CPU cannot reach most of video memory, when the
// buffer may not live there, or when it does not fit. Without resizable BAR
// only a window of 256 MB is open, and drivers need it themselves.
bool RayRenderer::createDirectBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VkBuffer& buffer, VkDeviceMemory& memory) {
    VkPhysicalDeviceMemoryProperties device;
    m_window->vulkanInstance()->functions()->vkGetPhysicalDeviceMemoryProperties(m_window->physicalDevice(), &device);
    VkDeviceSize largest = 0;
    for (uint32_t i = 0; i < device.memoryHeapCount; ++i)
        if (device.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) largest = std::max(largest, device.memoryHeaps[i].size);

    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = size;
    info.usage = usage;
    if (m_devFuncs->vkCreateBuffer(m_window->device(), &info, nullptr, &buffer) != VK_SUCCESS) return false;
    VkMemoryRequirements needs;
    m_devFuncs->vkGetBufferMemoryRequirements(m_window->device(), buffer, &needs);
    constexpr VkMemoryPropertyFlags direct = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                             VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    for (uint32_t i = 0; i < device.memoryTypeCount; ++i) {
        const auto& type = device.memoryTypes[i];
        if (!(needs.memoryTypeBits & (1u << i)) || (type.propertyFlags & direct) != direct ||
            device.memoryHeaps[type.heapIndex].size < largest / 2) continue;
        VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocation.allocationSize = needs.size;
        allocation.memoryTypeIndex = i;
        if (m_devFuncs->vkAllocateMemory(m_window->device(), &allocation, nullptr, &memory) != VK_SUCCESS) continue;
        if (m_devFuncs->vkBindBufferMemory(m_window->device(), buffer, memory, 0) == VK_SUCCESS) return true;
        m_devFuncs->vkFreeMemory(m_window->device(), memory, nullptr);
    }
    m_devFuncs->vkDestroyBuffer(m_window->device(), buffer, nullptr);
    buffer = VK_NULL_HANDLE;
    memory = VK_NULL_HANDLE;
    return false;
}

void RayRenderer::createBuffer(VkDeviceSize size, VkBufferUsageFlags usage,
                                   VkMemoryPropertyFlags properties,
                                   VkBuffer& buffer, VkDeviceMemory& memory) {
    if (!tryBuffer(size, usage, properties, buffer, memory)) qFatal("Failed to allocate a buffer of %llu MB", size >> 20);
}

// For memory that Ray can do without.
bool RayRenderer::tryBuffer(VkDeviceSize size, VkBufferUsageFlags usage,
                                   VkMemoryPropertyFlags properties,
                                   VkBuffer& buffer, VkDeviceMemory& memory) {
    VkDevice dev = m_window->device();

    VkBufferCreateInfo bufferInfo{};
    bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bufferInfo.size = size;
    bufferInfo.usage = usage;
    bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    if (m_devFuncs->vkCreateBuffer(dev, &bufferInfo, nullptr, &buffer) != VK_SUCCESS) {
        buffer = VK_NULL_HANDLE;
        return false;
    }

    VkMemoryRequirements memRequirements;
    m_devFuncs->vkGetBufferMemoryRequirements(dev, buffer, &memRequirements);

    VkMemoryAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = memRequirements.size;
    allocInfo.memoryTypeIndex = findMemoryType(memRequirements.memoryTypeBits, properties);
    VkMemoryAllocateFlagsInfo flags{};
    if (usage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT) {
        flags.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO;
        flags.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
        allocInfo.pNext = &flags;
    }

    if (m_devFuncs->vkAllocateMemory(dev, &allocInfo, nullptr, &memory) != VK_SUCCESS) {
        m_devFuncs->vkDestroyBuffer(dev, buffer, nullptr);
        buffer = VK_NULL_HANDLE;
        memory = VK_NULL_HANDLE;
        return false;
    }

    m_devFuncs->vkBindBufferMemory(dev, buffer, memory, 0);
    return true;
}

void RayRenderer::createImage(uint32_t width, uint32_t height, VkFormat format,
                                  VkImageUsageFlags usage,
                                  VkImage& image, VkDeviceMemory& memory) {
    VkDevice dev = m_window->device();

    VkImageCreateInfo imageInfo{};
    imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.extent.width = width;
    imageInfo.extent.height = height;
    imageInfo.extent.depth = 1;
    imageInfo.mipLevels = 1;
    imageInfo.arrayLayers = 1;
    imageInfo.format = format;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    imageInfo.usage = usage;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;

    if (m_devFuncs->vkCreateImage(dev, &imageInfo, nullptr, &image) != VK_SUCCESS) {
        qFatal("Failed to create image");
    }

    VkMemoryRequirements memRequirements;
    m_devFuncs->vkGetImageMemoryRequirements(dev, image, &memRequirements);

    VkMemoryAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = memRequirements.size;
    allocInfo.memoryTypeIndex = findMemoryType(memRequirements.memoryTypeBits,
                                                VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

    if (m_devFuncs->vkAllocateMemory(dev, &allocInfo, nullptr, &memory) != VK_SUCCESS) {
        qFatal("Failed to allocate image memory");
    }

    m_devFuncs->vkBindImageMemory(dev, image, memory, 0);
}

VkImageView RayRenderer::createImageView(VkImage image, VkFormat format, VkImageAspectFlags aspect) {
    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = image;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = format;
    viewInfo.subresourceRange.aspectMask = aspect;
    viewInfo.subresourceRange.baseMipLevel = 0;
    viewInfo.subresourceRange.levelCount = 1;
    viewInfo.subresourceRange.baseArrayLayer = 0;
    viewInfo.subresourceRange.layerCount = 1;

    VkImageView imageView;
    if (m_devFuncs->vkCreateImageView(m_window->device(), &viewInfo, nullptr, &imageView) != VK_SUCCESS) {
        qFatal("Failed to create image view");
    }
    return imageView;
}

void RayRenderer::transitionImageLayout(VkCommandBuffer cmdBuf, VkImage image,
                                            VkImageLayout oldLayout, VkImageLayout newLayout,
                                            VkAccessFlags srcAccess, VkAccessFlags dstAccess,
                                            VkPipelineStageFlags srcStage, VkPipelineStageFlags dstStage) {
    VkImageMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.oldLayout = oldLayout;
    barrier.newLayout = newLayout;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    barrier.subresourceRange.baseMipLevel = 0;
    barrier.subresourceRange.levelCount = 1;
    barrier.subresourceRange.baseArrayLayer = 0;
    barrier.subresourceRange.layerCount = 1;
    barrier.srcAccessMask = srcAccess;
    barrier.dstAccessMask = dstAccess;

    m_devFuncs->vkCmdPipelineBarrier(cmdBuf, srcStage, dstStage,
        0, 0, nullptr, 0, nullptr, 1, &barrier);
}

bool RayRenderer::saveScreenshot(const QString& filename, bool fastPng) {
    VkDevice dev = m_window->device();
    uint32_t width = m_renderSize.width();
    uint32_t height = m_renderSize.height();

    // Wait for any in-flight rendering to complete
    m_devFuncs->vkDeviceWaitIdle(dev);

    // Create staging buffer
    const auto dumpPath = qEnvironmentVariable("RAY_FIELD_DUMP");
    const bool ply = filename.endsWith(".ply",Qt::CaseInsensitive);
    const VkDeviceSize pixels = VkDeviceSize(width)*height;
    const VkDeviceSize imageBytes = ply ? 0 : pixels*4;
    const VkDeviceSize hitBytes = ply ? pixels*sizeof(SplatHit) : 0;
    const VkDeviceSize verifySize = m_verifySheets && (m_sheetBands || (!m_physics && m_reversePipeline)) ? 3*48 : 0;
    const VkDeviceSize hitsOffset = imageBytes + (dumpPath.isEmpty() ? 0 : m_field.bytes() + verifySize);
    if (ply && (!m_lensBuffer || !m_window->property("splatExport").toBool())) return false;
    // The ordinary standalone pipeline deliberately omits appearance.
    // Never dispatch it as a fallback when the export shader failed.
    if (ply && !m_exportPass.ready()) return false;
    const bool hasSky = m_lights.sun.intensity >= .001f || m_background.r || m_background.g || m_background.b;
    const uint32_t skyCount = ply && m_bakeViews > 1 && !m_bakeView && !m_splats && !m_field.room && hasSky
        ? std::min(131072u, width*height) : 0;
    const VkDeviceSize skyOffset = hitsOffset + hitBytes;
    const auto photonDump = m_causticsActive && m_causticPasses && !ply
        ? qEnvironmentVariable("RAY_CAUSTIC_DUMP") : QString{};
    const VkDeviceSize photonOffset = skyOffset + 16*skyCount;
    const VkDeviceSize photonBytes = photonDump.isEmpty() ? 0 : CAUSTIC_HASH_SIZE * sizeof(uint32_t);
    const VkDeviceSize bufferSize = photonOffset + photonBytes;
    VkBuffer stagingBuffer;
    VkDeviceMemory stagingMemory;
    createBuffer(bufferSize, VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                 stagingBuffer, stagingMemory);

    // Create a temporary command pool and buffer
    VkCommandPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    poolInfo.queueFamilyIndex = m_window->graphicsQueueFamilyIndex();
    poolInfo.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;

    VkCommandPool cmdPool;
    if (m_devFuncs->vkCreateCommandPool(dev, &poolInfo, nullptr, &cmdPool) != VK_SUCCESS) {
        qWarning("Failed to create command pool for screenshot");
        m_devFuncs->vkDestroyBuffer(dev, stagingBuffer, nullptr);
        m_devFuncs->vkFreeMemory(dev, stagingMemory, nullptr);
        return false;
    }

    VkCommandBufferAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocInfo.commandPool = cmdPool;
    allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocInfo.commandBufferCount = 1;

    VkCommandBuffer cmdBuf;
    if (m_devFuncs->vkAllocateCommandBuffers(dev, &allocInfo, &cmdBuf) != VK_SUCCESS) {
        qWarning("Failed to allocate command buffer for screenshot");
        m_devFuncs->vkDestroyCommandPool(dev, cmdPool, nullptr);
        m_devFuncs->vkDestroyBuffer(dev, stagingBuffer, nullptr);
        m_devFuncs->vkFreeMemory(dev, stagingMemory, nullptr);
        return false;
    }

    // Begin command buffer
    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    m_devFuncs->vkBeginCommandBuffer(cmdBuf, &beginInfo);

    if (!ply) {
        transitionImageLayout(cmdBuf, m_storageImage,
                              std::exchange(m_needsImageTransition, false) ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                              VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                              VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        VkBufferImageCopy region{};
        region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        region.imageSubresource.layerCount = 1;
        region.imageExtent = {width, height, 1};
        m_devFuncs->vkCmdCopyImageToBuffer(cmdBuf, m_storageImage,
                                            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, stagingBuffer, 1, &region);
        transitionImageLayout(cmdBuf, m_storageImage,
                              VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL,
                              VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                              VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
    }

    if (!dumpPath.isEmpty() || ply || photonBytes) {
        VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        m_devFuncs->vkCmdPipelineBarrier(cmdBuf, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &barrier, 0, nullptr, 0, nullptr);
    }
    if (photonBytes) {
        VkBufferCopy cells{40 * sizeof(uint32_t), photonOffset, photonBytes};
        m_devFuncs->vkCmdCopyBuffer(cmdBuf, m_causticHashBuffer, stagingBuffer, 1, &cells);
    }
    if (!dumpPath.isEmpty()) {
        VkBufferCopy copy{0, imageBytes, m_field.bytes()};
        m_devFuncs->vkCmdCopyBuffer(cmdBuf, m_gaussianBuffer, stagingBuffer, 1, &copy);
        if (verifySize) {
            VkBufferCopy counters{m_sheetBytes, imageBytes + m_field.bytes(), verifySize};
            m_devFuncs->vkCmdCopyBuffer(cmdBuf, m_causticSheetBuffer, stagingBuffer, 1, &counters);
        }
    }

    if (ply) {
        VkBufferCopy hits{20, hitsOffset, hitBytes};
        m_devFuncs->vkCmdCopyBuffer(cmdBuf, m_lensBuffer, stagingBuffer, 1, &hits);
    }
    // Reuse the primary scratch plane after its readback.
    if (skyCount) {
        VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        barrier.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        m_devFuncs->vkCmdPipelineBarrier(cmdBuf, VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &barrier, 0, nullptr, 0, nullptr);
        RayPushConstants pc{};
        pc.updateGI = 12;
        pc.width = skyCount;
        pc.sunAngularRadius = qDegreesToRadians(m_lights.sunAngularRadius());
        pc.bgR = m_background.r;
        pc.bgG = m_background.g;
        pc.bgB = m_background.b;
        m_devFuncs->vkCmdBindPipeline(cmdBuf, VK_PIPELINE_BIND_POINT_COMPUTE, m_computePipeline);
        m_devFuncs->vkCmdBindDescriptorSets(cmdBuf, VK_PIPELINE_BIND_POINT_COMPUTE,
            m_pipelineLayout, 0, 1, &m_descriptorSet, 0, nullptr);
        m_devFuncs->vkCmdPushConstants(cmdBuf, m_pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
        m_devFuncs->vkCmdDispatch(cmdBuf, (skyCount+255)/256, 1, 1);
        barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        m_devFuncs->vkCmdPipelineBarrier(cmdBuf, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &barrier, 0, nullptr, 0, nullptr);
        VkBufferCopy sky{20, skyOffset, 16*skyCount};
        m_devFuncs->vkCmdCopyBuffer(cmdBuf, m_lensBuffer, stagingBuffer, 1, &sky);
    }

    // End and submit command buffer
    m_devFuncs->vkEndCommandBuffer(cmdBuf);

    VkSubmitInfo submitInfo{};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &cmdBuf;

    VkQueue queue = m_window->graphicsQueue();
    m_devFuncs->vkQueueSubmit(queue, 1, &submitInfo, VK_NULL_HANDLE);
    m_devFuncs->vkQueueWaitIdle(queue);

    // Map and read
    void* data;
    m_devFuncs->vkMapMemory(dev, stagingMemory, 0, bufferSize, 0, &data);

    // Create QImage - storage image is RGBA8
    QImage image;
    if (!ply) {
        image = QImage(width, height, QImage::Format_RGBA8888);
        memcpy(image.bits(), data, imageBytes);
    }
    if (photonBytes) {
        QFile file(photonDump);
        if (!file.open(QIODevice::WriteOnly) ||
            file.write(static_cast<const char*>(data) + photonOffset, photonBytes) != qint64(photonBytes))
            qWarning("Failed to save caustic cells");
    }
    if (!dumpPath.isEmpty()) {
        if (m_field.optics) {
            auto stats = reinterpret_cast<const uint32_t*>(static_cast<const char*>(data) + imageBytes + LightField::opticalOffset);
            printf("Optical paths: %u exact, %u Gaussian, %u traced, %u published\n",
                   stats[1], stats[2], stats[3], std::min<uint32_t>(stats[0], LightField::opticalBudget));
        }
        if (verifySize) {
            auto counters = reinterpret_cast<const uint32_t*>(static_cast<const char*>(data) + imageBytes + m_field.bytes());
            if (!m_physics) {
                printf("Solar verification: %u interior hits, %u guided, %u with no corner hits\n",
                       counters[3], counters[15], counters[27]);
            } else {
                printf("Photon verification: %u reused, %u mismatches\n", counters[7], counters[11]);
                printf("Reverse verification: %u candidates, %u guided, %u reused, %u mismatches, %u multi-object\n",
                       counters[3], counters[15], counters[19], counters[23], counters[27]);
            }
        }
        QFile dump(dumpPath);
        if (!dump.open(QIODevice::WriteOnly) ||
            dump.write(static_cast<const char*>(data) + imageBytes, m_field.bytes()) != qint64(m_field.bytes()))
            qWarning("Failed to save light field dump");
    }

    // Visibility has been consumed before the first probe batch. Reuse
    // that region of both buffers without touching the AA history plane.
    auto trace = [&](uint32_t count, uint32_t pass) {
        const VkDeviceSize bytes = VkDeviceSize(count) * sizeof(SplatProbe);
        if (bytes > hitBytes || m_devFuncs->vkResetCommandPool(dev,cmdPool,0) != VK_SUCCESS ||
            m_devFuncs->vkBeginCommandBuffer(cmdBuf,&beginInfo) != VK_SUCCESS) return false;
        VkBufferCopy upload{hitsOffset,20,bytes};
        m_devFuncs->vkCmdCopyBuffer(cmdBuf,stagingBuffer,m_lensBuffer,1,&upload);
        VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT;
        barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        m_devFuncs->vkCmdPipelineBarrier(cmdBuf,VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,1,&barrier,0,nullptr,0,nullptr);
        auto pc = m_bakePC;
        pc.updateGI = pass;
        pc.sliceIndex = count;
        bindPass(cmdBuf, pass);
        m_devFuncs->vkCmdBindDescriptorSets(cmdBuf,VK_PIPELINE_BIND_POINT_COMPUTE,
            m_pipelineLayout,0,1,&m_descriptorSet,0,nullptr);
        m_devFuncs->vkCmdPushConstants(cmdBuf,m_pipelineLayout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(pc),&pc);
        m_devFuncs->vkCmdDispatch(cmdBuf,(count+255)/256,1,1);
        barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
        m_devFuncs->vkCmdPipelineBarrier(cmdBuf,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT,0,1,&barrier,0,nullptr,0,nullptr);
        VkBufferCopy readback{20,hitsOffset,bytes};
        m_devFuncs->vkCmdCopyBuffer(cmdBuf,m_lensBuffer,stagingBuffer,1,&readback);
        return m_devFuncs->vkEndCommandBuffer(cmdBuf) == VK_SUCCESS &&
               m_devFuncs->vkQueueSubmit(queue,1,&submitInfo,VK_NULL_HANDLE) == VK_SUCCESS &&
               m_devFuncs->vkQueueWaitIdle(queue) == VK_SUCCESS;
    };
    // Refine the diffuse field at the uploaded points without a camera:
    // alternate between queueing patches and measuring them.
    auto settle = [&](uint32_t count, uint32_t rounds) {
        const VkDeviceSize bytes = VkDeviceSize(count) * sizeof(SplatProbe);
        if (bytes > hitBytes || m_field.room) return false;
        constexpr auto compute = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
        constexpr auto transfer = VK_PIPELINE_STAGE_TRANSFER_BIT;
        constexpr auto everything = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
        auto sync = [&] {
            VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, everything, everything};
            constexpr auto stages = compute | transfer | VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT;
            m_devFuncs->vkCmdPipelineBarrier(cmdBuf,stages,stages,0,1,&barrier,0,nullptr,0,nullptr);
        };
        for (uint32_t done=0; done<rounds;) {
            if (m_devFuncs->vkResetCommandPool(dev,cmdPool,0) != VK_SUCCESS ||
                m_devFuncs->vkBeginCommandBuffer(cmdBuf,&beginInfo) != VK_SUCCESS) return false;
            if (!done) {
                VkBufferCopy upload{hitsOffset,20,bytes};
                m_devFuncs->vkCmdCopyBuffer(cmdBuf,stagingBuffer,m_lensBuffer,1,&upload);
            }
            m_devFuncs->vkCmdBindPipeline(cmdBuf,VK_PIPELINE_BIND_POINT_COMPUTE,m_computePipeline);
            m_devFuncs->vkCmdBindDescriptorSets(cmdBuf,VK_PIPELINE_BIND_POINT_COMPUTE,
                m_pipelineLayout,0,1,&m_descriptorSet,0,nullptr);
            for (uint32_t i=0; i<16 && done<rounds; ++i, ++done) {
                auto pc = m_bakePC;
                pc.fieldFrame = ++m_field.frame;
                pc.sliceIndex = count;
                pc.sliceCount = 1;
                pc.updateGI = 14;
                // Clear the queue, fill it, then measure what it holds.
                m_devFuncs->vkCmdFillBuffer(cmdBuf,m_gaussianBuffer,0,4,0);
                m_devFuncs->vkCmdFillBuffer(cmdBuf,m_gaussianBuffer,12,20,0);
                sync();
                m_devFuncs->vkCmdPushConstants(cmdBuf,m_pipelineLayout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(pc),&pc);
                m_devFuncs->vkCmdDispatch(cmdBuf,(count+255)/256,1,1);
                sync();
                if (!meshBounce()) pc.numMeshes = 0; // as in recordField, movable meshes stay out
                pc.updateGI = 1;
                m_devFuncs->vkCmdPushConstants(cmdBuf,m_pipelineLayout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(pc),&pc);
                m_devFuncs->vkCmdDispatchIndirect(cmdBuf,m_gaussianBuffer,0);
                sync();
            }
            m_devFuncs->vkCmdFillBuffer(cmdBuf,m_gaussianBuffer,0,4,0);
            m_devFuncs->vkCmdFillBuffer(cmdBuf,m_gaussianBuffer,12,20,0);
            sync();
            if (m_devFuncs->vkEndCommandBuffer(cmdBuf) != VK_SUCCESS ||
                m_devFuncs->vkQueueSubmit(queue,1,&submitInfo,VK_NULL_HANDLE) != VK_SUCCESS ||
                m_devFuncs->vkQueueWaitIdle(queue) != VK_SUCCESS) return false;
        }
        return true;
    };
    const bool exported = ply && exportSplats(filename, QSize(width,height),
        static_cast<char*>(data)+hitsOffset, skyCount, settle, trace);
    m_devFuncs->vkUnmapMemory(dev, stagingMemory);

    // Cleanup
    m_devFuncs->vkDestroyCommandPool(dev, cmdPool, nullptr);
    m_devFuncs->vkDestroyBuffer(dev, stagingBuffer, nullptr);
    m_devFuncs->vkFreeMemory(dev, stagingMemory, nullptr);

    if (ply) return exported;
    // The alpha of the picture may tell which shader drew a block. A file is opaque.
    image = image.convertToFormat(QImage::Format_RGB888);
    // The camera may have moved on since the frame in the picture.
    image.setText("RecordedFrame", QString::number(m_totalFrames));
    if (m_recordedPlace) image.setText("Place", QString::fromStdString(m_recordedPlace->text()));
    if (m_outdated) image.setText("Outdated", "A command has come since this frame.");
    // Whoever waits for the file must not find half of it.
    QSaveFile file(filename);
    file.setDirectWriteFallback(true); // where only the file itself may be written
    // Live observations wait on this thread. Qt maps high PNG quality
    // to fast lossless compression. Leave other codecs and exports alone.
    const auto format = QFileInfo(filename).suffix().toLatin1();
    const int quality = fastPng && format.toLower() == "png" ? 89 : -1;
    if (!file.open(QIODevice::WriteOnly)) return false;
    if (format.toLower() != "png") return image.save(&file, format, quality) && file.commit();
    QJsonObject info{{"pixels", view_resolution::pair(image.size())}, {"scale", displayScale()},
                     {"frame", qint64(m_totalFrames)}, {"rayVersion", QCoreApplication::applicationVersion()}};
    if (m_recordedPlace) info["address"] = image.text("Place");
    if (m_outdated) info["outdated"] = true;
    if (m_submitted && m_submitted->frame == m_totalFrames) {
        const auto& v = *m_submitted;
        info["focalLengthMm"] = 24. / v.camera.filmScale;
        info["exposureStops"] = v.exposure;
        info["aperture"] = v.aperture;
        info["focusDistance"] = v.focus;
        if (!m_recordedPlace) {
            const auto xyz = [](QVector3D p) { return QJsonArray{p.x(),p.y(),p.z()}; };
            info["position"] = xyz(v.camera.position());
            info["forward"] = xyz(v.camera.forward());
        }
    }
    return screenshot::write(file, image, quality, info) && file.commit();
}

// RayWindow implementation

// Qt owns this object and its logical device. A scene owns its renderer.
class RayWindow::Surface final : public QVulkanWindowRenderer {
public:
    explicit Surface(RayWindow& window) : window(window), scene(window.makeRenderer()) {}
    void initResources() override {
        if (window.m_scene) scene = window.makeRenderer(); // device loss during a switch
        scene->initResources();
    }
    void initSwapChainResources() override { scene->initSwapChainResources(); }
    void releaseSwapChainResources() override { scene->releaseSwapChainResources(); }
    void releaseResources() override { scene->releaseResources(); }
    void startNextFrame() override {
        if (window.m_scene) {
            window.holdPointer(false);
            window.m_wantsPointer = false;
            window.m_walkKeys.clear();
            window.m_lastSpace = 0;
            window.drag = Drag::None;
            auto next = window.makeRenderer();
            scene->retireFor(*next);
            scene = std::move(next);
            scene->initResources();
            scene->initSwapChainResources();
        }
        scene->startNextFrame();
    }
private:
    RayWindow& window;
    std::unique_ptr<RayRenderer> scene;
};

bool RayWindow::canReplaceScene(bool withView) const {
    if (!isExposed() || !isValid() || !showingScene() || m_renderer->exporting() ||
        qEnvironmentVariable("RAY_RETAIN_DEVICE") == "0" || qEnvironmentVariableIsSet("RAY_TEST_HIDE")) return false;
    // Session control runs on Qt's GUI thread. No more commands will be
    // submitted by the old renderer after the next scene has been queued.
    return m_renderer->drainForReplacement(withView);
}

QVulkanWindowRenderer* RayWindow::createRenderer() {
    return new Surface(*this);
}

std::unique_ptr<RayRenderer> RayWindow::makeRenderer() {
    auto renderer = std::make_unique<RayRenderer>(this, m_scenePath, std::move(m_scene));
    m_renderer = renderer.get();
    m_renderer->configureFrames(m_budgetMs, !m_screenshotFilename.isEmpty(), m_screenshotWaitFrames);
    if (m_countFrames) m_renderer->countFrames();
    if (m_showStats) m_renderer->showStats(true);
    m_renderer->setAutoSpin(m_spinOnStart);
    m_renderer->setOrbitSpeed(m_orbitOnStart ? 20.f : 0.f);
    m_renderer->setFixedCausticGrid(m_causticGrid);
    m_renderer->setInitialDispersion(m_initialDispersion);
    m_renderer->setInitialExposure(m_exposure, m_eyeAdapts, m_centered);
    m_renderer->setMappingRequest(m_mapping);
    m_renderer->setOptics(m_optics);
    m_renderer->setWindscreen(m_windscreen);
    return renderer;
}

bool RayWindow::pointerRay(QPointF point, bool pick) {
    auto* world = m_renderer->physics();
    if (!world || height() <= 0)
        return false;
    const auto& cam = m_renderer->camera();
    float x, y, z;
    cam.getPosition(x, y, z);
    // Match the vertical field of view and Y flip in ray.comp.
    auto dir = cam.forward() + (cam.filmScale / height()) * ((point.x() - width() * .5) * cam.right() +
                                                   (height() * .5 - point.y()) * cam.up());
    PhysicsWorld::Vec origin{x, y, z}, direction{dir.x(), dir.y(), dir.z()};
    if (pick)
        return world->pick(origin, direction);
    world->drag(origin, direction);
    return true;
}

void RayWindow::mousePressEvent(QMouseEvent* event) {
    if (!m_renderer || drag != Drag::None)
        return;
    if (walking()) {
        m_renderer->finishGesture();
        m_gesture.cancel();
        if (m_holding && event->buttons() == Qt::RightButton && m_gesture.controls.button != Qt::RightButton) {
            m_dragPivot = m_renderer->orbitPivot();
            return;
        }
        if (event->buttons() != m_gesture.controls.button) return;
        m_pressAt = event->position();
        if (!m_renderer->pickGuide(m_pressAt, !m_holding)) m_gesture.begin();
        return;
    }
    m_lastMousePos = event->position();
    if (event->button() == Qt::MiddleButton) {
        drag = event->modifiers().testFlag(Qt::ShiftModifier) ? Drag::Pan : Drag::Orbit;
    } else if (event->button() == Qt::RightButton) {
        drag = Drag::Ground;
    } else if (event->button() == Qt::LeftButton) {
        // An object turns in the hand. On a land one stands, and looks around.
        drag = pointerRay(m_lastMousePos, true) ? Drag::Grab : m_renderer->here().land ? Drag::Look : Drag::Orbit;
        requestUpdate();
    }
}

void RayWindow::mouseReleaseEvent(QMouseEvent* event) {
    if (walking()) m_renderer->finishGesture();
    if (event->button() == Qt::RightButton) m_dragPivot.reset();
    // A target consumes the press, a drag cancels it and a completed hold
    // has already switched modes. A short miss resumes with the same pivot.
    if (!m_holding && walking() && m_gesture.timer.isActive() &&
        event->button() == m_gesture.controls.button && event->buttons() == Qt::NoButton)
        resumeLook();
    m_gesture.cancel();
    if (event->buttons() != Qt::NoButton)
        return;
    if (m_renderer && m_renderer->physics())
        m_renderer->physics()->release();
    drag = Drag::None;
}

// A hidden window draws nothing. QWindow delivers requestUpdate() to it all the
// same, and QVulkanWindow then draws and presents. On Wayland that attaches a
// buffer to a surface that has lost its role. When the window shows again, the
// surface gets an xdg_surface, which must not have a buffer before its first
// configure event, and the compositor ends the connection. Once the window is
// exposed, QVulkanWindow asks for the next frame itself.
bool RayWindow::event(QEvent* event) {
    if (event->type() == QEvent::UpdateRequest && !isVisible()) return true;
    if (event->type() == QEvent::Hide || event->type() == QEvent::UngrabMouse) {
        m_gesture.cancel();
        m_dragPivot.reset();
        if (m_renderer) m_renderer->clearPointer();
    }
    return QVulkanWindow::event(event);
}

void RayWindow::focusOutEvent(QFocusEvent* event) {
    QVulkanWindow::focusOutEvent(event);
    // An embedded Vulkan window can lose native focus to its own input
    // widget on the first press. The widget still owns the keys and drag.
    if (m_shell && m_shell->isActiveWindow() && m_shell->hasFocus()) return;
    m_keyboard = false;
    if (m_renderer && m_renderer->physics())
        m_renderer->physics()->release();
    drag = Drag::None;
    if (walking()) {
        m_walkKeys.clear();
        m_renderer->setWalkInput({});
        m_renderer->setRoll(0);
        holdPointer(false);
    }
}

void RayWindow::focusInEvent(QFocusEvent* event) {
    m_keyboard = true;
    if (walking() && m_wantsPointer) holdPointer(true);
    QVulkanWindow::focusInEvent(event);
}

void RayWindow::mouseMoveEvent(QMouseEvent* event) {
    if (walking()) return walkMouse(event);
    if (!m_renderer || drag == Drag::None)
        return;
    QPointF delta = event->position() - m_lastMousePos;
    m_lastMousePos = event->position();
    auto& cam = m_renderer->camera();
    if (drag == Drag::Grab) {
        pointerRay(m_lastMousePos, false);
        requestUpdate();
        return;
    }
    m_renderer->cancelJourney();
    if (drag == Drag::Look)
        cam.look(-delta.x() * .0025f, delta.y() * .0025f); // as while walking
    if (drag == Drag::Orbit)
        cam.rotate(-delta.x() * .005f, -delta.y() * .005f);
    if (drag == Drag::Pan)
        cam.screenPan(delta.x(), delta.y(), std::max(1, height()));
    if (drag == Drag::Ground)
        cam.pan(delta.x(), delta.y(), event->modifiers().testFlag(Qt::ControlModifier));
    m_renderer->markCameraMotion();
}

void RayWindow::wheelEvent(QWheelEvent* event) {
    if (m_renderer) {
        float delta = event->angleDelta().y() / 120.0f;
        if (walking()) return m_renderer->changePace(delta);
        m_renderer->cancelJourney();
        m_renderer->zoom(delta);
        m_renderer->markCameraMotion();
    }
}

std::optional<parametric::SceneData::Viewpoint> RayWindow::takeLaunchView() {
    return std::exchange(m_launchView, {});
}

void RayRenderer::applyViewpoint(const parametric::SceneData::Viewpoint& view) {
    applyCamera(view.camera);
    m_camera.filmScale = 24.f / view.focalLength;
}

bool RayRenderer::viewpoint(const std::string& name) {
    if (name == "home") {
        cancelJourney();
        m_camera = m_initialCamera;
        if (m_land) m_land->cameraFromStart();
    } else {
        auto it = m_viewpoints.find(name);
        if (it == m_viewpoints.end()) return false;
        cancelJourney();
        applyViewpoint(it->second);
    }
    clearPointer();
    jumped();
    markCameraMotion();
    return true;
}

QString RayRenderer::exposureWords() const {
    if (!m_worldTree || m_lights.haze() <= 0) return {};
    return QString("The exposure is %1, %2 stops.").arg(!m_eyeAdapts ? "fixed" : m_centered ? "camera" : "eye").arg(m_exposure);
}

bool RayRenderer::setExposure(float stops, bool adapts, bool centered) {
    if (!m_worldTree || m_lights.haze() <= 0) return false;
    // Automatic exposure reads its own picture, and a white one tells it little.
    m_exposure = std::clamp(stops, -10.f, adapts ? 4.f : 16.f), m_eyeAdapts = adapts, m_centered = centered, m_exposureChanged = true;
    settleLevels();
    markCameraMotion();
    emit static_cast<RayWindow*>(m_window)->exposureChanged(m_exposure, m_eyeAdapts, m_centered);
    return true;
}

// What there is, for the keys and commands that apply.
commands::Here RayRenderer::here() const {
    commands::Here h;
    h.exporting = exporting(), h.walking = m_walking, h.viewpoints = !m_viewpoints.empty();
    h.land = bool(m_land), h.planet = m_land && m_land->planet, h.landscape = m_worldTree && m_lights.haze() > 0, h.levels = bool(m_worldTree) && !m_splatPass;
    h.room = m_field.room, h.physics = bool(m_physics), h.tracks = hasTracks();
    h.lampMemory = m_memoryPass || canRememberLight();
    h.capture = bool(m_splatPass), h.surface = m_splatPass && m_splats->surface, h.addedCaustics = m_causticsActive;
    const auto add = [&](const QString& key, const QString& what) {
        static const QStringList walk{"W", "A", "S", "D", "Space"};
        if (!m_walking || !walk.contains(key)) h.own.push_back({key, what});
    };
    for (const auto& [name, preset] : m_viewpoints) add(QString(QChar(preset.key)).toUpper(), QString::fromStdString(name));
    if (m_physics)
        for (const auto& hook : m_physics->scene().hooks) {
            if (hook.event != "key") continue;
            const auto key = hook.key == "space" ? QString("Space") : QString::fromStdString(hook.key).toUpper();
            if (commands::pressed(QKeySequence(key), h)) continue; // Ray's own comes first
            QStringList what;
            for (const auto& c : hook.commands) what.append(QString::fromStdString(c.name.empty() ? c.op : c.op + " " + c.name));
            add(key, what.join(", "));
        }
    return h;
}

// The arguments with which a command would change nothing.
QJsonArray RayRenderer::setting(const QString& command) const {
    if (command == "walk") return {m_walking};
    if (command == "superhero") return {s_superhero};
    if (command == "exposure") return {m_exposure, m_eyeAdapts};
    if (command == "stats") return {statsShown()};
    if (command == "shadow-cache") return {m_cacheShadows};
    if (command == "light-memory") return {bool(m_memoryPass)};
    if (command == "show-splats") return {m_showSplats};
    if (command == "splat-geometry" || command == "splat-caustics") return {splatOverlay(command == "splat-geometry")};
    if (command == "field-coverage") return {m_field.coverage};
    if (command == "indirect-light") return {m_field.bounce};
    if (command == "room-caustics") return {m_field.flux};
    if (command == "room-polish") return {m_field.polished};
    if (command == "room-shift") return {m_field.shifted};
    return {};
}

// Views of the light field, one at a time, and the parts of the projection room.
bool RayRenderer::fieldCommand(const QString& name, bool on) {
    if (name.startsWith("room-") && !m_field.room) return false;
    if (name == "clear-field") {
        m_field.clear = true;
    } else if (name == "room-polish") {
        m_field.polished = on;
    } else if (name == "room-shift") {
        m_field.relight |= m_field.shifted != on;
        m_field.shifted = on;
    } else {
        auto& view = name == "field-coverage" ? m_field.coverage : name == "indirect-light" ? m_field.bounce : m_field.flux;
        if (on) m_field.coverage = m_field.bounce = m_field.flux = false;
        view = on;
    }
    markCameraMotion();
    return true;
}

bool RayRenderer::fieldKey(QKeyCombination key) {
    const auto& run = static_cast<RayWindow*>(m_window)->command;
    if (!run) return false;
    const auto now = here();
    for (const auto& [name, preset] : m_viewpoints)
        if (commands::meansPlain(key, Qt::Key(Qt::Key_A + preset.key - 'a'), now)) return run({"viewpoint", QString::fromStdString(name)});
    const auto press = commands::pressedInView(key, now);
    if (!press) return false;
    const auto args = commands::pressArguments(press, setting(press.command->name));
    return !args.isEmpty() && run(args);
}

void RayWindow::keyReleaseEvent(QKeyEvent* event) {
    if (!walking() || !walkKey(event, false)) event->ignore();
}

void RayWindow::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape) m_gesture.cancel();
    if (event->key() == Qt::Key_Escape && (event->isAutoRepeat() || (m_renderer && m_renderer->cancelJourney()))) return;
    if (walking() && walkKey(event, true)) return;
    if (event->key() == Qt::Key_Escape && walking()) { // also with Shift held to run
        m_wantsPointer = false;
        holdPointer(false);
        return;
    }
    if (m_renderer && !event->isAutoRepeat() && m_renderer->fieldKey(event->keyCombination())) return;
    if (event->key() == Qt::Key_Escape) {
        if (parent()) emit closeRequested();
        else close();
    } else if (m_renderer && m_renderer->physicsKey(event)) {
        return;
    } else {
        event->ignore();
    }
}

void RayWindow::checkScreenshotReady() {
    if (m_screenshotFilename.isEmpty() || !m_renderer) {
        return;
    }

    // Motion restarts the idle timer. Captures count all displayed frames.
    uint32_t framesDone = m_renderer->captureProgress();
    if (framesDone >= m_screenshotWaitFrames) {
        printf("Frames: %u, GPU %.1f ms/frame average, caustic grid %ux%u, caustic history %.1f passes\n", m_renderer->totalFrames(),
               m_renderer->averageGpuFrameMs(), m_renderer->causticPhotonGrid(), m_renderer->causticPhotonGrid(), double(m_renderer->causticPasses()));
        // Take screenshot
        if (m_renderer->saveScreenshot(m_screenshotFilename)) {
            if (m_renderer->nextBakeView()) {
                QTimer::singleShot(16,this,&RayWindow::checkScreenshotReady);
                return;
            }
            QString absPath = QFileInfo(m_screenshotFilename).absoluteFilePath();
            printf("Saved screenshot: %s\n", qPrintable(absPath));
        } else {
            fprintf(stderr, "Failed to save %s\n",qPrintable(m_screenshotFilename));
            if(property("splatExport").toBool()) QCoreApplication::exit(1);
        }

        // Clear to prevent retaking
        m_renderer->finishCapture();
        m_screenshotFilename.clear();

        if (m_screenshotExitAfter) {
            // Close window properly to trigger Vulkan cleanup
            close();
        }
    } else {
        // Check again after next frame
        QTimer::singleShot(16, this, &RayWindow::checkScreenshotReady);
    }
}

void RayRenderer::resetPhysicsCamera() {
    m_camera.circle({0, -.16f, 0}, m_physics->scene().view == "close" ? 5.9f : 8.7f, 0, .12f);
    m_camera.filmScale = 24.f / m_render.focalLength;
}

void RayRenderer::initPhysics(const parametric::PhysicsScene& scene) {
    m_physics = std::make_unique<PhysicsWorld>(scene);
    m_autoSpin = false;
    resetPhysicsCamera();
    for (const auto& [name, mesh] : m_physics->meshes())
        m_bodyMeshes[name] = appendLocalMesh(mesh);
    if (scene.surface && scene.surfacePhotons)
        m_surfaceMesh = appendLocalMesh(*scene.surface);
    if (!m_materials.contains("glass"))
        m_materials.add("glass", {.98f, .99f, 1, 2, 0, 0, 1.46f, 0});
    if (!m_materials.contains("steel"))
        m_materials.add("steel", {.78f, .8f, .82f, 1, .08f, 0, 1, 0});
    if (!m_materials.contains("gold"))
        m_materials.add("gold", {1, .72f, .24f, 1, .08f, 0, 1, 0});
    if (!m_materials.contains("copper"))
        m_materials.add("copper", {.95f, .49f, .32f, 1, .08f, 0, 1, 0});
    m_render.caustics = m_render.caustics && scene.caustics;
    if (!scene.source.empty()) return;
    const uint32_t pattern = scene.pattern == "grid" ? 4 : scene.pattern == "stripes" ? 5 : 3;
    m_lights.pointLights.push_back({float(scene.lightX), float(scene.lightY), float(scene.lightZ), pattern, 1, .96f, .89f, float(scene.intensity)});
}

bool RayRenderer::physicsCommand(const QJsonArray& args) {
    auto op = args[0].toString().toStdString();
    bool ok;
    if (op == "select")
        ok = m_physics->select(args[1].toInt());
    else if (op == "impulse")
        ok = m_physics->impulse(args[1].toInt(), args[2].toDouble(), args[3].toDouble(), args[4].toDouble());
    else if (op == "move")
        ok = m_physics->move(args[1].toInt(), args[2].toDouble(), args[3].toDouble(), args[4].toDouble());
    else
        ok = m_physics->command(op, args.size() > 1 ? args[1].toString().toStdString() : "");
    if (ok && (op == "restart" || op == "reset")) m_trackTime = 0, jumped();
    if (op == "reset")
        resetPhysicsCamera();
    if (ok)
        m_window->requestUpdate();
    return ok;
}

bool RayRenderer::physicsKey(QKeyEvent* event) {
    if (!m_physics || event->modifiers() != Qt::NoModifier) return false;
    auto key = event->key()==Qt::Key_Space ? "space" : event->text().toLower().toStdString();
    if (event->isAutoRepeat() || !m_physics->key(key)) return false;
    m_window->requestUpdate();
    return true;
}
