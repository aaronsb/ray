#include "ray_renderer.h"
#include "../../parametric/scene/scene_loader.h"
#include <QFile>
#include <QFileInfo>
#include <QVulkanFunctions>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QKeyEvent>
#include <QCoreApplication>
#include <QImage>
#include <QTimer>
#include <algorithm>
#include <cstring>

// Feature flag for GPU caustics (area-ratio method with caustic map)
// Based on Evan Wallace's technique adapted for compute shader
#define FEATURE_GPU_CAUSTICS 1

RayRenderer::RayRenderer(QVulkanWindow* window,
                               const QString& scenePath, std::unique_ptr<parametric::SceneData> scene)
    : m_window(window), m_scene(std::move(scene)), m_scenePath(scenePath)
{
}

void RayRenderer::initResources() {
    m_devFuncs = m_window->vulkanInstance()->deviceFunctions(m_window->device());

    // Scene preparation consumes the input data once. Qt can initialize
    // a fresh Vulkan device after releaseResources, even for the same scene.
    m_frameTimer.start();
    m_lastFrameTime = 0;
    if (!m_scenePrepared && m_scene) {
        auto& sceneData = *m_scene;
        m_field.room = LightField::supportsRoom(sceneData);
        m_field.bounce = qEnvironmentVariableIsSet("RAY_FIELD_BOUNCE");
        printf("Light field: %s\n", m_field.room ? "room projection" : "world-space surfaces");
        printf("Loaded scene from %s\n", qPrintable(m_scenePath));

        // Build instances BEFORE moving materials (buildInstances uses materials.find)
        m_instances = sceneData.buildInstances();
        // OBJ instances resolve their material names here too, before the library moves
        auto objInstances = sceneData.buildObjInstances();

        // Transfer data to renderer members
        m_csgScene = std::move(sceneData.csg);
        m_materials = std::move(sceneData.materials);
        m_lights = std::move(sceneData.lights);
        m_floor = sceneData.floor;
        m_background = sceneData.background;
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
            m_patchGroup.build(patches);
            printf("  Patches:    %zu groups, %zu total patches\n",
                   sceneData.patchGroups.size(), patches.size());

            parametric::TessellationStats tessStats;
            parametric::Mesh mesh =
                parametric::tessellatePatches(patches, 16, &tessStats);
            uint32_t meshId = appendLocalMesh(mesh);
            std::vector<bool> casts = sceneData.buildInstanceCaustics();
            for (size_t i = 0; i < m_instances.size(); i++) {
                const auto& inst = m_instances[i];
                bool c = i < casts.size() ? casts[i] : true;
                m_meshInstances.push_back({"patches", toTransform(inst), m_meshRanges[meshId].rootNode, inst.materialId, meshId, c});
            }

            printf("  Tessellated: %zu verts, %zu tris/instance x %zu instances, "
                   "max chord deviation %.5f\n",
                   tessStats.vertexCount, tessStats.triangleCount,
                   m_instances.size(), tessStats.maxDeviation);
        }

        auto objCasts = sceneData.buildObjInstanceCaustics();
        for (const auto& [name, gpuInstances] : objInstances) {
            uint32_t meshId = appendLocalMesh(sceneData.objMeshes.at(name));
            const auto& casts = objCasts[name];
            for (size_t i = 0; i < gpuInstances.size(); i++) {
                const auto& inst = gpuInstances[i];
                bool c = i < casts.size() ? casts[i] : true;
                m_meshInstances.push_back({name, toTransform(inst), m_meshRanges[meshId].rootNode, inst.materialId, meshId, c});
            }
        }

        if (sceneData.physics.active()) initPhysics(sceneData.physics);
        m_meshBVHNodeCount = uint32_t(m_meshBVHNodes.size());
        if (!m_meshTriangles.empty()) {
            printf("  Mesh BVH:   %zu tris, %u nodes, %zu instances\n",
                   m_meshTriangles.size(), m_meshBVHNodeCount, m_meshInstances.size());
        }

        printf("  Materials:  %u\n", m_materials.count());
        printf("  Primitives: %u\n", m_csgScene.primitiveCount());
        printf("  Nodes:      %u\n", m_csgScene.nodeCount());
        printf("  Roots:      %u\n", m_csgScene.rootCount());
        printf("  Instances:  %zu\n", m_instances.size());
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

        if (sceneData.camera) applyCamera(*sceneData.camera);
        m_initialCamera = m_camera;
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

    createPatchBuffers();
    createComputePipeline();
#if FEATURE_GPU_CAUSTICS
    if (!m_field.room) {
        createCausticsPipeline();
        scanCausticSources();
    }
#endif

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
}

void RayRenderer::initSwapChainResources() {
    createStorageImage();
    createDescriptorSet();
    m_prevCamValid = false;
    m_resetHistory = true;
    m_historyParity = 0;
    m_frameIndex = 0;
    m_needsImageTransition = true;
}

void RayRenderer::releaseSwapChainResources() {
    VkDevice dev = m_window->device();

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

    // Accumulation buffer cleanup
    if (m_accumImageView) {
        m_devFuncs->vkDestroyImageView(dev, m_accumImageView, nullptr);
        m_accumImageView = VK_NULL_HANDLE;
    }
    if (m_accumImage) {
        m_devFuncs->vkDestroyImage(dev, m_accumImage, nullptr);
        m_accumImage = VK_NULL_HANDLE;
    }
    if (m_accumImageMemory) {
        m_devFuncs->vkFreeMemory(dev, m_accumImageMemory, nullptr);
        m_accumImageMemory = VK_NULL_HANDLE;
    }
    if (m_accumImageBView) { m_devFuncs->vkDestroyImageView(dev, m_accumImageBView, nullptr); m_accumImageBView = VK_NULL_HANDLE; }
    if (m_accumImageB) { m_devFuncs->vkDestroyImage(dev, m_accumImageB, nullptr); m_accumImageB = VK_NULL_HANDLE; }
    if (m_accumImageBMemory) { m_devFuncs->vkFreeMemory(dev, m_accumImageBMemory, nullptr); m_accumImageBMemory = VK_NULL_HANDLE; }
    for (int i = 0; i < 2; i++) {
        if (m_auxImageView[i]) { m_devFuncs->vkDestroyImageView(dev, m_auxImageView[i], nullptr); m_auxImageView[i] = VK_NULL_HANDLE; }
        if (m_auxImage[i]) { m_devFuncs->vkDestroyImage(dev, m_auxImage[i], nullptr); m_auxImage[i] = VK_NULL_HANDLE; }
        if (m_auxImageMemory[i]) { m_devFuncs->vkFreeMemory(dev, m_auxImageMemory[i], nullptr); m_auxImageMemory[i] = VK_NULL_HANDLE; }
    }

    if (m_descriptorPool) {
        m_devFuncs->vkDestroyDescriptorPool(dev, m_descriptorPool, nullptr);
        m_descriptorPool = VK_NULL_HANDLE;
    }
}

void RayRenderer::releaseResources() {
    VkDevice dev = m_window->device();

    if (m_cameraHistoryBuffer) { m_devFuncs->vkDestroyBuffer(dev, m_cameraHistoryBuffer, nullptr); m_cameraHistoryBuffer = VK_NULL_HANDLE; }
    if (m_cameraHistoryBufferMemory) { m_devFuncs->vkFreeMemory(dev, m_cameraHistoryBufferMemory, nullptr); m_cameraHistoryBufferMemory = VK_NULL_HANDLE; }

    for (int i = 0; i < TIMESTAMP_RING; i++) {
        if (m_timestampPools[i]) {
            m_devFuncs->vkDestroyQueryPool(dev, m_timestampPools[i], nullptr);
            m_timestampPools[i] = VK_NULL_HANDLE;
        }
    }

    if (m_computePipeline) {
        m_devFuncs->vkDestroyPipeline(dev, m_computePipeline, nullptr);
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

    if (m_patchBuffer) {
        m_devFuncs->vkDestroyBuffer(dev, m_patchBuffer, nullptr);
        m_patchBuffer = VK_NULL_HANDLE;
    }
    if (m_patchBufferMemory) {
        m_devFuncs->vkFreeMemory(dev, m_patchBufferMemory, nullptr);
        m_patchBufferMemory = VK_NULL_HANDLE;
    }
    if (m_bvhBuffer) {
        m_devFuncs->vkDestroyBuffer(dev, m_bvhBuffer, nullptr);
        m_bvhBuffer = VK_NULL_HANDLE;
    }
    if (m_bvhBufferMemory) {
        m_devFuncs->vkFreeMemory(dev, m_bvhBufferMemory, nullptr);
        m_bvhBufferMemory = VK_NULL_HANDLE;
    }
    if (m_patchIndexBuffer) {
        m_devFuncs->vkDestroyBuffer(dev, m_patchIndexBuffer, nullptr);
        m_patchIndexBuffer = VK_NULL_HANDLE;
    }
    if (m_patchIndexBufferMemory) {
        m_devFuncs->vkFreeMemory(dev, m_patchIndexBufferMemory, nullptr);
        m_patchIndexBufferMemory = VK_NULL_HANDLE;
    }
    if (m_instanceBuffer) {
        m_devFuncs->vkDestroyBuffer(dev, m_instanceBuffer, nullptr);
        m_instanceBuffer = VK_NULL_HANDLE;
    }
    if (m_instanceBufferMemory) {
        m_devFuncs->vkFreeMemory(dev, m_instanceBufferMemory, nullptr);
        m_instanceBufferMemory = VK_NULL_HANDLE;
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
    if (m_meshBVHBuffer) {
        m_devFuncs->vkDestroyBuffer(dev, m_meshBVHBuffer, nullptr);
        m_meshBVHBuffer = VK_NULL_HANDLE;
    }
    if (m_meshBVHBufferMemory) {
        m_devFuncs->vkFreeMemory(dev, m_meshBVHBufferMemory, nullptr);
        m_meshBVHBufferMemory = VK_NULL_HANDLE;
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
    if (m_tlas && m_vkDestroyAccelerationStructureKHR) {
        m_vkDestroyAccelerationStructureKHR(dev, m_tlas, nullptr);
        m_tlas = VK_NULL_HANDLE;
    }
    if (m_tlasBuffer) {
        m_devFuncs->vkDestroyBuffer(dev, m_tlasBuffer, nullptr);
        m_tlasBuffer = VK_NULL_HANDLE;
    }
    if (m_tlasBufferMemory) {
        m_devFuncs->vkFreeMemory(dev, m_tlasBufferMemory, nullptr);
        m_tlasBufferMemory = VK_NULL_HANDLE;
    }
    if (m_blas && m_vkDestroyAccelerationStructureKHR) {
        m_vkDestroyAccelerationStructureKHR(dev, m_blas, nullptr);
        m_blas = VK_NULL_HANDLE;
    }
    if (m_blasBuffer) {
        m_devFuncs->vkDestroyBuffer(dev, m_blasBuffer, nullptr);
        m_blasBuffer = VK_NULL_HANDLE;
    }
    if (m_blasBufferMemory) {
        m_devFuncs->vkFreeMemory(dev, m_blasBufferMemory, nullptr);
        m_blasBufferMemory = VK_NULL_HANDLE;
    }
    if (m_aabbBuffer) {
        m_devFuncs->vkDestroyBuffer(dev, m_aabbBuffer, nullptr);
        m_aabbBuffer = VK_NULL_HANDLE;
    }
    if (m_aabbBufferMemory) {
        m_devFuncs->vkFreeMemory(dev, m_aabbBufferMemory, nullptr);
        m_aabbBufferMemory = VK_NULL_HANDLE;
    }

#if FEATURE_GPU_CAUSTICS
    // Caustics pipeline resources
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
#endif
}

void RayRenderer::startNextFrame() {
    // Temporary repro hook: force repeated swapchain recreations mid-run
    if (getenv("RAY_TEST_RESIZE") && m_frameIndex > 0 && m_frameIndex % 20 == 0) {
        static const QSize sizes[] = {{1100, 800}, {1920, 1200}, {2400, 1500},
                                      {900, 700}, {2560, 1400}, {800, 600}};
        m_window->resize(sizes[(m_frameIndex / 20) % 6]);
    }

    // Calculate FPS
    qint64 now = m_frameTimer.nsecsElapsed();
    if (m_physics && m_physics->advance(m_lastFrameTime ? (now - m_lastFrameTime) * 1e-9 : 1. / 60)) {
        m_meshInstances.clear();
        const auto bodies = m_physics->instances();
        emit static_cast<RayWindow*>(m_window)->bodiesChanged(bodies, m_physics->selected(),
                                                              m_physics->paused());
        auto appendBody = [&](const PhysicsWorld::Instance& body) {
            auto mesh = m_bodyMeshes.at(body.shape);
            m_meshInstances.push_back({body.shape, body.transform, m_meshRanges[mesh].rootNode,
                                       m_materials.find(body.material), mesh, true});
        };
        for (const auto& body : bodies) appendBody(body);
        if (auto chain = m_physics->chain()) appendBody(*chain);
        m_meshDirty = true;
        m_causticsNeedUpdate = true;
        markCameraMotion();
    }
    if (m_scene && !m_tracksPaused && m_scene->playing(m_trackTime) && (!m_physics || !m_physics->paused()))
        advanceTracks(m_window->currentCommandBuffer(), m_lastFrameTime ? (now - m_lastFrameTime) * 1e-9 : 0);
    if (m_lastFrameTime > 0 || m_autoSpin || m_autoOrbit) {
        float frameMs = m_lastFrameTime ? (now - m_lastFrameTime) / 1000000.0f : 16.67f;
        m_fps = m_fps * 0.9f + (1000.0f / frameMs) * 0.1f;  // Smoothed
        if (m_autoSpin && !m_meshInstances.empty()) {
            // 60 degrees per second about a tilted world axis
            rotateFirstMeshInstance(0.3f, 1.0f, 0.2f, 60.0f * std::min(frameMs, 100.0f) / 1000.0f);
        }
        if (m_autoOrbit) {
            // 20 degrees per second around the target
            m_camera.rotate(0.35f * std::min(frameMs, 100.0f) / 1000.0f, 0.0f);
            markCameraMotion();
        }
#if FEATURE_GPU_CAUSTICS
        // Size the photon batch to the GPU frame budget. Meshes cost far more
        // per photon than analytic primitives. Shrink on one slow frame; grow
        // only after a run of fast ones.
        if (!m_policy.stable() && m_causticsActive && m_causticBatchAdaptive && m_gpuFrameMs > 0.0f) {
            if (m_gpuFrameMs > 40.0f) {
                m_causticFastFrames = 0;
                if (m_causticPhotonGrid > 64) m_causticPhotonGrid /= 2;
            } else if (m_gpuFrameMs < 12.0f) {
                if (++m_causticFastFrames >= 6 && m_causticPhotonGrid < CAUSTIC_MAX_GRID) {
                    m_causticPhotonGrid *= 2;
                    m_causticFastFrames = 0;
                }
            } else {
                m_causticFastFrames = 0;
            }
        }
#endif
    }
    const bool changed = m_policy.begin(now / 1000000, m_frameIndex == 0, m_gpuFrameMs);
    if (changed) m_resetHistory = true;
    m_lastFrameTime = now;

    // Update window title with resolution and FPS
    QSize sz = m_window->swapChainImageSize();
    m_traceSize = QSize(m_policy.dimension(sz.width()), m_policy.dimension(sz.height()));
    const QString mode = m_policy.stable() ? "Stable" : m_policy.immediate ? "Immediate" : "Quality";
    const QString prefix = m_policy.mode == RenderMode::Auto ? "Auto / " : "";
    m_window->setTitle(QString("Ray's Bouncy Castle — %1%2 | %3×%4 | %5 fps | %6 frames")
        .arg(prefix, mode).arg(m_traceSize.width()).arg(m_traceSize.height())
        .arg(static_cast<int>(m_fps)).arg(m_frameIndex + 1));

    if (m_field.room) {
        m_window->setTitle(QString("Ray · %1 · %2 passes · R finish · M move · G coverage · V caustics · C clear · Home")
            .arg(m_field.bounce ? "Indirect" : m_field.coverage ? "Coverage" : m_field.flux ? "Caustics" : m_field.polished ? "Polished" : "Room field")
            .arg(std::min(1024u,m_field.frame+1)));
    }
    VkCommandBuffer cmdBuf = m_window->currentCommandBuffer();
    recordComputeCommands(cmdBuf);

    m_frameIndex++;
    m_totalFrames++;

    m_window->frameReady();
    if (m_totalFrames == 1) emit static_cast<RayWindow*>(m_window)->firstFrame();
    if (m_capturePending && m_captureFrames && captureProgress() >= m_captureFrames) return;
    if ((m_scene && !m_tracksPaused && m_scene->playing(m_trackTime) && (!m_physics || !m_physics->paused())) ||
        (m_physics && m_physics->running()) || m_capturePending || m_autoOrbit || (m_autoSpin && !m_meshInstances.empty()) ||
        m_policy.refine(m_frameTimer.elapsed(), m_frameIndex)) {
        m_window->requestUpdate();
    } else {
        m_lastFrameTime = 0;
    }
}

VkShaderModule RayRenderer::createShaderModule(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        qFatal("Failed to open shader file: %s", qPrintable(path));
    }
    QByteArray code = file.readAll();

    VkShaderModuleCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    createInfo.codeSize = code.size();
    createInfo.pCode = reinterpret_cast<const uint32_t*>(code.data());

    VkShaderModule shaderModule;
    if (m_devFuncs->vkCreateShaderModule(m_window->device(), &createInfo, nullptr, &shaderModule) != VK_SUCCESS) {
        qFatal("Failed to create shader module");
    }
    return shaderModule;
}

void RayRenderer::createStorageImage() {
    QSize sz = m_window->swapChainImageSize();

    // Output image (8-bit for display)
    createImage(sz.width(), sz.height(), VK_FORMAT_R8G8B8A8_UNORM,
                VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                m_storageImage, m_storageImageMemory);
    m_storageImageView = createImageView(m_storageImage, VK_FORMAT_R8G8B8A8_UNORM);

    // The analytic room never reads screen history. Minimal descriptors
    // keep the common pipeline layout without allocating four full images.
    if (m_field.room) sz = QSize(1,1);
    // Accumulation buffer (32-bit float for precision during progressive rendering)
    createImage(sz.width(), sz.height(), VK_FORMAT_R32G32B32A32_SFLOAT,
                VK_IMAGE_USAGE_STORAGE_BIT,
                m_accumImage, m_accumImageMemory);
    m_accumImageView = createImageView(m_accumImage, VK_FORMAT_R32G32B32A32_SFLOAT);

    // Temporal history images (cleared on transition, so they need TRANSFER_DST)
    createImage(sz.width(), sz.height(), VK_FORMAT_R32G32B32A32_SFLOAT,
                VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                m_accumImageB, m_accumImageBMemory);
    m_accumImageBView = createImageView(m_accumImageB, VK_FORMAT_R32G32B32A32_SFLOAT);
    for (int i = 0; i < 2; i++) {
        createImage(sz.width(), sz.height(), VK_FORMAT_R32G32B32A32_SFLOAT,
                    VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                    m_auxImage[i], m_auxImageMemory[i]);
        m_auxImageView[i] = createImageView(m_auxImage[i], VK_FORMAT_R32G32B32A32_SFLOAT);
    }
    if (!m_cameraHistoryBuffer) {
        createBuffer(96, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                     VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                     m_cameraHistoryBuffer, m_cameraHistoryBufferMemory);
    }
    m_prevCamValid = false;

    m_needsImageTransition = true;
}

void RayRenderer::createPatchBuffers() {
    VkDevice dev = m_window->device();

    // Get data from patch group
    std::vector<float> patchData = m_patchGroup.packPatchData();
    const auto& bvhNodes = m_patchGroup.bvhNodes();
    const auto& patchIndices = m_patchGroup.patchIndices();

    // Minimum sizes to avoid empty buffer issues
    size_t patchDataSize = std::max(patchData.size() * sizeof(float), size_t(64));
    size_t bvhSize = std::max(bvhNodes.size() * sizeof(BVHNode), size_t(32));
    size_t indexSize = std::max(patchIndices.size() * sizeof(uint32_t), size_t(4));
    size_t instanceSize = std::max(m_instances.size() * sizeof(BezierInstance), size_t(32));

    // Patch data: 16 vec4s per patch (control points)
    createBuffer(patchDataSize, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                 m_patchBuffer, m_patchBufferMemory);

    // BVH nodes
    createBuffer(bvhSize, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                 m_bvhBuffer, m_bvhBufferMemory);

    // Patch indices (reordered by BVH)
    createBuffer(indexSize, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                 m_patchIndexBuffer, m_patchIndexBufferMemory);

    // Instance buffer
    createBuffer(instanceSize, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                 m_instanceBuffer, m_instanceBufferMemory);

    // Upload data (zero-initialize if empty)
    void* data;

    m_devFuncs->vkMapMemory(dev, m_patchBufferMemory, 0, patchDataSize, 0, &data);
    if (!patchData.empty()) {
        memcpy(data, patchData.data(), patchData.size() * sizeof(float));
    } else {
        memset(data, 0, patchDataSize);
    }
    m_devFuncs->vkUnmapMemory(dev, m_patchBufferMemory);

    m_devFuncs->vkMapMemory(dev, m_bvhBufferMemory, 0, bvhSize, 0, &data);
    if (!bvhNodes.empty()) {
        memcpy(data, bvhNodes.data(), bvhNodes.size() * sizeof(BVHNode));
    } else {
        memset(data, 0, bvhSize);
    }
    m_devFuncs->vkUnmapMemory(dev, m_bvhBufferMemory);

    m_devFuncs->vkMapMemory(dev, m_patchIndexBufferMemory, 0, indexSize, 0, &data);
    if (!patchIndices.empty()) {
        memcpy(data, patchIndices.data(), patchIndices.size() * sizeof(uint32_t));
    } else {
        memset(data, 0, indexSize);
    }
    m_devFuncs->vkUnmapMemory(dev, m_patchIndexBufferMemory);

    m_devFuncs->vkMapMemory(dev, m_instanceBufferMemory, 0, instanceSize, 0, &data);
    if (!m_instances.empty()) {
        memcpy(data, m_instances.data(), m_instances.size() * sizeof(BezierInstance));
    } else {
        memset(data, 0, instanceSize);
    }
    m_devFuncs->vkUnmapMemory(dev, m_instanceBufferMemory);

    printf("Uploaded %u patches + %u BVH nodes + %zu instances (%.1f KB total)\n",
           m_patchGroup.subPatchCount(), m_patchGroup.bvhNodeCount(), m_instances.size(),
           (patchDataSize + bvhSize + indexSize + instanceSize) / 1024.0f);

    // Create CSG, material, and light buffers
    createCSGBuffers();
    createMaterialBuffer();
    createLightBuffer();
    createEmissiveLightBuffer();
    createGaussianBuffer();
    createMeshBuffers();

    // Hardware ray tracing acceleration structures
    if (!m_field.room) {
        loadRayTracingFunctions();
        buildAccelerationStructures();
    }
}

// Build a local-space BVH for one mesh and append it to the shared vertex,
// triangle, and node buffers with its indices rebased. Returns the root node.
uint32_t RayRenderer::appendLocalMesh(const parametric::Mesh& mesh) {
    std::vector<parametric::GPUVertex> verts = mesh.toGPUVertices();
    std::vector<parametric::GPUTriangle> tris = mesh.toGPUTriangles();

    parametric::TriBVHBuilder builder;
    parametric::TriBVH bvh = builder.build(verts, tris);

    uint32_t vertBase = uint32_t(m_meshVertices.size());
    uint32_t triBase = uint32_t(m_meshTriangles.size());
    uint32_t nodeBase = uint32_t(m_meshBVHNodes.size());

    m_meshVertices.insert(m_meshVertices.end(), verts.begin(), verts.end());
    for (auto t : bvh.orderedTris) {
        t.v0 += vertBase; t.v1 += vertBase; t.v2 += vertBase;
        m_meshTriangles.push_back(t);
    }
    for (auto n : bvh.nodes) {
        if (n.rightOrCount & 0x80000000u) {
            n.leftOrFirst += triBase;
        } else {
            n.leftOrFirst += nodeBase;
            n.rightOrCount += nodeBase;
        }
        m_meshBVHNodes.push_back(n);
    }
    m_meshRanges.push_back({nodeBase, vertBase, uint32_t(verts.size()), triBase, uint32_t(tris.size())});
    return uint32_t(m_meshRanges.size() - 1);
}

// Order small dynamic buffer updates between compute dispatches. Multiple
// input events in one frame coalesce into a single upload.
static void updateStorage(QVulkanDeviceFunctions* dev,VkCommandBuffer cmd,
                          VkBuffer buffer,size_t size,const void* data) {
    VkMemoryBarrier sync{};
    sync.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    sync.srcAccessMask=VK_ACCESS_SHADER_READ_BIT;
    sync.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
    dev->vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT,0,1,&sync,0,nullptr,0,nullptr);
    for (size_t offset=0;offset<size;offset+=65536) {
        dev->vkCmdUpdateBuffer(cmd,buffer,offset,std::min<size_t>(65536,size-offset),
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
    m_camera.targetX = target[0];
    m_camera.targetY = target[1];
    m_camera.targetZ = target[2];
    m_camera.distance = std::hypot(x, y, z);
    m_camera.azimuth = std::atan2(x, z);
    m_camera.elevation = std::atan2(y, std::hypot(x, z));
}

void RayRenderer::advanceTracks(VkCommandBuffer cmd, double dt) {
    m_trackTime += std::min(dt, .1);
    parametric::SceneData frame;
    try {
        frame = parametric::SceneLoader::sample(*m_scene, m_trackTime);
        if (frame.csg.rootCount() != m_csgScene.rootCount() ||
            frame.csg.primitiveCount() != m_csgScene.primitiveCount() ||
            frame.materials.count() > m_materials.count() ||
            frame.lights.pointLights.size() > m_lights.pointLights.size() ||
            (m_scene->animated.count("camera") && !frame.camera) ||
            (m_scene->animated.count("instance") && frame.patchInstances.size() != m_meshInstances.size()))
            throw std::runtime_error("Track changed the scene layout");
    } catch (const std::exception& ex) {
        qWarning("Animation stopped at %.3fs: %s", m_trackTime, ex.what());
        m_scene.reset();
        return;
    }
    const auto& changed = m_scene->animated;
    if (changed.count("camera")) applyCamera(*frame.camera);
    if (changed.count("aperture")) m_render.aperture = frame.render.aperture;
    if (changed.count("focus-distance")) m_render.focusDistance = frame.render.focusDistance;
    if (changed.count("focal-length")) {
        m_render.focalLength = frame.render.focalLength;
        m_camera.filmScale = 24.f / m_render.focalLength;
    }
    if (changed.count("background")) m_background = frame.background;
    auto upload = [&](VkBuffer buffer, const auto& values) {
        if (!values.empty())
            updateStorage(m_devFuncs, cmd, buffer, values.size() * sizeof(values[0]), values.data());
    };
    if (changed.count("instance")) {
        std::map<std::string, std::vector<const parametric::PatchInstance*>> groups;
        for (const auto& p : frame.patchInstances)
            groups[m_scene->objMeshes.count(p.patchGroupName) ? p.patchGroupName : ""].push_back(&p);
        size_t i = 0;
        for (const auto& group : groups) {
            for (const auto* p : group.second) {
                auto& x = m_meshInstances.at(i++).xform;
                x.px = p->x;
                x.py = p->y;
                x.pz = p->z;
                x.scale = p->scale;
                x.rotation = parametric::Quat::fromEulerXYZ(p->rotX, p->rotY, p->rotZ);
            }
        }
        m_meshDirty = true;
        m_causticsNeedUpdate = true;
    }
    const bool shapes = changed.count("shape");
    const bool materials = changed.count("material") || changed.count("materials");
    const bool lights = changed.count("sun") || changed.count("light");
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
        m_lights.sun = frame.lights.sun;
        std::copy(frame.lights.pointLights.begin(), frame.lights.pointLights.end(), m_lights.pointLights.begin());
        upload(m_lightBuffer, m_lights.buildBuffer());
    }
    if (shapes || materials || lights) {
        findEmissiveLights();
        upload(m_emissiveLightBuffer, m_lights.emissiveBuffer());
        // The initial indirect-light cache is invalid once the scene moves.
        m_field.clear = true;
        m_sheetsValid = false;
        m_causticsNeedUpdate = true;
        if (m_causticsActive) updateCausticGridBounds();
    }
    m_resetHistory = true;
    markCameraMotion();
}

void RayRenderer::uploadMeshInstances(VkCommandBuffer cmd) {
    if (!m_meshDirty || !m_meshInstanceBuffer) return;
    m_meshDirty=false;
    std::vector<parametric::GPUMeshInstance> gpu(m_meshInstances.size());
    for (size_t i = 0; i < m_meshInstances.size(); i++) {
        const auto& rec = m_meshInstances[i];
        rec.xform.localFromWorld(gpu[i].localFromWorld);
        rec.xform.worldFromLocal(gpu[i].worldFromLocal);
        gpu[i].rootNode = rec.rootNode;
        gpu[i].materialId = rec.materialId;
        gpu[i]._pad0 = m_physics && m_physics->selected()==int(i);
    }

    if (m_physics && gpu.size() < PhysicsWorld::capacity + 1)
        gpu.emplace_back().rootNode = UINT32_MAX;
    if (gpu.empty()) gpu.emplace_back();
    updateStorage(m_devFuncs,cmd,m_meshInstanceBuffer,gpu.size()*sizeof(gpu[0]),gpu.data());
}

void RayRenderer::createMeshBuffers() {
    VkDevice dev = m_window->device();

    size_t vertSize = std::max(m_meshVertices.size() * sizeof(parametric::GPUVertex), size_t(32));
    size_t triSize = std::max(m_meshTriangles.size() * sizeof(parametric::GPUTriangle), size_t(16));
    size_t nodeSize = std::max(m_meshBVHNodes.size() * sizeof(parametric::BVHNode), size_t(32));

    createBuffer(vertSize, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                 m_meshVertexBuffer, m_meshVertexBufferMemory);
    createBuffer(triSize, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                 m_meshTriBuffer, m_meshTriBufferMemory);
    createBuffer(nodeSize, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                 m_meshBVHBuffer, m_meshBVHBufferMemory);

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

    m_devFuncs->vkMapMemory(dev, m_meshBVHBufferMemory, 0, nodeSize, 0, &data);
    if (!m_meshBVHNodes.empty())
        memcpy(data, m_meshBVHNodes.data(), m_meshBVHNodes.size() * sizeof(parametric::BVHNode));
    else
        memset(data, 0, nodeSize);
    m_devFuncs->vkUnmapMemory(dev, m_meshBVHBufferMemory);

    if (!m_meshTriangles.empty()) {
        printf("Uploaded mesh: %zu verts, %zu tris, %u BVH nodes (%.1f KB)\n",
               m_meshVertices.size(), m_meshTriangles.size(), m_meshBVHNodeCount,
               (vertSize + triSize + nodeSize) / 1024.0f);
    }
}

void RayRenderer::createDescriptorSet() {
    VkDevice dev = m_window->device();

    // Create descriptor pool (2 storage images + 14 buffers)
    std::array<VkDescriptorPoolSize, 2> poolSizes{};
    poolSizes[0] = {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 5};  // output + accumulation + history (3)
    poolSizes[1] = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 19};  // patches, BVH, indices, instances, CSG prims/nodes/roots/bvh/transforms, materials, lights, emissive, gaussians, caustic hash, mesh verts/tris/bvh/instances

    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.poolSizeCount = poolSizes.size();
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

    VkDescriptorImageInfo accumImageInfo{};
    accumImageInfo.imageView = m_accumImageView;
    accumImageInfo.imageLayout = VK_IMAGE_LAYOUT_GENERAL;

    VkDescriptorImageInfo historyInfos[3]{};
    historyInfos[0].imageView = m_accumImageBView;
    historyInfos[1].imageView = m_auxImageView[0];
    historyInfos[2].imageView = m_auxImageView[1];
    for (auto& info : historyInfos) info.imageLayout = VK_IMAGE_LAYOUT_GENERAL;

    VkDescriptorBufferInfo cameraHistoryInfo{};
    cameraHistoryInfo.buffer = m_cameraHistoryBuffer;
    cameraHistoryInfo.offset = 0;
    cameraHistoryInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo patchBufferInfo{};
    patchBufferInfo.buffer = m_patchBuffer;
    patchBufferInfo.offset = 0;
    patchBufferInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo bvhBufferInfo{};
    bvhBufferInfo.buffer = m_bvhBuffer;
    bvhBufferInfo.offset = 0;
    bvhBufferInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo indexBufferInfo{};
    indexBufferInfo.buffer = m_patchIndexBuffer;
    indexBufferInfo.offset = 0;
    indexBufferInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo instanceBufferInfo{};
    instanceBufferInfo.buffer = m_instanceBuffer;
    instanceBufferInfo.offset = 0;
    instanceBufferInfo.range = VK_WHOLE_SIZE;

    // CSG buffer infos
    VkDescriptorBufferInfo csgPrimBufferInfo{};
    csgPrimBufferInfo.buffer = m_csgPrimitiveBuffer;
    csgPrimBufferInfo.offset = 0;
    csgPrimBufferInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo csgNodeBufferInfo{};
    csgNodeBufferInfo.buffer = m_csgNodeBuffer;
    csgNodeBufferInfo.offset = 0;
    csgNodeBufferInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo csgRootBufferInfo{};
    csgRootBufferInfo.buffer = m_csgRootBuffer;
    csgRootBufferInfo.offset = 0;
    csgRootBufferInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo materialBufferInfo{};
    materialBufferInfo.buffer = m_materialBuffer;
    materialBufferInfo.offset = 0;
    materialBufferInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo csgBVHBufferInfo{};
    csgBVHBufferInfo.buffer = m_csgBVHBuffer;
    csgBVHBufferInfo.offset = 0;
    csgBVHBufferInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo csgTransformBufferInfo{};
    csgTransformBufferInfo.buffer = m_csgTransformBuffer;
    csgTransformBufferInfo.offset = 0;
    csgTransformBufferInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo lightBufferInfo{};
    lightBufferInfo.buffer = m_lightBuffer;
    lightBufferInfo.offset = 0;
    lightBufferInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo emissiveBufferInfo{};
    emissiveBufferInfo.buffer = m_emissiveLightBuffer;
    emissiveBufferInfo.offset = 0;
    emissiveBufferInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo gaussianBufferInfo{};
    gaussianBufferInfo.buffer = m_gaussianBuffer;
    gaussianBufferInfo.offset = 0;
    gaussianBufferInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo meshVertexBufferInfo{};
    meshVertexBufferInfo.buffer = m_meshVertexBuffer;
    meshVertexBufferInfo.offset = 0;
    meshVertexBufferInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo meshTriBufferInfo{};
    meshTriBufferInfo.buffer = m_meshTriBuffer;
    meshTriBufferInfo.offset = 0;
    meshTriBufferInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo meshBVHBufferInfo{};
    meshBVHBufferInfo.buffer = m_meshBVHBuffer;
    meshBVHBufferInfo.offset = 0;
    meshBVHBufferInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo meshInstanceBufferInfo{};
    meshInstanceBufferInfo.buffer = m_meshInstanceBuffer;
    meshInstanceBufferInfo.offset = 0;
    meshInstanceBufferInfo.range = VK_WHOLE_SIZE;

#if FEATURE_GPU_CAUSTICS
    VkDescriptorBufferInfo causticHashBufInfo{};
    causticHashBufInfo.buffer = m_field.room ? m_gaussianBuffer : m_causticHashBuffer;
    causticHashBufInfo.offset = 0;
    causticHashBufInfo.range = VK_WHOLE_SIZE;
#endif

    std::array<VkWriteDescriptorSet, 24> writes{};

    writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[0].dstSet = m_descriptorSet;
    writes[0].dstBinding = 0;
    writes[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    writes[0].descriptorCount = 1;
    writes[0].pImageInfo = &outputImageInfo;

    writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[1].dstSet = m_descriptorSet;
    writes[1].dstBinding = 1;
    writes[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[1].descriptorCount = 1;
    writes[1].pBufferInfo = &patchBufferInfo;

    writes[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[2].dstSet = m_descriptorSet;
    writes[2].dstBinding = 2;
    writes[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[2].descriptorCount = 1;
    writes[2].pBufferInfo = &bvhBufferInfo;

    writes[3].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[3].dstSet = m_descriptorSet;
    writes[3].dstBinding = 3;
    writes[3].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[3].descriptorCount = 1;
    writes[3].pBufferInfo = &indexBufferInfo;

    writes[4].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[4].dstSet = m_descriptorSet;
    writes[4].dstBinding = 4;
    writes[4].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[4].descriptorCount = 1;
    writes[4].pBufferInfo = &instanceBufferInfo;

    writes[5].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[5].dstSet = m_descriptorSet;
    writes[5].dstBinding = 5;
    writes[5].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    writes[5].descriptorCount = 1;
    writes[5].pImageInfo = &accumImageInfo;

    // CSG buffers (bindings 6, 7, 8)
    writes[6].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[6].dstSet = m_descriptorSet;
    writes[6].dstBinding = 6;
    writes[6].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[6].descriptorCount = 1;
    writes[6].pBufferInfo = &csgPrimBufferInfo;

    writes[7].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[7].dstSet = m_descriptorSet;
    writes[7].dstBinding = 7;
    writes[7].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[7].descriptorCount = 1;
    writes[7].pBufferInfo = &csgNodeBufferInfo;

    writes[8].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[8].dstSet = m_descriptorSet;
    writes[8].dstBinding = 8;
    writes[8].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[8].descriptorCount = 1;
    writes[8].pBufferInfo = &csgRootBufferInfo;

    // Material buffer (binding 9)
    writes[9].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[9].dstSet = m_descriptorSet;
    writes[9].dstBinding = 9;
    writes[9].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[9].descriptorCount = 1;
    writes[9].pBufferInfo = &materialBufferInfo;

    // CSG BVH buffer (binding 10)
    writes[10].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[10].dstSet = m_descriptorSet;
    writes[10].dstBinding = 10;
    writes[10].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[10].descriptorCount = 1;
    writes[10].pBufferInfo = &csgBVHBufferInfo;

    // Light buffer (binding 11)
    writes[11].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[11].dstSet = m_descriptorSet;
    writes[11].dstBinding = 11;
    writes[11].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[11].descriptorCount = 1;
    writes[11].pBufferInfo = &lightBufferInfo;

    // Emissive light buffer (binding 12)
    writes[12].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[12].dstSet = m_descriptorSet;
    writes[12].dstBinding = 12;
    writes[12].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[12].descriptorCount = 1;
    writes[12].pBufferInfo = &emissiveBufferInfo;

    // GI Gaussian buffer (binding 13)
    writes[13].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[13].dstSet = m_descriptorSet;
    writes[13].dstBinding = 13;
    writes[13].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[13].descriptorCount = 1;
    writes[13].pBufferInfo = &gaussianBufferInfo;

    // CSG Transform buffer (binding 14)
    writes[14].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[14].dstSet = m_descriptorSet;
    writes[14].dstBinding = 14;
    writes[14].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[14].descriptorCount = 1;
    writes[14].pBufferInfo = &csgTransformBufferInfo;

    // Mesh geometry buffers (bindings 16, 17, 18)
    writes[15].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[15].dstSet = m_descriptorSet;
    writes[15].dstBinding = 16;
    writes[15].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[15].descriptorCount = 1;
    writes[15].pBufferInfo = &meshVertexBufferInfo;

    writes[16].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[16].dstSet = m_descriptorSet;
    writes[16].dstBinding = 17;
    writes[16].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[16].descriptorCount = 1;
    writes[16].pBufferInfo = &meshTriBufferInfo;

    writes[17].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[17].dstSet = m_descriptorSet;
    writes[17].dstBinding = 18;
    writes[17].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[17].descriptorCount = 1;
    writes[17].pBufferInfo = &meshBVHBufferInfo;

    writes[18].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[18].dstSet = m_descriptorSet;
    writes[18].dstBinding = 19;
    writes[18].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[18].descriptorCount = 1;
    writes[18].pBufferInfo = &meshInstanceBufferInfo;

    // Temporal history images (bindings 20-22) and previous camera (23)
    for (uint32_t i = 0; i < 3; i++) {
        writes[19 + i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[19 + i].dstSet = m_descriptorSet;
        writes[19 + i].dstBinding = 20 + i;
        writes[19 + i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        writes[19 + i].descriptorCount = 1;
        writes[19 + i].pImageInfo = &historyInfos[i];
    }
    writes[22].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[22].dstSet = m_descriptorSet;
    writes[22].dstBinding = 23;
    writes[22].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[22].descriptorCount = 1;
    writes[22].pBufferInfo = &cameraHistoryInfo;

    // Caustic hash buffer (binding 15) - only write if caustics enabled
#if FEATURE_GPU_CAUSTICS
    writes[23].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[23].dstSet = m_descriptorSet;
    writes[23].dstBinding = 15;
    writes[23].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[23].descriptorCount = 1;
    writes[23].pBufferInfo = &causticHashBufInfo;
    m_devFuncs->vkUpdateDescriptorSets(dev, writes.size(), writes.data(), 0, nullptr);
#else
    // Skip binding 15 when caustics disabled
    m_devFuncs->vkUpdateDescriptorSets(dev, 23, writes.data(), 0, nullptr);
#endif
}

// Photon deposits and camera gathers must use identical world-space cells.
static VkSpecializationInfo causticSpecialization(const parametric::RenderSettings& render) {
    static constexpr VkSpecializationMapEntry cellSize{0, 0, sizeof(float)};
    return {1, &cellSize, sizeof(float), &render.causticCellSize};
}

void RayRenderer::createComputePipeline() {
    VkDevice dev = m_window->device();

    // Descriptor set layout (16 bindings: output image, 4 buffers, accum image, 4 CSG buffers, materials, lights, emissive, gaussians, transforms, caustic map)
    std::array<VkDescriptorSetLayoutBinding, 24> bindings{};

    bindings[0].binding = 0;
    bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    bindings[0].descriptorCount = 1;
    bindings[0].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    bindings[1].binding = 1;
    bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[1].descriptorCount = 1;
    bindings[1].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    bindings[2].binding = 2;
    bindings[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[2].descriptorCount = 1;
    bindings[2].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    bindings[3].binding = 3;
    bindings[3].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[3].descriptorCount = 1;
    bindings[3].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    bindings[4].binding = 4;
    bindings[4].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[4].descriptorCount = 1;
    bindings[4].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    bindings[5].binding = 5;
    bindings[5].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    bindings[5].descriptorCount = 1;
    bindings[5].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    // CSG buffers (bindings 6, 7, 8)
    bindings[6].binding = 6;
    bindings[6].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[6].descriptorCount = 1;
    bindings[6].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    bindings[7].binding = 7;
    bindings[7].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[7].descriptorCount = 1;
    bindings[7].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    bindings[8].binding = 8;
    bindings[8].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[8].descriptorCount = 1;
    bindings[8].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    // Material buffer (binding 9)
    bindings[9].binding = 9;
    bindings[9].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[9].descriptorCount = 1;
    bindings[9].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    // CSG BVH buffer (binding 10)
    bindings[10].binding = 10;
    bindings[10].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[10].descriptorCount = 1;
    bindings[10].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    // Light buffer (binding 11)
    bindings[11].binding = 11;
    bindings[11].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[11].descriptorCount = 1;
    bindings[11].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    // Emissive light buffer (binding 12)
    bindings[12].binding = 12;
    bindings[12].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[12].descriptorCount = 1;
    bindings[12].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    // GI Gaussian buffer (binding 13)
    bindings[13].binding = 13;
    bindings[13].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[13].descriptorCount = 1;
    bindings[13].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    // CSG Transform buffer (binding 14)
    bindings[14].binding = 14;
    bindings[14].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[14].descriptorCount = 1;
    bindings[14].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    // Caustic hash buffer (binding 15)
    bindings[15].binding = 15;
    bindings[15].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[15].descriptorCount = 1;
    bindings[15].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    // Mesh geometry buffers (bindings 16, 17, 18)
    bindings[16].binding = 16;
    bindings[16].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[16].descriptorCount = 1;
    bindings[16].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    bindings[17].binding = 17;
    bindings[17].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[17].descriptorCount = 1;
    bindings[17].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    bindings[18].binding = 18;
    bindings[18].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[18].descriptorCount = 1;
    bindings[18].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    // Mesh instances (binding 19)
    bindings[19].binding = 19;
    bindings[19].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[19].descriptorCount = 1;
    bindings[19].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    // Temporal history images (20-22) and previous camera buffer (23)
    for (uint32_t b = 20; b <= 22; b++) {
        bindings[b].binding = b;
        bindings[b].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        bindings[b].descriptorCount = 1;
        bindings[b].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    }
    bindings[23].binding = 23;
    bindings[23].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[23].descriptorCount = 1;
    bindings[23].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    VkDescriptorSetLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.bindingCount = bindings.size();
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

    QString shaderPath = QCoreApplication::applicationDirPath() + (m_field.room ? "/shaders/room.spv" : "/shaders/ray.spv");
    VkShaderModule shaderModule = createShaderModule(shaderPath);

    VkPipelineShaderStageCreateInfo stageInfo{};
    stageInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stageInfo.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    stageInfo.module = shaderModule;
    stageInfo.pName = "main";
    const auto specialization = causticSpecialization(m_render);
    if (!m_field.room) stageInfo.pSpecializationInfo = &specialization;

    VkComputePipelineCreateInfo pipelineInfo{};
    pipelineInfo.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    pipelineInfo.stage = stageInfo;
    pipelineInfo.layout = m_pipelineLayout;

    if (m_devFuncs->vkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &m_computePipeline) != VK_SUCCESS) {
        qFatal("Failed to create compute pipeline");
    }

    m_devFuncs->vkDestroyShaderModule(dev, shaderModule, nullptr);
}

#if FEATURE_GPU_CAUSTICS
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
    float dispersion;
    uint32_t band;
    uint32_t bands;
    uint32_t passIndex;
    // Light grid centred on the refractive geometry's bounding sphere
    float gridCenterX, gridCenterY, gridCenterZ;
    uint32_t numMeshBVHNodes;
    uint32_t mode;  // 0 = trace sheet vertices, 1 = splat sheet cells
    float gridExtent;
    float decay;        // mode 2: factor applied to every hash cell
    float jitterScale;  // 0 = fixed grid, 1 = random per-pass offset
    // Mesh caster sheet (modes 3 and 4)
    uint32_t meshVertBase, meshVertCount, meshTriBase, meshTriCount;
    uint32_t meshInstance;
    uint32_t meshRecordBase;
};
static_assert(sizeof(CausticsPushConstants) == 128);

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
    if (!m_sheetsValid || m_meshInstances.size() != m_sheetInstances.size()) return UINT64_MAX;
    const auto& box = *m_physics->scene().bounds;
    uint64_t cells = 0;
    auto include = [&](const MeshInstanceRecord& rec) {
        const auto& b = m_meshBVHNodes[rec.rootNode];
        float matrix[12];
        rec.xform.worldFromLocal(matrix);
        int lo[2], hi[2];
        for (int j = 0; j < 2; ++j) {
            const float* row = matrix + 4 * j;
            const float center = row[3] + .5f * (row[0] * (b.minX + b.maxX) + row[1] * (b.minY + b.maxY) +
                                                 row[2] * (b.minZ + b.maxZ));
            const float radius =
                .5f * (std::abs(row[0]) * (b.maxX - b.minX) + std::abs(row[1]) * (b.maxY - b.minY) +
                       std::abs(row[2]) * (b.maxZ - b.minZ)) +
                .002f;
            auto cell = [&](float v) {
                return int(std::clamp(8 * (v - box.min[j]) / (box.max[j] - box.min[j]), 0., 7.));
            };
            lo[j] = cell(center - radius);
            hi[j] = cell(center + radius);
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

void RayRenderer::createCausticsPipeline() {
    VkDevice dev = m_window->device();

    // Create caustic hash buffer (spatial hash for atomic accumulation)
    VkDeviceSize hashBufSize = CAUSTIC_HASH_SIZE * sizeof(uint32_t);
    createBuffer(hashBufSize, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                 VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                 m_causticHashBuffer, m_causticHashBufferMemory);
    printf("  Created caustic hash buffer: %u cells, RGB (%.1f KB)\n", CAUSTIC_HASH_CELLS, hashBufSize / 1024.0f);

    // Sheet vertex buffer sized for the largest grid: 48 bytes per vertex
    m_sheetBytes = VkDeviceSize(CAUSTIC_MAX_GRID + 1) * (CAUSTIC_MAX_GRID + 1) * 48;
    m_sheetsValid = false;
    if (m_policy.stable() && m_physics && m_physics->scene().bounds) {
        const auto& lamp = m_physics->scene();
        CausticsPushConstants pc{};
        pc.gridWidth = pc.gridHeight = causticPhotonGrid();
        projectorGrid(pc, lamp);
        VkDeviceSize bytes = VkDeviceSize(pc.gridWidth+1)*(pc.gridHeight+1)*48 *
            (lamp.sourceRadius > 0 ? 4 : 1) * lamp.bands;
        // Keep the single scratch sheet for large grids.
        if (bytes <= 96 * 1024 * 1024) m_sheetBytes = std::max(m_sheetBytes, bytes);
    }
    m_verifySheets = qEnvironmentVariableIsSet("RAY_VERIFY_SHEETS") && m_physics && m_physics->scene().bounds;
    // The optional final record holds reference-trace counters.
    createBuffer(m_sheetBytes + (m_verifySheets ? 48 : 0), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                 VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                 VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                 m_causticSheetBuffer, m_causticSheetBufferMemory);

    // Mesh caster sheet: a record per vertex of every mesh instance
    VkDeviceSize meshRecords = 1;
    for (const auto& rec : m_meshInstances) meshRecords += m_meshRanges[rec.meshId].vertCount;
    createBuffer(meshRecords * 48, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                 VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                 m_causticMeshSheetBuffer, m_causticMeshSheetBufferMemory);

    // Create descriptor set layout for caustics (12 bindings)
    // 0: Primitives, 1: Transforms, 2: Materials, 3: CausticHash, 4: PrimToMaterial
    // 5: Patches, 6: BVH, 7: Instances, 8: TLAS (acceleration structure)
    // 9: Mesh vertices, 10: Mesh triangles, 11: Mesh BVH, 12: Mesh instances, 13: Sheet vertices, 14: Mesh sheet
    std::array<VkDescriptorSetLayoutBinding, 15> bindings{};

    // Binding 0: CSG Primitives
    bindings[0].binding = 0;
    bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[0].descriptorCount = 1;
    bindings[0].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    // Binding 1: CSG Transforms
    bindings[1].binding = 1;
    bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[1].descriptorCount = 1;
    bindings[1].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    // Binding 2: Materials
    bindings[2].binding = 2;
    bindings[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[2].descriptorCount = 1;
    bindings[2].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    // Binding 3: Caustic hash buffer (storage buffer for atomic writes)
    bindings[3].binding = 3;
    bindings[3].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[3].descriptorCount = 1;
    bindings[3].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    // Binding 4: Primitive-to-material mapping
    bindings[4].binding = 4;
    bindings[4].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[4].descriptorCount = 1;
    bindings[4].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    // Binding 5: Bezier Patches (control points)
    bindings[5].binding = 5;
    bindings[5].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[5].descriptorCount = 1;
    bindings[5].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    // Binding 6: Patch BVH nodes
    bindings[6].binding = 6;
    bindings[6].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[6].descriptorCount = 1;
    bindings[6].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    // Binding 7: Bezier Instances (transforms + material)
    bindings[7].binding = 7;
    bindings[7].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[7].descriptorCount = 1;
    bindings[7].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    // Binding 8: TLAS (acceleration structure for hardware ray queries)
    bindings[8].binding = 8;
    bindings[8].descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
    bindings[8].descriptorCount = 1;
    bindings[8].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    // Bindings 9-12: tessellated mesh (vertices, triangles, BVH, instances); 13-14: caustic sheets
    for (uint32_t b = 9; b <= 14; b++) {
        bindings[b].binding = b;
        bindings[b].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        bindings[b].descriptorCount = 1;
        bindings[b].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    }

    VkDescriptorSetLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.bindingCount = static_cast<uint32_t>(bindings.size());
    layoutInfo.pBindings = bindings.data();

    if (m_devFuncs->vkCreateDescriptorSetLayout(dev, &layoutInfo, nullptr, &m_causticsDescriptorSetLayout) != VK_SUCCESS) {
        qWarning("Failed to create caustics descriptor set layout");
        return;
    }

    // Create descriptor pool (14 storage buffers + 1 acceleration structure)
    std::array<VkDescriptorPoolSize, 2> poolSizes{};
    poolSizes[0].type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    poolSizes[0].descriptorCount = 14;
    poolSizes[1].type = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
    poolSizes[1].descriptorCount = 1;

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

    // Update descriptor set
    VkDescriptorBufferInfo primInfo{};
    primInfo.buffer = m_csgPrimitiveBuffer;
    primInfo.offset = 0;
    primInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo xformInfo{};
    xformInfo.buffer = m_csgTransformBuffer;
    xformInfo.offset = 0;
    xformInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo matInfo{};
    matInfo.buffer = m_materialBuffer;
    matInfo.offset = 0;
    matInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo causticHashInfo{};
    causticHashInfo.buffer = m_causticHashBuffer;
    causticHashInfo.offset = 0;
    causticHashInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo primMatInfo{};
    primMatInfo.buffer = m_causticsPrimMaterialBuffer;
    primMatInfo.offset = 0;
    primMatInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo patchInfo{};
    patchInfo.buffer = m_patchBuffer;
    patchInfo.offset = 0;
    patchInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo bvhInfo{};
    bvhInfo.buffer = m_bvhBuffer;
    bvhInfo.offset = 0;
    bvhInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo instanceInfo{};
    instanceInfo.buffer = m_instanceBuffer;
    instanceInfo.offset = 0;
    instanceInfo.range = VK_WHOLE_SIZE;

    std::array<VkDescriptorBufferInfo, 6> meshInfos{};
    meshInfos[0].buffer = m_meshVertexBuffer;
    meshInfos[1].buffer = m_meshTriBuffer;
    meshInfos[2].buffer = m_meshBVHBuffer;
    meshInfos[3].buffer = m_meshInstanceBuffer;
    meshInfos[4].buffer = m_causticSheetBuffer;
    meshInfos[5].buffer = m_causticMeshSheetBuffer;
    for (auto& info : meshInfos) { info.offset = 0; info.range = VK_WHOLE_SIZE; }

    // Acceleration structure write info
    VkWriteDescriptorSetAccelerationStructureKHR asWriteInfo{};
    asWriteInfo.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR;
    asWriteInfo.accelerationStructureCount = 1;
    asWriteInfo.pAccelerationStructures = &m_tlas;

    std::array<VkWriteDescriptorSet, 15> writes{};

    writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[0].dstSet = m_causticsDescriptorSet;
    writes[0].dstBinding = 0;
    writes[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[0].descriptorCount = 1;
    writes[0].pBufferInfo = &primInfo;

    writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[1].dstSet = m_causticsDescriptorSet;
    writes[1].dstBinding = 1;
    writes[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[1].descriptorCount = 1;
    writes[1].pBufferInfo = &xformInfo;

    writes[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[2].dstSet = m_causticsDescriptorSet;
    writes[2].dstBinding = 2;
    writes[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[2].descriptorCount = 1;
    writes[2].pBufferInfo = &matInfo;

    writes[3].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[3].dstSet = m_causticsDescriptorSet;
    writes[3].dstBinding = 3;
    writes[3].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[3].descriptorCount = 1;
    writes[3].pBufferInfo = &causticHashInfo;

    writes[4].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[4].dstSet = m_causticsDescriptorSet;
    writes[4].dstBinding = 4;
    writes[4].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[4].descriptorCount = 1;
    writes[4].pBufferInfo = &primMatInfo;

    writes[5].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[5].dstSet = m_causticsDescriptorSet;
    writes[5].dstBinding = 5;
    writes[5].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[5].descriptorCount = 1;
    writes[5].pBufferInfo = &patchInfo;

    writes[6].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[6].dstSet = m_causticsDescriptorSet;
    writes[6].dstBinding = 6;
    writes[6].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[6].descriptorCount = 1;
    writes[6].pBufferInfo = &bvhInfo;

    writes[7].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[7].dstSet = m_causticsDescriptorSet;
    writes[7].dstBinding = 7;
    writes[7].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[7].descriptorCount = 1;
    writes[7].pBufferInfo = &instanceInfo;

    writes[8].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[8].dstSet = m_causticsDescriptorSet;
    writes[8].dstBinding = 8;
    writes[8].descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
    writes[8].descriptorCount = 1;
    writes[8].pNext = &asWriteInfo;  // AS uses pNext instead of pBufferInfo

    for (uint32_t b = 9; b <= 14; b++) {
        writes[b].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[b].dstSet = m_causticsDescriptorSet;
        writes[b].dstBinding = b;
        writes[b].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[b].descriptorCount = 1;
        writes[b].pBufferInfo = &meshInfos[b - 9];
    }

    m_devFuncs->vkUpdateDescriptorSets(dev, static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);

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
    QString shaderPath = QCoreApplication::applicationDirPath() + "/shaders/caustics.spv";
    VkShaderModule shaderModule = createShaderModule(shaderPath);

    VkPipelineShaderStageCreateInfo stageInfo{};
    stageInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stageInfo.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    stageInfo.module = shaderModule;
    stageInfo.pName = "main";
    const auto specialization = causticSpecialization(m_render);
    stageInfo.pSpecializationInfo = &specialization;

    VkComputePipelineCreateInfo pipelineInfo{};
    pipelineInfo.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    pipelineInfo.stage = stageInfo;
    pipelineInfo.layout = m_causticsPipelineLayout;

    if (m_devFuncs->vkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &m_causticsPipeline) != VK_SUCCESS) {
        qWarning("Failed to create caustics compute pipeline");
    }

    m_devFuncs->vkDestroyShaderModule(dev, shaderModule, nullptr);
    printf("  Caustics pipeline created (area-ratio method)\n");
}

void RayRenderer::scanCausticSources() {
    m_causticsActive = false;
    m_causticsNeedUpdate = true;
    if (!m_causticsPipeline) return;
    if (m_tlas == VK_NULL_HANDLE) {
        printf("  Caustics: no acceleration structure (no CSG primitives or instances), skipping\n");
        return;
    }
    // Note: floor is optional - caustics trace to any opaque geometry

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

    // Count refractive Bezier instances (dielectric teapots, etc.)
    int refractiveInstCount = 0;
    const auto& mats = m_materials.materials();
    for (size_t i = 0; i < m_instances.size(); i++) {
        const auto& inst = m_instances[i];
        if (inst.materialId < mats.size()) {
            const auto& mat = mats[inst.materialId];
            if (mat.type == 2 && mat.ior > 1.001f) {
                refractiveInstCount++;
                printf("  Caustics: refractive instance %zu (IOR=%.2f) at (%.1f, %.1f, %.1f)\n",
                       i, mat.ior, inst.posX, inst.posY, inst.posZ);
            }
        }
    }
    if (!m_instances.empty()) {
        printf("  Caustics: %d refractive instances out of %zu total\n",
               refractiveInstCount, m_instances.size());
    }

    // Count refractive mesh instances (dragon, tessellated patch instances)
    int refractiveMeshMats = 0;
    for (const auto& rec : m_meshInstances) {
        if (!rec.castsCaustics || !m_render.meshCaustics) continue;
        if (rec.materialId < mats.size() && mats[rec.materialId].type == 2 && mats[rec.materialId].ior > 1.001f) {
            refractiveMeshMats++;
            printf("  Caustics: refractive mesh instance %s (IOR=%.2f)\n", rec.name.c_str(), mats[rec.materialId].ior);
        }
    }

    if (!m_physics && refractiveCount + refractiveInstCount + refractiveMeshMats == 0) {
        printf("  Caustics: no refractive materials (IOR > 1.0), skipping pass\n");
        return;
    }
    if (!m_render.caustics) {
        printf("  Caustics: disabled by the scene's render directive\n");
        return;
    }

    m_causticsActive = true;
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
        const auto& root = m_meshBVHNodes[rec.rootNode];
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

    const auto* lamp = m_physics ? &m_physics->scene() : nullptr;
    const bool cacheable = lamp && lamp->bounds && m_policy.stable();
    if (!cacheable) m_sheetsValid = false;
    const uint64_t dirty = cacheable ? changedFootprint() : UINT64_MAX;
    if (!dirty && m_causticPasses && !m_causticsDecayPending) {
        m_causticsNeedUpdate = false;
        return;
    }

    // Drop moving history once motion stops, then converge a camera-independent map.
    if (m_policy.stable()) {
        if (m_causticsDecayPending) m_causticsNeedUpdate = true;
        if (!m_causticsNeedUpdate && m_causticPasses) return;
    }
    if (m_causticsWereMoving && !m_causticsDecayPending) m_causticsNeedUpdate = true;
    m_causticsWereMoving = m_causticsDecayPending;
    if (!m_causticsNeedUpdate && !m_causticsDecayPending && m_causticPasses >= 64) return;

    // Previous frame's eye pass read the hash; order that before this frame's writes
    VkMemoryBarrier warBarrier{};
    warBarrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    warBarrier.srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    warBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
    m_devFuncs->vkCmdPipelineBarrier(cmdBuf,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
        0, 1, &warBarrier, 0, nullptr, 0, nullptr);

    if (m_causticsNeedUpdate) {
        m_devFuncs->vkCmdFillBuffer(cmdBuf, m_causticHashBuffer, 0, VK_WHOLE_SIZE, 0);
        if (m_verifySheets)
            m_devFuncs->vkCmdFillBuffer(cmdBuf, m_causticSheetBuffer, m_sheetBytes, 48, 0);

        VkMemoryBarrier clearBarrier{};
        clearBarrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        clearBarrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        clearBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        m_devFuncs->vkCmdPipelineBarrier(cmdBuf,
            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            0, 1, &clearBarrier, 0, nullptr, 0, nullptr);

        m_causticPasses = 0;
        m_causticEffPasses = 0.0f;
        m_causticsNeedUpdate = false;
        m_causticsDecayPending = false;
    }

    // Sun direction: getDirection gives the direction TO the sun
    float sunDirX, sunDirY, sunDirZ;
    m_lights.sun.getDirection(sunDirX, sunDirY, sunDirZ);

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
    pc.dispersion = m_dispersion;
    pc.passIndex = m_causticPasses;
    pc.gridCenterX = m_causticGridCenter[0];
    pc.gridCenterY = m_causticGridCenter[1];
    pc.gridCenterZ = m_causticGridCenter[2];
    pc.gridExtent = m_causticGridExtent;
    pc.numMeshBVHNodes = m_meshBVHNodeCount;

    m_devFuncs->vkCmdBindPipeline(cmdBuf, VK_PIPELINE_BIND_POINT_COMPUTE, m_causticsPipeline);
    m_devFuncs->vkCmdBindDescriptorSets(cmdBuf, VK_PIPELINE_BIND_POINT_COMPUTE,
                                         m_causticsPipelineLayout, 0, 1, &m_causticsDescriptorSet, 0, nullptr);
    // While an object moves, keep a decayed history rather than starting from
    // nothing, and hold the grid still so consecutive passes agree.
    bool moving = m_causticsDecayPending;
    pc.decay = m_render.causticDecay;
    pc.jitterScale = moving || m_policy.stable() ? 0.0f : 1.0f;
    if (moving) {
        pc.mode = 2;
        m_devFuncs->vkCmdBindPipeline(cmdBuf, VK_PIPELINE_BIND_POINT_COMPUTE, m_causticsPipeline);
        m_devFuncs->vkCmdBindDescriptorSets(cmdBuf, VK_PIPELINE_BIND_POINT_COMPUTE,
                                             m_causticsPipelineLayout, 0, 1, &m_causticsDescriptorSet, 0, nullptr);
        m_devFuncs->vkCmdPushConstants(cmdBuf, m_causticsPipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT,
                                        0, sizeof(CausticsPushConstants), &pc);
        m_devFuncs->vkCmdDispatch(cmdBuf, 128, 128, 1);  // 2048^2 threads = CAUSTIC_HASH_CELLS

        VkMemoryBarrier decayBarrier{};
        decayBarrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        decayBarrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        decayBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        m_devFuncs->vkCmdPipelineBarrier(cmdBuf,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            0, 1, &decayBarrier, 0, nullptr, 0, nullptr);

        m_causticEffPasses *= m_render.causticDecay;
        m_causticsDecayPending = false;
    }

    // A scratch sheet must finish splatting before the next band writes.
    // Retained sheets have independent storage for every band and origin.
    pc.bands = pc.dispersion > 0 ? (m_physics ? m_physics->scene().bands : 3) : 1;
    const uint32_t sourceSamples = pc.lightRadius > 0 ? 4u : 1u;
    const uint32_t vertices = (pc.gridWidth+1)*(pc.gridHeight+1);
    m_sheetsValid = cacheable && VkDeviceSize(vertices)*48*pc.bands*sourceSamples <= m_sheetBytes;
    if (m_sheetsValid) {
        if (m_verifySheets) pc.decay = -1.f;
        m_sheetInstances = m_meshInstances;
        const auto& box = *lamp->bounds;
        pc.gridCenterX = box.min[0];
        pc.gridCenterY = box.min[1];
        pc.gridCenterZ = 8. / (box.max[0] - box.min[0]);
        pc.gridExtent = 8. / (box.max[1] - box.min[1]);
        pc.meshVertBase = uint32_t(dirty);
        pc.meshVertCount = uint32_t(dirty >> 32);
    }
    for (uint32_t pass = 0; pass < pc.bands * sourceSamples; ++pass) {
        // One-based offset distinguishes retained sheets from scratch.
        if (m_sheetsValid) pc.meshTriBase = 1 + vertices * pass;
        pc.band = pass / sourceSamples;
        pc.meshInstance = pass % sourceSamples; // shared slots in light-grid mode
        if (pass && !m_sheetsValid) {
            VkMemoryBarrier reuse{};
            reuse.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
            reuse.srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
            reuse.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
            m_devFuncs->vkCmdPipelineBarrier(cmdBuf, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &reuse, 0, nullptr, 0, nullptr);
        }
        // Pass 1: trace the (grid+1)^2 sheet vertices
        pc.mode = 0;
        m_devFuncs->vkCmdPushConstants(cmdBuf, m_causticsPipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT,
                                        0, sizeof(CausticsPushConstants), &pc);
        m_devFuncs->vkCmdDispatch(cmdBuf, (pc.gridWidth + 1 + 15) / 16, (pc.gridHeight + 1 + 15) / 16, 1);

        VkMemoryBarrier sheetBarrier{};
        sheetBarrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        sheetBarrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        sheetBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        m_devFuncs->vkCmdPipelineBarrier(cmdBuf,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            0, 1, &sheetBarrier, 0, nullptr, 0, nullptr);

        // Pass 2: splat the grid^2 sheet cells into the hash
        pc.mode = 1;
        m_devFuncs->vkCmdPushConstants(cmdBuf, m_causticsPipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT,
                                        0, sizeof(CausticsPushConstants), &pc);
        m_devFuncs->vkCmdDispatch(cmdBuf, (pc.gridWidth + 15) / 16, (pc.gridHeight + 15) / 16, 1);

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
            for (uint32_t i = 0; i < m_meshInstances.size(); i++) {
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

                pc.mode = 4;
                m_devFuncs->vkCmdPushConstants(cmdBuf, m_causticsPipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT,
                                                0, sizeof(CausticsPushConstants), &pc);
                m_devFuncs->vkCmdDispatch(cmdBuf, (range.triCount + 255) / 256, 1, 1);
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
    m_causticEffPasses += 1.0f;
}
#endif // FEATURE_GPU_CAUSTICS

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

    if (!m_vkCreateAccelerationStructureKHR || !m_vkGetAccelerationStructureBuildSizesKHR) {
        printf("Warning: Ray tracing functions not available\n");
        return;
    }
    printf("  Ray tracing functions loaded (VK_KHR_ray_query ready)\n");
}

void RayRenderer::buildAccelerationStructures() {
    if (!m_vkCreateAccelerationStructureKHR) {
        printf("  Skipping AS build - ray tracing not available\n");
        return;
    }

    const auto& prims = m_csgScene.primitives();
    if (prims.empty() && m_instances.empty()) {
        printf("  Skipping AS build - no geometry\n");
        return;
    }

    VkDevice dev = m_window->device();

    // Build AABBs for CSG primitives + Bezier instances
    // Layout: [0..numPrims-1] = CSG primitives, [numPrims..] = Bezier instances
    std::vector<VkAabbPositionsKHR> aabbs;
    aabbs.reserve(prims.size() + m_instances.size());

    // CSG primitive AABBs
    for (size_t i = 0; i < prims.size(); i++) {
        parametric::AABB box = m_csgScene.computePrimitiveAABB(static_cast<uint32_t>(i));

        VkAabbPositionsKHR aabb{};
        aabb.minX = box.min.x;
        aabb.minY = box.min.y;
        aabb.minZ = box.min.z;
        aabb.maxX = box.max.x;
        aabb.maxY = box.max.y;
        aabb.maxZ = box.max.z;
        aabbs.push_back(aabb);
    }

    // Bezier instance AABBs (transform local patch AABB to world space)
    const auto& bvhNodes = m_patchGroup.bvhNodes();
    if (!bvhNodes.empty() && !m_instances.empty()) {
        // Local AABB from patch BVH root
        const auto& root = bvhNodes[0];
        float lMinX = root.minX, lMinY = root.minY, lMinZ = root.minZ;
        float lMaxX = root.maxX, lMaxY = root.maxY, lMaxZ = root.maxZ;

        for (const auto& inst : m_instances) {
            // Transform 8 corners of local AABB to world space
            float corners[8][3] = {
                {lMinX, lMinY, lMinZ}, {lMaxX, lMinY, lMinZ},
                {lMinX, lMaxY, lMinZ}, {lMaxX, lMaxY, lMinZ},
                {lMinX, lMinY, lMaxZ}, {lMaxX, lMinY, lMaxZ},
                {lMinX, lMaxY, lMaxZ}, {lMaxX, lMaxY, lMaxZ}
            };

            float wMinX = 1e20f, wMinY = 1e20f, wMinZ = 1e20f;
            float wMaxX = -1e20f, wMaxY = -1e20f, wMaxZ = -1e20f;

            for (int c = 0; c < 8; c++) {
                // Scale
                float x = corners[c][0] * inst.scale;
                float y = corners[c][1] * inst.scale;
                float z = corners[c][2] * inst.scale;

                // Rotate XYZ (same order as shader)
                float cx = std::cos(inst.rotX), sx = std::sin(inst.rotX);
                float cy = std::cos(inst.rotY), sy = std::sin(inst.rotY);
                float cz = std::cos(inst.rotZ), sz = std::sin(inst.rotZ);

                // Rotate X
                float y1 = y * cx - z * sx;
                float z1 = y * sx + z * cx;
                y = y1; z = z1;
                // Rotate Y
                float x1 = x * cy + z * sy;
                z1 = -x * sy + z * cy;
                x = x1; z = z1;
                // Rotate Z
                x1 = x * cz - y * sz;
                y1 = x * sz + y * cz;
                x = x1; y = y1;

                // Translate
                x += inst.posX;
                y += inst.posY;
                z += inst.posZ;

                wMinX = std::min(wMinX, x); wMaxX = std::max(wMaxX, x);
                wMinY = std::min(wMinY, y); wMaxY = std::max(wMaxY, y);
                wMinZ = std::min(wMinZ, z); wMaxZ = std::max(wMaxZ, z);
            }

            VkAabbPositionsKHR aabb{};
            aabb.minX = wMinX; aabb.minY = wMinY; aabb.minZ = wMinZ;
            aabb.maxX = wMaxX; aabb.maxY = wMaxY; aabb.maxZ = wMaxZ;
            aabbs.push_back(aabb);
        }
    }

    // Create AABB buffer
    VkDeviceSize aabbBufferSize = sizeof(VkAabbPositionsKHR) * aabbs.size();
    createBuffer(aabbBufferSize,
        VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR |
        VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
        m_aabbBuffer, m_aabbBufferMemory);

    // Upload AABBs
    void* data;
    m_devFuncs->vkMapMemory(dev, m_aabbBufferMemory, 0, aabbBufferSize, 0, &data);
    memcpy(data, aabbs.data(), aabbBufferSize);
    m_devFuncs->vkUnmapMemory(dev, m_aabbBufferMemory);

    // Get AABB buffer device address
    VkBufferDeviceAddressInfo addrInfo{};
    addrInfo.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
    addrInfo.buffer = m_aabbBuffer;
    VkDeviceAddress aabbAddress = m_vkGetBufferDeviceAddressKHR(dev, &addrInfo);

    // BLAS geometry description
    VkAccelerationStructureGeometryKHR geometry{};
    geometry.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
    geometry.geometryType = VK_GEOMETRY_TYPE_AABBS_KHR;
    geometry.flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
    geometry.geometry.aabbs.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_AABBS_DATA_KHR;
    geometry.geometry.aabbs.data.deviceAddress = aabbAddress;
    geometry.geometry.aabbs.stride = sizeof(VkAabbPositionsKHR);

    // Get build sizes
    VkAccelerationStructureBuildGeometryInfoKHR buildInfo{};
    buildInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
    buildInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
    buildInfo.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
    buildInfo.geometryCount = 1;
    buildInfo.pGeometries = &geometry;

    uint32_t primitiveCount = static_cast<uint32_t>(aabbs.size());
    VkAccelerationStructureBuildSizesInfoKHR sizeInfo{};
    sizeInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
    m_vkGetAccelerationStructureBuildSizesKHR(dev, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
        &buildInfo, &primitiveCount, &sizeInfo);

    // Create BLAS buffer
    createBuffer(sizeInfo.accelerationStructureSize,
        VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR |
        VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
        m_blasBuffer, m_blasBufferMemory);

    // Create BLAS
    VkAccelerationStructureCreateInfoKHR createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR;
    createInfo.buffer = m_blasBuffer;
    createInfo.size = sizeInfo.accelerationStructureSize;
    createInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
    m_vkCreateAccelerationStructureKHR(dev, &createInfo, nullptr, &m_blas);

    // Create scratch buffer for build
    VkBuffer scratchBuffer;
    VkDeviceMemory scratchMemory;
    createBuffer(sizeInfo.buildScratchSize,
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
        scratchBuffer, scratchMemory);

    VkBufferDeviceAddressInfo scratchAddrInfo{};
    scratchAddrInfo.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
    scratchAddrInfo.buffer = scratchBuffer;
    VkDeviceAddress scratchAddress = m_vkGetBufferDeviceAddressKHR(dev, &scratchAddrInfo);

    // Build BLAS
    buildInfo.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
    buildInfo.dstAccelerationStructure = m_blas;
    buildInfo.scratchData.deviceAddress = scratchAddress;

    VkAccelerationStructureBuildRangeInfoKHR rangeInfo{};
    rangeInfo.primitiveCount = primitiveCount;
    rangeInfo.primitiveOffset = 0;
    rangeInfo.firstVertex = 0;
    rangeInfo.transformOffset = 0;
    const VkAccelerationStructureBuildRangeInfoKHR* pRangeInfo = &rangeInfo;

    // Execute build on command buffer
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

    m_vkCmdBuildAccelerationStructuresKHR(cmdBuf, 1, &buildInfo, &pRangeInfo);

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
    m_devFuncs->vkQueueSubmit(m_window->graphicsQueue(), 1, &submitInfo, fence);
    m_devFuncs->vkWaitForFences(dev, 1, &fence, VK_TRUE, UINT64_MAX);

    // Cleanup
    m_devFuncs->vkDestroyFence(dev, fence, nullptr);
    m_devFuncs->vkFreeCommandBuffers(dev, m_window->graphicsCommandPool(), 1, &cmdBuf);
    m_devFuncs->vkDestroyBuffer(dev, scratchBuffer, nullptr);
    m_devFuncs->vkFreeMemory(dev, scratchMemory, nullptr);

    printf("  Built BLAS: %zu CSG + %zu instances = %zu AABBs, %.1f KB\n",
           prims.size(), m_instances.size(), aabbs.size(),
           sizeInfo.accelerationStructureSize / 1024.0f);

    // Build TLAS with single instance referencing BLAS
    // Get BLAS device address
    VkAccelerationStructureDeviceAddressInfoKHR blasAddrInfo{};
    blasAddrInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR;
    blasAddrInfo.accelerationStructure = m_blas;
    VkDeviceAddress blasAddress = m_vkGetAccelerationStructureDeviceAddressKHR(dev, &blasAddrInfo);

    // Create instance (identity transform, all primitives in world space)
    VkAccelerationStructureInstanceKHR instance{};
    // Identity transform (3x4 row-major)
    instance.transform.matrix[0][0] = 1.0f;
    instance.transform.matrix[1][1] = 1.0f;
    instance.transform.matrix[2][2] = 1.0f;
    instance.instanceCustomIndex = 0;
    instance.mask = 0xFF;
    instance.instanceShaderBindingTableRecordOffset = 0;
    instance.flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
    instance.accelerationStructureReference = blasAddress;

    // Create instance buffer
    VkBuffer instanceBuffer;
    VkDeviceMemory instanceBufferMemory;
    VkDeviceSize instanceBufferSize = sizeof(VkAccelerationStructureInstanceKHR);
    createBuffer(instanceBufferSize,
        VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR |
        VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
        instanceBuffer, instanceBufferMemory);

    // Upload instance
    m_devFuncs->vkMapMemory(dev, instanceBufferMemory, 0, instanceBufferSize, 0, &data);
    memcpy(data, &instance, instanceBufferSize);
    m_devFuncs->vkUnmapMemory(dev, instanceBufferMemory);

    // Get instance buffer device address
    VkBufferDeviceAddressInfo instanceAddrInfo{};
    instanceAddrInfo.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
    instanceAddrInfo.buffer = instanceBuffer;
    VkDeviceAddress instanceAddress = m_vkGetBufferDeviceAddressKHR(dev, &instanceAddrInfo);

    // TLAS geometry description
    VkAccelerationStructureGeometryKHR tlasGeometry{};
    tlasGeometry.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
    tlasGeometry.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
    tlasGeometry.flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
    tlasGeometry.geometry.instances.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
    tlasGeometry.geometry.instances.arrayOfPointers = VK_FALSE;
    tlasGeometry.geometry.instances.data.deviceAddress = instanceAddress;

    // Get TLAS build sizes
    VkAccelerationStructureBuildGeometryInfoKHR tlasBuildInfo{};
    tlasBuildInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
    tlasBuildInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
    tlasBuildInfo.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
    tlasBuildInfo.geometryCount = 1;
    tlasBuildInfo.pGeometries = &tlasGeometry;

    uint32_t instanceCount = 1;
    VkAccelerationStructureBuildSizesInfoKHR tlasSizeInfo{};
    tlasSizeInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
    m_vkGetAccelerationStructureBuildSizesKHR(dev, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
        &tlasBuildInfo, &instanceCount, &tlasSizeInfo);

    // Create TLAS buffer
    createBuffer(tlasSizeInfo.accelerationStructureSize,
        VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR |
        VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
        m_tlasBuffer, m_tlasBufferMemory);

    // Create TLAS
    VkAccelerationStructureCreateInfoKHR tlasCreateInfo{};
    tlasCreateInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR;
    tlasCreateInfo.buffer = m_tlasBuffer;
    tlasCreateInfo.size = tlasSizeInfo.accelerationStructureSize;
    tlasCreateInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
    m_vkCreateAccelerationStructureKHR(dev, &tlasCreateInfo, nullptr, &m_tlas);

    // Create scratch buffer for TLAS build
    VkBuffer tlasScratchBuffer;
    VkDeviceMemory tlasScratchMemory;
    createBuffer(tlasSizeInfo.buildScratchSize,
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
        tlasScratchBuffer, tlasScratchMemory);

    VkBufferDeviceAddressInfo tlasScratchAddrInfo{};
    tlasScratchAddrInfo.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
    tlasScratchAddrInfo.buffer = tlasScratchBuffer;
    VkDeviceAddress tlasScratchAddress = m_vkGetBufferDeviceAddressKHR(dev, &tlasScratchAddrInfo);

    // Build TLAS
    tlasBuildInfo.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
    tlasBuildInfo.dstAccelerationStructure = m_tlas;
    tlasBuildInfo.scratchData.deviceAddress = tlasScratchAddress;

    VkAccelerationStructureBuildRangeInfoKHR tlasRangeInfo{};
    tlasRangeInfo.primitiveCount = instanceCount;
    tlasRangeInfo.primitiveOffset = 0;
    tlasRangeInfo.firstVertex = 0;
    tlasRangeInfo.transformOffset = 0;
    const VkAccelerationStructureBuildRangeInfoKHR* pTlasRangeInfo = &tlasRangeInfo;

    // Execute TLAS build
    m_devFuncs->vkAllocateCommandBuffers(dev, &allocInfo, &cmdBuf);
    m_devFuncs->vkBeginCommandBuffer(cmdBuf, &beginInfo);
    m_vkCmdBuildAccelerationStructuresKHR(cmdBuf, 1, &tlasBuildInfo, &pTlasRangeInfo);
    m_devFuncs->vkEndCommandBuffer(cmdBuf);

    m_devFuncs->vkCreateFence(dev, &fenceInfo, nullptr, &fence);
    m_devFuncs->vkQueueSubmit(m_window->graphicsQueue(), 1, &submitInfo, fence);
    m_devFuncs->vkWaitForFences(dev, 1, &fence, VK_TRUE, UINT64_MAX);

    // Cleanup TLAS build resources
    m_devFuncs->vkDestroyFence(dev, fence, nullptr);
    m_devFuncs->vkFreeCommandBuffers(dev, m_window->graphicsCommandPool(), 1, &cmdBuf);
    m_devFuncs->vkDestroyBuffer(dev, tlasScratchBuffer, nullptr);
    m_devFuncs->vkFreeMemory(dev, tlasScratchMemory, nullptr);
    m_devFuncs->vkDestroyBuffer(dev, instanceBuffer, nullptr);
    m_devFuncs->vkFreeMemory(dev, instanceBufferMemory, nullptr);

    printf("  Built TLAS: 1 instance, %.1f KB\n",
           tlasSizeInfo.accelerationStructureSize / 1024.0f);
}

void RayRenderer::recordComputeCommands(VkCommandBuffer cmdBuf) {
    QSize sz = m_window->swapChainImageSize();

    if (m_needsImageTransition) {
        // Output image transition
        transitionImageLayout(cmdBuf, m_storageImage,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
            0, VK_ACCESS_SHADER_WRITE_BIT,
            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
        // Accumulation image transition
        transitionImageLayout(cmdBuf, m_accumImage,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
            0, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
        // History images: transition, then clear so every pixel starts with age 0
        VkImage historyImages[3] = {m_accumImageB, m_auxImage[0], m_auxImage[1]};
        VkClearColorValue zero{};
        VkImageSubresourceRange whole{};
        whole.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        whole.levelCount = 1;
        whole.layerCount = 1;
        for (VkImage img : historyImages) {
            transitionImageLayout(cmdBuf, img,
                VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                0, VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
            m_devFuncs->vkCmdClearColorImage(cmdBuf, img, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &whole);
        }
        VkMemoryBarrier clearBarrier{};
        clearBarrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        clearBarrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        clearBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        m_devFuncs->vkCmdPipelineBarrier(cmdBuf, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                         0, 1, &clearBarrier, 0, nullptr, 0, nullptr);
        m_needsImageTransition = false;
    }

    // Last frame's history writes must be visible before this frame reads them
    {
        VkMemoryBarrier frameBarrier{};
        frameBarrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        frameBarrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        frameBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        m_devFuncs->vkCmdPipelineBarrier(cmdBuf, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                         0, 1, &frameBarrier, 0, nullptr, 0, nullptr);
    }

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
            m_gpuMsSum += m_gpuFrameMs;
            m_gpuMsCount++;
        }
    }
    if (pool) {
        m_devFuncs->vkCmdResetQueryPool(cmdBuf, pool, 0, 2);
        m_devFuncs->vkCmdWriteTimestamp(cmdBuf, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, pool, 0);
        m_timestampWritten[slot] = true;
    }

    if (m_meshDirty && m_causticsActive) updateCausticGridBounds();
    uploadMeshInstances(cmdBuf);
#if FEATURE_GPU_CAUSTICS
    // One photon batch per frame, accumulated into the caustic hash
    recordCausticsPass(cmdBuf);
#endif

    m_devFuncs->vkCmdBindPipeline(cmdBuf, VK_PIPELINE_BIND_POINT_COMPUTE, m_computePipeline);
    m_devFuncs->vkCmdBindDescriptorSets(cmdBuf, VK_PIPELINE_BIND_POINT_COMPUTE,
        m_pipelineLayout, 0, 1, &m_descriptorSet, 0, nullptr);

    RayPushConstants pc{};
    pc.width = m_traceSize.width();
    pc.height = m_traceSize.height();
    pc.numPatches = m_patchGroup.subPatchCount();
    pc.numBVHNodes = m_patchGroup.bvhNodeCount();
    pc.frameIndex = m_policy.stable() ? 0 : m_frameIndex;

    m_camera.getPosition(pc.camPosX, pc.camPosY, pc.camPosZ);
    pc.camTargetX = m_camera.targetX;
    pc.camTargetY = m_camera.targetY;
    pc.camTargetZ = m_camera.targetZ;
    pc.numInstances = static_cast<uint32_t>(m_instances.size());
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
    pc.qualityLevel = m_policy.immediate ? 0 : m_qualityLevel;
    pc.updateGI = 0;
    if (m_field.clear) m_field.frame = 0;
    if (m_field.clear || m_field.relight) m_field.glassFrame = 0;
    pc.numMeshBVHNodes = m_meshBVHNodeCount;
    pc.causticPasses = m_field.room ? m_field.glassFrame : static_cast<uint32_t>(m_causticEffPasses * 256.0f + 0.5f);

    m_devFuncs->vkCmdPushConstants(cmdBuf, m_pipelineLayout,
        VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(RayPushConstants), &pc);

    // Previous camera for temporal reprojection. On the first frame after a
    // (re)start there is no history; the current camera projects to identity.
    {
        float cur[6] = {pc.camPosX, pc.camPosY, pc.camPosZ, pc.camTargetX, pc.camTargetY, pc.camTargetZ};
        if (!m_prevCamValid) { memcpy(m_prevCam, cur, sizeof(cur)); m_prevCamValid = true; }
        struct { float prevPos[4]; float prevTarget[4]; uint32_t parity, totalFrames, historyCap, immediate; float projector[4]; uint32_t source, lensSampling, lensSamples, flags, fieldFrame; } hist{};
        hist.flags = m_field.flags(getenv("RAY_FIELD_DUMP") != nullptr);
        hist.fieldFrame = m_field.frame;
        memcpy(hist.prevPos, m_prevCam, 3 * sizeof(float));
        memcpy(hist.prevTarget, m_prevCam + 3, 3 * sizeof(float));
        hist.prevPos[3] = m_camera.filmScale;
        hist.prevTarget[3] = m_render.focusDistance;
        hist.projector[3] = m_render.aperture * .5f;
        hist.lensSampling = uint32_t(m_render.lensSampling);
        hist.lensSamples = m_render.lensSamples;
        hist.source = m_physics ? m_physics->scene().sourcePrimitive : UINT32_MAX;
        if (m_physics) {
            const auto& s = m_physics->scene();
            hist.projector[0] = s.apertureX;
            hist.projector[1] = s.apertureY;
            hist.projector[2] = s.pitch;
        }
        hist.parity = m_historyParity;
        hist.totalFrames = m_field.room ? m_field.frame : m_policy.stable() ? 0 : m_totalFrames;
        // Short memory while something moves; none at all with temporal off
        hist.historyCap = (m_frameIndex == 0) ? (m_render.temporal ? m_render.historyCap : 0u) : 1000000u;
        if (m_resetHistory || m_field.clear || m_field.coverage || m_policy.stable()) hist.historyCap = 0;
        m_resetHistory = false;
        hist.immediate = m_policy.immediate || m_policy.stable() ? 1u : 0u;

        updateStorage(m_devFuncs,cmdBuf,m_cameraHistoryBuffer,sizeof(hist),&hist);
        memcpy(m_prevCam, cur, sizeof(cur));
        m_historyParity ^= 1u;
    }

    recordField(cmdBuf, pc);
    uint32_t groupCountX = (pc.width + 15) / 16;
    uint32_t groupCountY = (pc.height + 15) / 16;
    m_devFuncs->vkCmdDispatch(cmdBuf, groupCountX, groupCountY, 1);

    if (pool) {
        m_devFuncs->vkCmdWriteTimestamp(cmdBuf, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, pool, 1);
    }

    // Barriers and blit to swapchain
    VkImageMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    barrier.image = m_storageImage;
    barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    barrier.subresourceRange.levelCount = 1;
    barrier.subresourceRange.layerCount = 1;

    m_devFuncs->vkCmdPipelineBarrier(cmdBuf,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
        0, 0, nullptr, 0, nullptr, 1, &barrier);

    VkImage swapchainImage = m_window->swapChainImage(m_window->currentSwapChainImageIndex());

    VkImageMemoryBarrier swapBarrier{};
    swapBarrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    swapBarrier.srcAccessMask = 0;
    swapBarrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    swapBarrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    swapBarrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    swapBarrier.image = swapchainImage;
    swapBarrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    swapBarrier.subresourceRange.levelCount = 1;
    swapBarrier.subresourceRange.layerCount = 1;

    m_devFuncs->vkCmdPipelineBarrier(cmdBuf,
        VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
        0, 0, nullptr, 0, nullptr, 1, &swapBarrier);

    VkImageBlit blit{};
    blit.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    blit.srcSubresource.layerCount = 1;
    blit.srcOffsets[1] = {m_traceSize.width(), m_traceSize.height(), 1};
    blit.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    blit.dstSubresource.layerCount = 1;
    blit.dstOffsets[1] = {static_cast<int32_t>(sz.width()), static_cast<int32_t>(sz.height()), 1};

    m_devFuncs->vkCmdBlitImage(cmdBuf,
        m_storageImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        swapchainImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        1, &blit, m_traceSize == sz ? VK_FILTER_NEAREST : VK_FILTER_LINEAR);

    swapBarrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    swapBarrier.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT;
    swapBarrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    swapBarrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

    m_devFuncs->vkCmdPipelineBarrier(cmdBuf,
        VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
        0, 0, nullptr, 0, nullptr, 1, &swapBarrier);

    barrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    barrier.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_GENERAL;

    m_devFuncs->vkCmdPipelineBarrier(cmdBuf,
        VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        0, 0, nullptr, 0, nullptr, 1, &barrier);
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
    auto& transform=m_meshInstances[index].xform;
    transform.px=x;
    transform.py=y;
    transform.pz=z;
    m_meshDirty = true;
    m_causticsDecayPending=true;
    markCameraMotion();
    return true;
}

void RayRenderer::rotateFirstMeshInstance(float ax, float ay, float az, float degrees) {
    if (m_meshInstances.empty()) return;
    auto& rec = m_meshInstances.front();
    rec.xform.rotateWorld(ax, ay, az, degrees * 3.14159265f / 180.0f);
    m_meshDirty = true;
    m_policy.motion(m_frameTimer.elapsed());
    m_frameIndex = 0;               // Restart accumulation
    m_causticsDecayPending = true;  // Fade the caustic history rather than dropping it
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
    createBuffer(m_field.bytes(),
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
    if (m_field.clear) {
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
        const auto meshes = pc.numMeshBVHNodes;
        pc.numMeshBVHNodes = 0;
        pc.updateGI = 1;
        m_devFuncs->vkCmdPushConstants(cmdBuf, m_pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
        m_devFuncs->vkCmdDispatchIndirect(cmdBuf, m_gaussianBuffer, 0);
        sync(indirect | compute, VK_ACCESS_INDIRECT_COMMAND_READ_BIT | readWrite, transfer | compute,
             VK_ACCESS_TRANSFER_WRITE_BIT | readWrite);
        m_devFuncs->vkCmdFillBuffer(cmdBuf, m_gaussianBuffer, 0, 4, 0);
        m_devFuncs->vkCmdFillBuffer(cmdBuf, m_gaussianBuffer, 12, 20, 0);
        pc.numMeshBVHNodes = meshes;
        pc.updateGI = 0;
        m_devFuncs->vkCmdPushConstants(cmdBuf, m_pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
    }
    sync(transfer, VK_ACCESS_TRANSFER_WRITE_BIT, compute, readWrite);

    if (m_field.room) {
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

    // Upload BVH-reordered root indices (or original roots if no BVH)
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
    } else if (!roots.empty()) {
        m_devFuncs->vkMapMemory(dev, m_csgRootBufferMemory, 0, rootSize, 0, &data);
        memcpy(data, roots.data(), roots.size() * sizeof(uint32_t));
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

void RayRenderer::createBuffer(VkDeviceSize size, VkBufferUsageFlags usage,
                                   VkMemoryPropertyFlags properties,
                                   VkBuffer& buffer, VkDeviceMemory& memory) {
    VkDevice dev = m_window->device();

    VkBufferCreateInfo bufferInfo{};
    bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bufferInfo.size = size;
    bufferInfo.usage = usage;
    bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    if (m_devFuncs->vkCreateBuffer(dev, &bufferInfo, nullptr, &buffer) != VK_SUCCESS) {
        qFatal("Failed to create buffer");
    }

    VkMemoryRequirements memRequirements;
    m_devFuncs->vkGetBufferMemoryRequirements(dev, buffer, &memRequirements);

    VkMemoryAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = memRequirements.size;
    allocInfo.memoryTypeIndex = findMemoryType(memRequirements.memoryTypeBits, properties);

    if (m_devFuncs->vkAllocateMemory(dev, &allocInfo, nullptr, &memory) != VK_SUCCESS) {
        qFatal("Failed to allocate buffer memory");
    }

    m_devFuncs->vkBindBufferMemory(dev, buffer, memory, 0);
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

VkImageView RayRenderer::createImageView(VkImage image, VkFormat format) {
    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = image;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = format;
    viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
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

bool RayRenderer::saveScreenshot(const QString& filename) {
    VkDevice dev = m_window->device();
    uint32_t width = m_window->swapChainImageSize().width();
    uint32_t height = m_window->swapChainImageSize().height();

    // Wait for any in-flight rendering to complete
    m_devFuncs->vkDeviceWaitIdle(dev);

    // Create staging buffer
    const auto dumpPath = qEnvironmentVariable("RAY_FIELD_DUMP");
    const VkDeviceSize imageBytes = VkDeviceSize(width) * height * 4;
    const VkDeviceSize verifySize = m_verifySheets && m_sheetsValid ? 48 : 0;
    const VkDeviceSize bufferSize = imageBytes + (dumpPath.isEmpty() ? 0 : m_field.bytes() + verifySize);
    VkBuffer stagingBuffer;
    VkDeviceMemory stagingMemory;
    createBuffer(bufferSize, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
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

    // Transition storage image for transfer (it's in GENERAL layout)
    transitionImageLayout(cmdBuf, m_storageImage,
                          VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                          VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                          VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);

    // Copy image to buffer
    VkBufferImageCopy region{};
    region.bufferOffset = 0;
    region.bufferRowLength = 0;
    region.bufferImageHeight = 0;
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.mipLevel = 0;
    region.imageSubresource.baseArrayLayer = 0;
    region.imageSubresource.layerCount = 1;
    region.imageOffset = {0, 0, 0};
    region.imageExtent = {width, height, 1};

    m_devFuncs->vkCmdCopyImageToBuffer(cmdBuf, m_storageImage,
                                        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                        stagingBuffer, 1, &region);

    if (!dumpPath.isEmpty()) {
        VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        m_devFuncs->vkCmdPipelineBarrier(cmdBuf, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &barrier, 0, nullptr, 0, nullptr);
        VkBufferCopy copy{0, imageBytes, m_field.bytes()};
        m_devFuncs->vkCmdCopyBuffer(cmdBuf, m_gaussianBuffer, stagingBuffer, 1, &copy);
        if (verifySize) {
            VkBufferCopy counters{m_sheetBytes, imageBytes + m_field.bytes(), verifySize};
            m_devFuncs->vkCmdCopyBuffer(cmdBuf, m_causticSheetBuffer, stagingBuffer, 1, &counters);
        }
    }

    // Transition back to general
    transitionImageLayout(cmdBuf, m_storageImage,
                          VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL,
                          VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                          VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);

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
    QImage image(width, height, QImage::Format_RGBA8888);
    memcpy(image.bits(), data, imageBytes);
    if (!dumpPath.isEmpty()) {
        if (verifySize) {
            auto counters = reinterpret_cast<const uint32_t*>(static_cast<const char*>(data) + imageBytes + m_field.bytes());
            printf("Photon verification: %u reused, %u mismatches\n", counters[7], counters[11]);
        }
        QFile dump(dumpPath);
        if (!dump.open(QIODevice::WriteOnly) ||
            dump.write(static_cast<const char*>(data) + imageBytes, m_field.bytes()) != qint64(m_field.bytes()))
            qWarning("Failed to save light field dump");
    }

    m_devFuncs->vkUnmapMemory(dev, stagingMemory);

    // Cleanup
    m_devFuncs->vkDestroyCommandPool(dev, cmdPool, nullptr);
    m_devFuncs->vkDestroyBuffer(dev, stagingBuffer, nullptr);
    m_devFuncs->vkFreeMemory(dev, stagingMemory, nullptr);

    if (m_traceSize.isValid() && m_traceSize != image.size()) {
        image = image.copy(QRect(QPoint(0, 0), m_traceSize))
                     .scaled(image.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }
    return image.save(filename);
}

// RayWindow implementation

QVulkanWindowRenderer* RayWindow::createRenderer() {
    m_renderer = new RayRenderer(this, m_scenePath, std::move(m_scene));
    m_renderer->configureFrames(m_policy, !m_screenshotFilename.isEmpty(), m_screenshotWaitFrames);
    m_renderer->setAutoSpin(m_spinOnStart);
    m_renderer->setAutoOrbit(m_orbitOnStart);
    m_renderer->setFixedCausticGrid(m_causticGrid);
    m_renderer->setDispersion(m_initialDispersion);
    return m_renderer;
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
    m_lastMousePos = event->position();
    if (event->button() == Qt::MiddleButton) {
        drag = event->modifiers().testFlag(Qt::ShiftModifier) ? Drag::Pan : Drag::Orbit;
    } else if (event->button() == Qt::RightButton) {
        drag = Drag::Ground;
    } else if (event->button() == Qt::LeftButton) {
        drag = pointerRay(m_lastMousePos, true) ? Drag::Grab : Drag::Orbit;
        requestUpdate();
    }
}

void RayWindow::mouseReleaseEvent(QMouseEvent* event) {
    if (event->buttons() != Qt::NoButton)
        return;
    if (m_renderer && m_renderer->physics())
        m_renderer->physics()->release();
    drag = Drag::None;
}

void RayWindow::focusOutEvent(QFocusEvent* event) {
    if (m_renderer && m_renderer->physics())
        m_renderer->physics()->release();
    drag = Drag::None;
    QVulkanWindow::focusOutEvent(event);
}

void RayWindow::mouseMoveEvent(QMouseEvent* event) {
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
        m_renderer->camera().zoom(delta);
        m_renderer->markCameraMotion();
    }
}

bool RayRenderer::fieldKey(int key) {
    // Physics scenes own their unmodified keys. Do not steal a binding.
    if (m_physics && key != Qt::Key_F8 && key != Qt::Key_F9) return false;
    if (key == Qt::Key_F9) {
        m_field.bounce = !m_field.bounce;
        m_field.coverage = m_field.flux = false;
    } else if (key == Qt::Key_F8 || key == Qt::Key_G) {
        m_field.bounce = false;
        m_field.coverage = !m_field.coverage;
        m_field.flux = false;
    } else if (key == Qt::Key_C) {
        m_field.clear = true;
    } else if (m_field.room && key == Qt::Key_Home) {
        m_camera = m_initialCamera;
    } else if (m_field.room && key == Qt::Key_R) {
        m_field.polished = !m_field.polished;
    } else if (m_field.room && key == Qt::Key_M) {
        m_field.shifted = !m_field.shifted;
        m_field.relight = true;
    } else if (m_field.room && key == Qt::Key_V) {
        m_field.bounce = false;
        m_field.flux = !m_field.flux;
        m_field.coverage = false;
    } else
        return false;
    m_resetHistory = true;
    m_frameIndex = 0;
    m_window->requestUpdate();
    return true;
}

void RayWindow::keyPressEvent(QKeyEvent* event) {
    if (m_renderer && event->modifiers() == Qt::NoModifier && !event->isAutoRepeat() &&
        m_renderer->fieldKey(event->key())) return;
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

    // While spinning, accumulation restarts every frame; count rendered frames instead
    uint32_t framesDone = m_renderer->captureProgress();
    if (framesDone >= m_screenshotWaitFrames) {
        printf("Frames: %u, GPU %.1f ms/frame average, caustic grid %ux%u, caustic history %.1f passes\n", m_renderer->totalFrames(),
               m_renderer->averageGpuFrameMs(), m_renderer->causticPhotonGrid(), m_renderer->causticPhotonGrid(), m_renderer->causticEffPasses());
        // Take screenshot
        if (m_renderer->saveScreenshot(m_screenshotFilename)) {
            QString absPath = QFileInfo(m_screenshotFilename).absoluteFilePath();
            printf("Saved screenshot: %s\n", qPrintable(absPath));
        } else {
            fprintf(stderr, "Failed to save screenshot\n");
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
    m_camera = {};
    m_camera.filmScale = 24.f / m_render.focalLength;
    m_camera.distance = m_physics->scene().view == "close" ? 5.9f : 8.7f;
    m_camera.elevation = .12f;
    m_camera.azimuth = 0;
    m_camera.targetY = -.16f;
}

void RayRenderer::initPhysics(const parametric::PhysicsScene& scene) {
    m_physics = std::make_unique<PhysicsWorld>(scene);
    m_autoSpin = false;
    resetPhysicsCamera();
    for (const auto& [name, mesh] : m_physics->meshes())
        m_bodyMeshes[name] = appendLocalMesh(mesh);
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
    if (ok && (op == "restart" || op == "reset")) m_trackTime = 0;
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
