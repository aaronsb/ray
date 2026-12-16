#pragma once

// Ray - Bezier Patch Ray Tracer
// Direct ray tracing of parametric surfaces (no tessellation)

#include "frame_policy.h"
#include "physics.h"
#include <QJsonArray>
#include <QVector3D>
#include <QVulkanWindow>
#include <QElapsedTimer>
#include <QString>
#include <vector>
#include <memory>
#include "../../parametric/bezier/patch_group.h"
#include "../../parametric/mesh/tessellate.h"
#include "../../parametric/mesh/tri_bvh.h"
#include "../../parametric/transform.h"
#include <string>
#include "../../parametric/csg/csg.h"
#include "../../parametric/csg/csg_bvh.h"
#include "../../parametric/materials/material.h"
#include "../../parametric/lights/lights.h"
#include "../../parametric/scene/scene_loader.h"
#include "light_field.h"

using parametric::BezierInstance;
using parametric::BezierPatchGroup;
using parametric::Patch;
using parametric::SubPatch;
using parametric::BVHNode;
using parametric::CSGScene;
using parametric::CSGPrimitive;
using parametric::CSGTransform;
using parametric::CSGNode;
using parametric::Material;
using parametric::MaterialLibrary;
using parametric::CSGBVH;
using parametric::CSGBVHNode;
using parametric::Light;
using parametric::LightList;
using parametric::FloorSettings;
using parametric::BackgroundSettings;

// Push constants matching ray.comp
// Push constants - 128 bytes (aligned to 16)
// IMPORTANT: Must match shader layout exactly!
struct RayPushConstants {
    // Row 0: 16 bytes
    uint32_t width;
    uint32_t height;
    uint32_t numPatches;
    uint32_t numBVHNodes;
    // Row 1: 16 bytes
    float camPosX, camPosY, camPosZ;
    uint32_t frameIndex;
    // Row 2: 16 bytes
    float camTargetX, camTargetY, camTargetZ;
    uint32_t numInstances;
    // Row 3: 16 bytes
    uint32_t numCSGPrimitives;
    uint32_t numCSGNodes;
    uint32_t numCSGRoots;
    uint32_t numCSGBVHNodes;
    // Row 4: 16 bytes
    uint32_t numMaterials;
    uint32_t numLights;
    float sunAngularRadius;
    uint32_t floorEnabled;
    // Row 5: 16 bytes
    float floorY;
    uint32_t floorMaterialId;
    uint32_t numEmissiveLights;
    uint32_t numSpotLights;
    // Row 6: 16 bytes
    float bgR, bgG, bgB;
    float skyAmbient;
    // Row 7: 16 bytes
    uint32_t qualityLevel;  // 0=Draft, 1=Preview, 2=Final
    uint32_t updateGI;     // 0 display, otherwise light-field pass
    uint32_t numMeshBVHNodes;  // Tessellated mesh BVH (0 = no meshes)
    uint32_t causticPasses;    // Effective sheet passes in the caustic hash, 8.8 fixed point
};

// Simple orbit camera
struct RayCamera {
    float filmScale = .8f;
    float distance = 18.0f;
    float azimuth = 0.3f;
    float elevation = 0.5f;
    float targetX = 0.0f;
    float targetY = 1.0f;
    float targetZ = 0.0f;

    void rotate(float dAzimuth, float dElevation) {
        azimuth += dAzimuth;
        elevation += dElevation;
        elevation = std::clamp(elevation, -1.5f, 1.5f);
    }

    QVector3D forward() const {
        return {-std::sin(azimuth) * std::cos(elevation), -std::sin(elevation),
                -std::cos(azimuth) * std::cos(elevation)};
    }
    QVector3D right() const { return {std::cos(azimuth), 0, -std::sin(azimuth)}; }
    QVector3D up() const { return QVector3D::crossProduct(right(), forward()); }
    void screenPan(float dx, float dy, float height) {
        auto delta = (up() * dy - right() * dx) * (filmScale * distance / height);
        targetX += delta.x();
        targetY += delta.y();
        targetZ += delta.z();
    }
    void zoom(float delta) {
        distance *= std::exp(-delta * .1f);
        distance = std::clamp(distance, 1.0f, 50.0f);
    }

    // Drag in the ground plane or constrain movement to world Y.
    void pan(float dx, float dy, bool vertical = false) {
        const float speed = distance * 0.01f;
        if (vertical) {
            targetY -= dy * speed;
            return;
        }
        // Forward vector (from camera to target, in XZ plane)
        float forwardX = -std::sin(azimuth);
        float forwardZ = -std::cos(azimuth);

        // Right vector (perpendicular to forward, in XZ plane)
        float rightX = std::cos(azimuth);
        float rightZ = -std::sin(azimuth);

        targetX += (rightX * dx - forwardX * dy) * speed;
        targetZ += (rightZ * dx - forwardZ * dy) * speed;
    }

    void getPosition(float& x, float& y, float& z) const {
        x = targetX + distance * std::cos(elevation) * std::sin(azimuth);
        y = targetY + distance * std::sin(elevation);
        z = targetZ + distance * std::cos(elevation) * std::cos(azimuth);
    }

    bool operator==(const RayCamera& other) const {
        return filmScale == other.filmScale && distance == other.distance && azimuth == other.azimuth &&
               elevation == other.elevation && targetX == other.targetX &&
               targetY == other.targetY && targetZ == other.targetZ;
    }
    bool operator!=(const RayCamera& other) const { return !(*this == other); }
};

class RayRenderer : public QVulkanWindowRenderer {
public:
    explicit RayRenderer(QVulkanWindow* window,
                         const QString& scenePath, std::unique_ptr<parametric::SceneData> scene);

    void initResources() override;
    void initSwapChainResources() override;
    void releaseSwapChainResources() override;
    void releaseResources() override;
    void startNextFrame() override;

    bool fieldKey(int key);
    RayCamera& camera() { return m_camera; }
    float fps() const { return m_fps; }
    uint32_t frameIndex() const { return m_frameIndex; }
    void setLens(float focalLength, float focusDistance, float aperture) {
        m_render.focalLength = focalLength;
        m_render.focusDistance = focusDistance;
        m_render.aperture = aperture;
        m_camera.filmScale = 24.f / focalLength;
        m_resetHistory = true;
        markCameraMotion();
    }
    void setRenderMode(RenderMode mode) {
        m_policy.mode = mode;
        m_causticsNeedUpdate = true;
        m_frameIndex = 0;
        m_resetHistory = true;
        m_window->requestUpdate();
    }
    void configureFrames(FramePolicy policy, bool screenshot, uint32_t captureFrames = 0) {
        m_captureFrames = captureFrames;
        m_policy = policy;
        m_capturePending = screenshot;
    }
    uint32_t captureProgress() const {
        return hasPhysics() || hasTracks() || autoSpin() || autoOrbit() ? totalFrames() : frameIndex();
    }
    void finishCapture() {
        m_capturePending = false;
        m_window->requestUpdate();
    }
    void markCameraMotion() {
        m_policy.motion(m_frameTimer.elapsed());
        m_frameIndex = 0;
        m_window->requestUpdate();
    }
    void setDispersion(float value) {
        m_resetHistory = true;
        m_sheetsValid = false;
        m_dispersion = value;
        m_causticsNeedUpdate = true;
        m_frameIndex = 0;
        m_window->requestUpdate();
    }
    float dispersion() const { return m_dispersion; }


    // In-engine object editing (mesh instances)
    bool moveMesh(int index, float x, float y, float z);
    void rotateFirstMeshInstance(float ax, float ay, float az, float degrees);  // world-space axis
    void setAutoSpin(bool on) { m_autoSpin = on; m_window->requestUpdate(); }
    void setAutoOrbit(bool on) { m_autoOrbit = on; m_window->requestUpdate(); }
    bool autoOrbit() const { return m_autoOrbit; }
    void setFixedCausticGrid(uint32_t grid, bool fromCli = true) {  // 0 = adaptive
        if (fromCli) m_causticGridFromCli = (grid != 0);
        m_causticBatchAdaptive = (grid == 0);
        if (grid) m_causticPhotonGrid = std::min(grid, CAUSTIC_MAX_GRID);
    }
    bool autoSpin() const { return m_autoSpin; }
    uint32_t totalFrames() const { return m_totalFrames; }
    float gpuFrameMs() const { return m_gpuFrameMs; }
    uint32_t causticPhotonGrid() const {
        return m_policy.stable() && m_causticBatchAdaptive ? 384 : m_causticPhotonGrid;
    }
    uint32_t causticPasses() const { return m_causticPasses; }
    float causticEffPasses() const { return m_causticEffPasses; }
    float averageGpuFrameMs() const { return m_gpuMsCount ? float(m_gpuMsSum / m_gpuMsCount) : 0.0f; }

    bool hasTracks() const { return bool(m_scene); }
    bool controlTracks(bool restart) {
        if (!m_scene) return false;
        if (restart) m_trackTime = 0;
        m_tracksPaused = restart ? false : !m_tracksPaused;
        m_window->requestUpdate();
        return true;
    }

    bool hasPhysics() const { return bool(m_physics); }
    PhysicsWorld* physics() { return m_physics.get(); }
    bool physicsCommand(const QJsonArray& args);
    bool physicsKey(QKeyEvent* event);
    bool saveScreenshot(const QString& filename);

private:
    QVulkanWindow* m_window;
    QVulkanDeviceFunctions* m_devFuncs = nullptr;
    std::unique_ptr<parametric::SceneData> m_scene;
    QString m_scenePath;  // Scene file path (empty = use default)

    // Patch data
    BezierPatchGroup m_patchGroup;
    std::vector<BezierInstance> m_instances;
    RayCamera m_camera;
    double m_trackTime = 0;
    bool m_tracksPaused = false;
    void applyCamera(const parametric::SceneCamera& camera);
    void advanceTracks(VkCommandBuffer cmd, double dt);

    // CSG scene data
    CSGScene m_csgScene;
    CSGBVH m_csgBVH;

    // Material library
    MaterialLibrary m_materials;

    // Lights
    LightList m_lights;

    // Floor settings
    FloorSettings m_floor;

    // Background settings
    BackgroundSettings m_background;

    LightField m_field;
    RayCamera m_initialCamera;
    void recordField(VkCommandBuffer cmd, RayPushConstants& pc);

    // Vulkan resources
    VkPipeline m_computePipeline = VK_NULL_HANDLE;
    VkPipelineLayout m_pipelineLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_descriptorSetLayout = VK_NULL_HANDLE;
    VkDescriptorPool m_descriptorPool = VK_NULL_HANDLE;
    VkDescriptorSet m_descriptorSet = VK_NULL_HANDLE;

    // Output image
    VkImage m_storageImage = VK_NULL_HANDLE;
    VkDeviceMemory m_storageImageMemory = VK_NULL_HANDLE;
    VkImageView m_storageImageView = VK_NULL_HANDLE;

    // Accumulation buffer (high precision for progressive rendering)
    VkImage m_accumImage = VK_NULL_HANDLE;
    VkDeviceMemory m_accumImageMemory = VK_NULL_HANDLE;
    VkImageView m_accumImageView = VK_NULL_HANDLE;

    // Temporal history: second colour buffer and two primary-hit/age buffers,
    // ping-ponged by parity (bindings 20-22), plus the previous camera (23)
    VkImage m_accumImageB = VK_NULL_HANDLE;
    VkDeviceMemory m_accumImageBMemory = VK_NULL_HANDLE;
    VkImageView m_accumImageBView = VK_NULL_HANDLE;
    VkImage m_auxImage[2] = {VK_NULL_HANDLE, VK_NULL_HANDLE};
    VkDeviceMemory m_auxImageMemory[2] = {VK_NULL_HANDLE, VK_NULL_HANDLE};
    VkImageView m_auxImageView[2] = {VK_NULL_HANDLE, VK_NULL_HANDLE};
    VkBuffer m_cameraHistoryBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_cameraHistoryBufferMemory = VK_NULL_HANDLE;
    uint32_t m_historyParity = 0;
    float m_prevCam[6] = {0, 0, 0, 0, 0, 0};  // Position and target of the previous frame
    bool m_prevCamValid = false;

    // Patch data buffer (16 vec4s per patch)
    VkBuffer m_patchBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_patchBufferMemory = VK_NULL_HANDLE;

    // BVH node buffer
    VkBuffer m_bvhBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_bvhBufferMemory = VK_NULL_HANDLE;

    // Patch index buffer (reordered by BVH)
    VkBuffer m_patchIndexBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_patchIndexBufferMemory = VK_NULL_HANDLE;

    // Instance buffer
    VkBuffer m_instanceBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_instanceBufferMemory = VK_NULL_HANDLE;

    // Tessellated mesh geometry (bindings 16-18)
    VkBuffer m_meshVertexBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_meshVertexBufferMemory = VK_NULL_HANDLE;
    VkBuffer m_meshTriBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_meshTriBufferMemory = VK_NULL_HANDLE;
    VkBuffer m_meshBVHBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_meshBVHBufferMemory = VK_NULL_HANDLE;
    std::vector<parametric::GPUVertex> m_meshVertices;
    std::vector<parametric::GPUTriangle> m_meshTriangles;   // BVH leaf order
    std::vector<parametric::BVHNode> m_meshBVHNodes;
    uint32_t m_meshBVHNodeCount = 0;

    // Mesh instances: local-space meshes placed by transform (binding 19)
    struct MeshRange {  // One local-space mesh inside the shared buffers
        uint32_t rootNode;
        uint32_t vertBase, vertCount;
        uint32_t triBase, triCount;
    };
    std::vector<MeshRange> m_meshRanges;
    struct MeshInstanceRecord {
        std::string name;
        parametric::Transform xform;
        uint32_t rootNode;
        uint32_t materialId;
        uint32_t meshId;
        bool castsCaustics;
    };
    std::vector<MeshInstanceRecord> m_meshInstances;
    // Stable, bounded projectors can retain one sheet per source and band.
    std::vector<MeshInstanceRecord> m_sheetInstances;
    VkDeviceSize m_sheetBytes = 0;
    bool m_sheetsValid = false;
    bool m_verifySheets = false;
    uint64_t changedFootprint() const;
    std::unique_ptr<PhysicsWorld> m_physics;
    std::map<std::string,uint32_t> m_bodyMeshes;
    void initPhysics(const parametric::PhysicsScene&);
    void resetPhysicsCamera();
    VkBuffer m_meshInstanceBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_meshInstanceBufferMemory = VK_NULL_HANDLE;
    bool m_autoSpin = false;       // Spin the first instance every frame
    bool m_autoOrbit = false;      // Orbit the camera every frame (temporal reprojection test)
    uint32_t m_totalFrames = 0;    // Frames rendered, never reset by accumulation

    // GPU frame timing: a ring of timestamp query pools, read back three frames later
    static constexpr int TIMESTAMP_RING = 3;
    VkQueryPool m_timestampPools[TIMESTAMP_RING] = {};
    bool m_timestampWritten[TIMESTAMP_RING] = {};
    float m_gpuFrameMs = 0.0f;     // Most recent GPU time for photon pass + eye pass
    double m_gpuMsSum = 0.0;
    uint32_t m_gpuMsCount = 0;

    // CSG buffers
    VkBuffer m_csgPrimitiveBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_csgPrimitiveBufferMemory = VK_NULL_HANDLE;
    VkBuffer m_csgNodeBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_csgNodeBufferMemory = VK_NULL_HANDLE;
    VkBuffer m_csgRootBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_csgRootBufferMemory = VK_NULL_HANDLE;
    VkBuffer m_csgBVHBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_csgBVHBufferMemory = VK_NULL_HANDLE;
    VkBuffer m_csgTransformBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_csgTransformBufferMemory = VK_NULL_HANDLE;

    // Material buffer
    VkBuffer m_materialBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_materialBufferMemory = VK_NULL_HANDLE;

    // Light buffer
    VkBuffer m_lightBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_lightBufferMemory = VK_NULL_HANDLE;

    // Emissive light buffer (area lights from CSG primitives)
    VkBuffer m_emissiveLightBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_emissiveLightBufferMemory = VK_NULL_HANDLE;

    // GI Gaussian buffer
    VkBuffer m_gaussianBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_gaussianBufferMemory = VK_NULL_HANDLE;

    // GPU Caustics - area-ratio method with caustic map texture
    // Current: Traces through refractive CSG primitives (materials with real IOR > 1.0)
    // Skipped for: metals (complex IOR, reflect only), diffuse (no refraction)
    VkPipeline m_causticsPipeline = VK_NULL_HANDLE;
    VkPipelineLayout m_causticsPipelineLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_causticsDescriptorSetLayout = VK_NULL_HANDLE;
    VkDescriptorPool m_causticsDescriptorPool = VK_NULL_HANDLE;
    VkDescriptorSet m_causticsDescriptorSet = VK_NULL_HANDLE;
    VkBuffer m_causticsPrimMaterialBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_causticsPrimMaterialBufferMemory = VK_NULL_HANDLE;
    // Caustic hash buffer (3D spatial hashing with signature validation)
    VkBuffer m_causticHashBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_causticHashBufferMemory = VK_NULL_HANDLE;
    static constexpr uint32_t CAUSTIC_HASH_CELLS = 4194304;  // 4M cells for 3D spatial hash
    static constexpr uint32_t CAUSTIC_HASH_SIZE = CAUSTIC_HASH_CELLS * 4;  // [signature, R, G, B] per cell
    float m_dispersion = 0;
    bool m_causticsWereMoving = false;
    bool m_causticsNeedUpdate = true;    // Clear the hash and restart accumulation next frame
    bool m_causticsActive = false;       // Scene has refractive materials to trace
    uint32_t m_causticPasses = 0;        // Sheet passes since the last clear (seeds the jitter)
    float m_causticEffPasses = 0.0f;     // History weight in the hash: decays on motion, +1 per pass
    bool m_causticsDecayPending = false; // An object moved: decay the hash instead of clearing it
    parametric::RenderSettings m_render;  // Scene render directives
    bool m_causticGridFromCli = false;    // --caustic-grid wins over the scene's setting
    uint32_t m_causticPhotonGrid = 128;  // Light grid per pass: grid^2 cells
    static constexpr uint32_t CAUSTIC_MAX_GRID = 512;
    float m_causticGridCenter[3] = {0, 0, 0};  // Bounding sphere of refractive geometry
    float m_causticGridExtent = 10.0f;
    void updateCausticGridBounds();
    VkBuffer m_causticSheetBuffer = VK_NULL_HANDLE;   // (grid+1)^2 sheet vertices
    VkDeviceMemory m_causticSheetBufferMemory = VK_NULL_HANDLE;
    VkBuffer m_causticMeshSheetBuffer = VK_NULL_HANDLE;   // One record per vertex of every mesh instance
    VkDeviceMemory m_causticMeshSheetBufferMemory = VK_NULL_HANDLE;
    bool m_causticBatchAdaptive = true;  // Grow/shrink the grid to keep frame time bounded
    uint32_t m_causticFastFrames = 0;    // Consecutive frames under budget (growth evidence)

    // Hardware ray tracing acceleration structures (VK_KHR_ray_query)
    // BLAS: Bottom-level AS containing CSG primitive AABBs
    // TLAS: Top-level AS referencing BLAS instances
    VkAccelerationStructureKHR m_blas = VK_NULL_HANDLE;
    VkBuffer m_blasBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_blasBufferMemory = VK_NULL_HANDLE;
    VkAccelerationStructureKHR m_tlas = VK_NULL_HANDLE;
    VkBuffer m_tlasBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_tlasBufferMemory = VK_NULL_HANDLE;
    // AABB buffer for BLAS geometry
    VkBuffer m_aabbBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_aabbBufferMemory = VK_NULL_HANDLE;

    // Ray tracing extension function pointers
    PFN_vkCreateAccelerationStructureKHR m_vkCreateAccelerationStructureKHR = nullptr;
    PFN_vkDestroyAccelerationStructureKHR m_vkDestroyAccelerationStructureKHR = nullptr;
    PFN_vkGetAccelerationStructureBuildSizesKHR m_vkGetAccelerationStructureBuildSizesKHR = nullptr;
    PFN_vkCmdBuildAccelerationStructuresKHR m_vkCmdBuildAccelerationStructuresKHR = nullptr;
    PFN_vkGetBufferDeviceAddressKHR m_vkGetBufferDeviceAddressKHR = nullptr;
    PFN_vkGetAccelerationStructureDeviceAddressKHR m_vkGetAccelerationStructureDeviceAddressKHR = nullptr;

    // Frame tracking
    FramePolicy m_policy;
    QSize m_traceSize;
    bool m_resetHistory = true;
    bool m_capturePending = false;
    uint32_t m_captureFrames = 0;
    uint32_t m_frameIndex = 0;
    uint32_t m_qualityLevel = 2;  // 0=Draft, 1=Preview, 2=Final (default)
    bool m_needsImageTransition = true;
    bool m_scenePrepared = false;
    QElapsedTimer m_frameTimer;
    float m_fps = 0.0f;
    qint64 m_lastFrameTime = 0;

    // Helpers
    VkShaderModule createShaderModule(const QString& path);
    void createStorageImage();
    void createPatchBuffers();
    void createMeshBuffers();
    uint32_t appendLocalMesh(const parametric::Mesh& mesh);  // Returns mesh id (index into m_meshRanges)
    void uploadMeshInstances(VkCommandBuffer cmd);
    bool m_meshDirty = true;
    void createCSGBuffers();
    void createMaterialBuffer();
    void createLightBuffer();

    void createEmissiveLightBuffer();
    void createGaussianBuffer();
    void createDescriptorSet();
    void createComputePipeline();
    void createCausticsPipeline();
    void scanCausticSources();
    void recordCausticsPass(VkCommandBuffer cmdBuf);
    void recordComputeCommands(VkCommandBuffer cmdBuf);

    // Hardware ray tracing (VK_KHR_ray_query)
    void loadRayTracingFunctions();
    void buildAccelerationStructures();

    uint32_t findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties);
    void createBuffer(VkDeviceSize size, VkBufferUsageFlags usage,
                      VkMemoryPropertyFlags properties, VkBuffer& buffer,
                      VkDeviceMemory& memory);
    void findEmissiveLights();  // Scan CSG roots for emissive materials
    void createImage(uint32_t width, uint32_t height, VkFormat format,
                     VkImageUsageFlags usage, VkImage& image, VkDeviceMemory& memory);
    VkImageView createImageView(VkImage image, VkFormat format);
    void transitionImageLayout(VkCommandBuffer cmdBuf, VkImage image,
                               VkImageLayout oldLayout, VkImageLayout newLayout,
                               VkAccessFlags srcAccess, VkAccessFlags dstAccess,
                               VkPipelineStageFlags srcStage, VkPipelineStageFlags dstStage);
};

class RayWindow : public QVulkanWindow {
    Q_OBJECT
public:
    QVulkanWindowRenderer* createRenderer() override;

    RayRenderer* renderer() const { return m_renderer; }

    // Screenshot on start: takes screenshot after N frames then optionally exits
    void setScreenshotOnStart(const QString& filename, uint32_t waitFrames = 30, bool exitAfter = true) {
        m_screenshotFilename = filename;
        m_screenshotWaitFrames = waitFrames;
        m_screenshotExitAfter = exitAfter;
    }

    // Scene file path (empty = use default scenes/showcase/demo.scene)
    void setScene(const QString& path, std::unique_ptr<parametric::SceneData> scene) {
        m_scenePath = path;
        m_scene = std::move(scene);
    }
    void setFramePolicy(FramePolicy policy) { m_policy = policy; }
    void setSpinOnStart(bool on) { m_spinOnStart = on; }
    void setOrbitOnStart(bool on) { m_orbitOnStart = on; }
    void setDispersion(float value) { m_initialDispersion = value; }
    void setCausticGrid(uint32_t grid) { m_causticGrid = grid; }
    const QString& scenePath() const { return m_scenePath; }

signals:
    void firstFrame();
    void bodiesChanged(const std::vector<PhysicsWorld::Instance>&, int selected, bool paused);
    void closeRequested();

public slots:
    void checkScreenshotReady();

protected:
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    RayRenderer* m_renderer = nullptr;
    QPointF m_lastMousePos;
    enum class Drag { None, Orbit, Pan, Ground, Grab };
    Drag drag = Drag::None;
    bool pointerRay(QPointF point, bool pick);
    void focusOutEvent(QFocusEvent*) override;

    FramePolicy m_policy;
    bool m_spinOnStart = false;
    bool m_orbitOnStart = false;
    float m_initialDispersion = 0;
    uint32_t m_causticGrid = 0;  // 0 = adaptive

    // Screenshot on start
    QString m_screenshotFilename;
    uint32_t m_screenshotWaitFrames = 0;
    bool m_screenshotExitAfter = false;

    // Scene file
    std::unique_ptr<parametric::SceneData> m_scene;
    QString m_scenePath;
};
