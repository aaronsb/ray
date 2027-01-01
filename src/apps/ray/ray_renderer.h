#pragma once

#include "commands.h"
#include "display_optics.h"
#include "windscreen.h"
#include "shader_cache.h"
#include "spectral_profile.h"
#include "shader_timing.h"
#include "shader_budget.h"
#include "export_pass.h"
#include <QSemaphore>
namespace guides { struct Standpoint; }
namespace distant { struct Surface; }
#include "focus.h"
#include "frame_log.h"
#include "presentation.h"
#include "stats.h"
#include "physics.h"
#include "place.h"
#include "pointer_hold.h"
#include "pointer_motion.h"
#include "pointer_controls.h"
#include "spot.h"
#include "gait.h"
#include "walk_input.h"
#include <QJsonArray>
#include <QDeadlineTimer>
#include <QSet>
#include <QJsonObject>
#include <QtMath>
#include <array>
#include <QVector2D>
#include <QVector3D>
#include <QTimer>
#include <QPointer>
#include <QVulkanWindow>
#include <QWidget>
#include <QElapsedTimer>
#include <QString>
#include <vector>
#include <memory>
#include <functional>
#include <atomic>
#include <future>
#include "../../parametric/bezier/patch_group.h"
#include "../../parametric/mesh/tessellate.h"
#include "../../parametric/mesh/mesh.h"
#include "../../parametric/transform.h"
#include <string>
#include <thread>
#include "../../parametric/csg/csg.h"
#include "../../parametric/csg/csg_bvh.h"
#include "../../parametric/materials/material.h"
#include "../../parametric/lights/lights.h"
#include "epoch_lights.h"
#include "epoch_focus.h"
#include <variant>
#include "../../parametric/scene/scene_loader.h"
#include "light_field.h"
#include "ray_camera.h"
#include "texture_blocks.h"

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
    uint32_t pixelStride;
    uint32_t sliceCount;
    // Row 1: 16 bytes
    float camPosX, camPosY, camPosZ;
    uint32_t fieldFrame;
    // Row 2: 16 bytes
    float camTargetX, camTargetY, camTargetZ;
    uint32_t sliceIndex;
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
    // In fieldFlags, bits 24 through 27 hold the age of late trees.
    // Keep water passes outside that counter, as in ray.comp.
    static constexpr uint32_t lateShift = 24;
    static constexpr uint32_t seaFlag = 1u << (lateShift + 4);
    static constexpr uint32_t lakeFlag = 1u << (lateShift + 5);
    static constexpr uint32_t directionalFlag = 1u << 30;
    static constexpr uint32_t directionalShadowFlag = 1u << 31;
    uint32_t fieldFlags;
    uint32_t updateGI;     // 0 display, otherwise light-field pass
    uint32_t numMeshes;  // Local mesh asset count
    uint32_t causticPasses;    // Completed photon passes
};

namespace parametric { struct Distant; }
namespace distant { struct FocusGain; }
class RayRenderer : public QVulkanWindowRenderer {
public:
    explicit RayRenderer(QVulkanWindow* window,
                         const QString& scenePath, std::unique_ptr<parametric::SceneData> scene);
    ~RayRenderer() override { *m_stopPlacing = true; } // then wait for the worker

    void initResources() override;
    QSize renderSize() const { return m_renderSize; }
    double displayScale() const { return m_displayScale; }
    void requestScale(double scale) {
        m_requestedScale = scale;
        m_window->requestUpdate();
    }
    void initSwapChainResources() override;
    void releaseSwapChainResources() override;
    void releaseResources() override;
    bool drainForReplacement(bool withView);
    void retireFor(RayRenderer& next);
    void startNextFrame() override;

    // Keys and commands. A key looks up its command in commands.h, which changes
    // the setting that holds now.
    bool fieldKey(QKeyCombination key);
    commands::Here here() const;
    QJsonArray setting(const QString& command) const;
    bool fieldCommand(const QString& name, bool on);
    bool viewpoint(const std::string& name);
    bool queueSplatExport(const QString& path, int views, int frames);
    bool exporting() const { return !m_exportPath.isEmpty(); }
    void cancelExport();
    bool setSplatOverlay(bool geometry, bool on);
    bool canShowSplats() const;
    bool showSplats(bool on);
    bool showingSplats() const { return m_showSplats; }
    bool setSplatSize(float size);
    // Triangles up close, Gaussian levels further away
    bool showLevels(bool on);
    // The eye of a landscape adapts to the light, and a correction in stops comes
    // on top. One that does not adapt stays at ordinary daylight.
    // It adapts to the whole picture, or mostly to its middle, as a camera does.
    bool setExposure(float stops, bool adapts, bool centered);
    void setInitialExposure(float stops, bool adapts, bool centered) { m_exposure = stops, m_eyeAdapts = adapts, m_centered = centered; }
    bool centered() const { return m_centered; }
    QString exposureWords() const; // or nothing, where it has no effect
    float meter() const { return !m_eyeAdapts ? 1.f : m_centered ? -1.f : 0.f; } // as the shader takes it
    float exposure() const { return m_exposure; }
    bool eyeAdapts() const { return m_eyeAdapts; }
    void setLevelPixels(float near, float pixels, float margin, float sharp, float edge) {
        m_levelNear = near, m_levelPixels = pixels, m_levelMargin = margin, m_levelSharp = sharp, m_focusEdge = edge;
        markCameraMotion(); }
    // Light memory, see light_memory.cpp
    bool canRememberLight() const;
    bool rememberLight(bool on);
    // Shadow cache, see shadow_cache.cpp
    bool cacheShadows(bool on);
    bool cachingShadows() const { return m_cacheShadows; }
    bool setSplatCount(uint32_t count);
    RayCamera& camera() { return m_camera; }
    void zoom(float delta); // keep the camera outside the solid it circles
    // The driver still compiles, so letting go of this renderer would wait for it.
    bool preparing() const;
    float fps() const { return float(m_renderRate.fps()); }
    uint32_t frameIndex() const { return m_frameIndex; }
    void setAntialias(bool on) {
        m_antialias = on;
        markCameraMotion();
    }
    void setLens(float focalLength, float focusDistance, float aperture) {
        m_render.focalLength = focalLength;
        m_render.focusDistance = focusDistance;
        m_render.aperture = aperture;
        m_camera.filmScale = 24.f / focalLength;
        markCameraMotion();
    }
    void configureFrames(qint64 budgetMs, bool screenshot, uint32_t captureFrames = 0) {
        m_budgetMs = budgetMs;
        m_captureFrames = captureFrames;
        m_capturePending = screenshot;
    }
    void setBakeViews(int n) { m_bakeViews=n; }
    bool nextBakeView();
    uint32_t captureProgress() const {
        if (m_bakeView || exporting()) return m_totalFrames - m_bakeStart;
        return hasPhysics() || hasTracks() || autoSpin() || autoOrbit() ? totalFrames() : frameIndex();
    }
    void finishCapture();
    void markCameraMotion() {
        m_frameIndex = 0;
        m_window->requestUpdate();
    }
    void setInitialDispersion(float value) { m_dispersionOverride = value; }
    bool hasDispersiveGlass() const;
    bool meshBounce() const;
    size_t ownInstances() const; // how many mesh instances the scene brings itself, which come first
    void meshMoved(size_t index);
    bool photonsPending() const;
    bool sunIsUp() const;


    // In-engine object editing (mesh instances)
    bool moveMesh(int index, float x, float y, float z);
    void rotateFirstMeshInstance(float ax, float ay, float az, float degrees);  // world-space axis
    void turn(float degrees); // to the left, on the spot
    // The address of the camera on a planet, and a jump to another one.
    std::optional<Place> place() const;
    std::optional<Spot> spot() const;
    // The remark says why not, or what to know about the place.
    bool goTo(const Place& to, std::string* remark = nullptr, bool ease = false, bool surface = false);
    bool goPose(const RayCamera::Vec& at, const RayCamera::Vec& forward, const RayCamera::Vec& up,
                double focalMm, double seconds, QString& remark);
    bool cancelJourney();
    bool travelling() const;
    void setAutoSpin(bool on) { m_autoSpin = on; m_window->requestUpdate(); }
    void setOrbitSpeed(float degreesPerSecond) {
        m_orbitSpeed = degreesPerSecond;
        m_window->requestUpdate();
    }
    bool autoOrbit() const { return m_orbitSpeed != 0; }
    void setFixedCausticGrid(uint32_t grid, bool fromCli = true) {  // 0 = default
        if (fromCli) m_causticGridFromCli = (grid != 0);
        m_causticPhotonGrid = grid ? std::min(grid, CAUSTIC_MAX_GRID) : 384;
    }
    bool autoSpin() const { return m_autoSpin; }
    uint32_t totalFrames() const { return m_totalFrames; }
    float gpuFrameMs() const { return m_gpuFrameMs; }
    uint32_t causticPhotonGrid() const { return m_causticPhotonGrid; }
    uint32_t causticPasses() const { return m_causticPasses; }
    float averageGpuFrameMs() const { return m_gpuMsCount ? float(m_gpuMsSum / m_gpuMsCount) : 0.0f; }

    bool hasTracks() const { return bool(m_scene); }
    bool controlTracks(bool restart) {
        if (!m_scene) return false;
        if (restart) m_trackTime = 0, jumped();
        m_tracksPaused = restart ? false : !m_tracksPaused;
        if (m_tracksPaused) {
            printf("Tracks paused at %.4f\n", m_trackTime);
            fflush(stdout);
        }
        m_window->requestUpdate();
        return true;
    }

    // Show one moment of the tracks and stay there.
    bool seekTracks(double seconds) {
        if (!m_scene) return false;
        m_trackTime = seconds;
        m_tracksPaused = false;
        m_seeking = true;
        jumped();
        m_window->requestUpdate();
        return true;
    }

    // Figures for a terminal, see frame_stats.cpp
    void countFrames();
    void readStats(stats::Figures& to); // since the last time
    // The same on the picture, see picture_stats.cpp
    bool showStats(bool on);
    bool statsShown() const { return m_showFigures; }
    bool setHud(const QString& mode);
    std::function<qint64()> movieTime;
    void navigationOverlay(bool on);
    void setMappingRequest(const SpectralRequest& request);
    void setOptics(DisplayOptics request) {
        m_opticsProfile = request.profile;
        m_wetLens = request.wetLens;
    }
    bool opticsSupported() const { return drawsSun() && m_land && !m_spectrum.emission() && m_lensBuffer; }
    void setWindscreen(bool on) { m_windscreen = on; }
    bool windscreenSupported() const;
    QJsonObject cameraReport() const;
    QByteArray observerReport() const;
    QString renderedView() const;
    bool queueEpoch(const QJsonArray& args, int patience, QString& reason);
    bool restoreView(const QString& token, QString& reason);
    std::optional<bool> openingView() const { return m_openingView; }
    QString whereAmI() const;
    QString siteSample() const;
    bool standpoint(bool on);
    void highlight(const QString& name);
    void selectGuide(const QString& id);
    QString guideAt(QPointF at) const;
    bool hasOverlay() const { return bool(m_standpoint); }
    bool pickGuide(QPointF at, bool select);
    int hudLevel() const { return m_hudMode; }

    // First-person camera, see walk.cpp
    bool walking() const { return m_walking; }
    bool setWalking(bool on);
    void setRoll(float left); // -1 to 1, for as long as it stays
    void setWalkInput(const Walker::Input& input);
    void queuePointer(PointerHold::Point delta, const pointer::Motion::Pivot& pivot);
    void clearPointer() { m_motion.clear(); }
    void finishGesture() { m_motion.finishGesture(); }
    std::optional<RayCamera::Vec> orbitPivot() const;
    void changePace(float steps);
    bool toggleFlight();
    bool setSuperhero(bool on);
    // On a land: puts a ball, a box or a teapot in front of the camera, or
    // takes them all away with `nothing`. The remark says why not.
    bool drop(const std::string& what, std::string* remark = nullptr);
    bool toss(const std::string& what, std::string* remark = nullptr); // throws one along the view
    std::string bodies() const; // where they are, for the terminal
    bool throwWalker();

    bool hasPhysics() const { return bool(m_physics); }
    PhysicsWorld* physics() { return m_physics.get(); }
    bool physicsCommand(const QJsonArray& args);
    bool physicsKey(QKeyEvent* event);
    // A saved picture is the last frame. It has to say when a command has come since.
    void expectChange() {
        m_outdated = true;
        m_window->requestUpdate();
    }
    bool saveScreenshot(const QString& filename, bool fastPng = false);

private:
    QVulkanWindow* m_window;
    QSize m_renderSize;
    double m_displayScale = 1, m_requestedScale = 1;
    std::unique_ptr<PresentationProbe> m_presentation;
    ShaderCache m_cacheFile;
    bool m_checkpointVisible = false;
    std::unique_ptr<QSemaphore> m_compilers;
    ShaderBudget shaderBudget() const;
    void manageBodyShaders();
    QVulkanDeviceFunctions* m_devFuncs = nullptr;
    std::unique_ptr<parametric::SceneData> m_scene;
    QString m_scenePath;  // Scene file path (empty = use default)

    RayCamera m_camera;
    // Value copies only on the hot path. No JSON or queue waits per frame.
    struct CameraSample {
        RayCamera camera;
        QSize pixels;
        uint32_t frame;
        double seconds;
        float aperture, focus, exposure;
        bool paused, adapts, centered, walking, flying, journey, cartesian, looking;
        SpectralView spectrum;
        DisplayOptics optics;
        bool opticsSupported;
        WindscreenSample windscreen;
        int pointerEaseMs;
        uint64_t opticalPieces = 0, groupedTriangles = 0;
        // Independent of the track, astronomical epoch and any anchored waves.
        std::optional<double> windTime;
    };
    bool trackClockRuns() const;
    CameraSample view() const;
    QJsonObject describeView(const CameraSample&, bool rendered, bool inspect = false) const;
    std::optional<CameraSample> m_submitted, m_restore;
    std::optional<bool> m_openingView; // reported before accepting commands
    void applyView(VkCommandBuffer cmd);
    qint64 m_sceneSerial;
    std::optional<double> m_epochSeconds, m_sceneEpochSeconds; // the latter only during preview
    struct PendingEpoch {
        qint64 id;
        double seconds;
        std::variant<EpochLighting, EpochFocus> update;
        QDeadlineTimer deadline;
        QJsonObject view;
        std::optional<EpochLighting> start;
        double from = 0;
        QElapsedTimer segment;
        unsigned intermediate = 0;
        double maxStep = 0;
    };
    std::optional<EpochLighting> surfaceStart() const;
    std::optional<PendingEpoch> m_pendingEpoch;
    // Retained if a lens change or timeout interrupts a visible segment.
    QJsonObject m_epochInterval;
    bool focusReady(QString& reason) const;
    const std::vector<distant::Surface>& distantPictures() const;
    bool orientFocus(const EpochFocus& focus);
    VkFence m_epochFence = VK_NULL_HANDLE;
    QTimer m_epochPoll;
    void applyEpoch(VkCommandBuffer cmd);
    void fenceEpoch();
    void finishEpoch(bool ok);
    double m_trackTime = 0;
    bool m_tracksPaused = false, m_seeking = false;
    void applyCamera(const parametric::SceneCamera& camera);
    void applyViewpoint(const parametric::SceneData::Viewpoint& view);
    void applyTrackCamera(const parametric::SceneData& frame);

    std::unique_ptr<Walker> m_walker; // built on the first use
    WalkInput m_walkInput;
    pointer::Motion m_motion;
    qint64 m_firstPointerNs = 0, m_lastPointerNs = 0;
    void samplePointer(double intervalMs);
    void turnHead(float dAzimuth, float dElevation);
    void circleTarget(const RayCamera::Vec& pivot, float left, float down);
    float m_roll = 0;
    // Superhero mode, for all scenes of the program: a touch of the ground lands, and Space held on foot
    // takes off. Q and E lean only while they are down. Walk and flight have a weight and a gait.
    static inline bool s_superhero = true;
    Gait m_gait;
    QVector3D m_gaitAway;     // how far the gait holds the eyes from where the walker has them
    float m_leant = 0;        // and how far it leans them to the right
    double m_spaceFor = 0;    // seconds that Space is down, on foot
    bool m_aloft = false, m_launch = false; // off the ground since the start, and still rising from it
    bool m_stood = true;
    void heroics(float above, double seconds);
    void leanHead(float right) { m_camera.tilt(m_leant - right), m_leant = right; }
    std::optional<LandFrame::Vec> m_walkWaits; // the middle of the scene as long as it has not followed a far jump
    QElapsedTimer m_restoreGround;   // while contact pieces for a saved walking pose arrive
    RayCamera m_walkCamera;           // the last camera that the walker set
    QVector3D m_walkEye;              // where the walker's eyes were then
    float m_walkHeight = 1.6f;
    size_t m_walkerInstances = 0;
    bool m_flying = false; // while walking on a land
    bool m_walking = false, m_walkBusy = false;
    void buildWalker();
    bool m_waitToHover = false;
    void startWalker(bool hover = false, bool restore = false);
    void moveWalkerScenery();
    void advanceWalk(double seconds, qint64 nowNs);
    void walkFromHere() { m_walkCamera = m_camera, m_walkEye = m_camera.position(); } // the camera went, and the walker with it
    bool fell(bool done, std::string* remark) const;
    bool lampShows(const std::string& what, std::string* remark) const;
    void measureWalk(const QVector3D& moved, double seconds);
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
    decltype(parametric::SceneData::viewpoints) m_viewpoints;
    QString m_exportPath;
    void recordField(VkCommandBuffer cmd, RayPushConstants& pc);

    // Vulkan resources
    VkPipeline m_computePipeline = VK_NULL_HANDLE;
    std::map<uint32_t, VkPipeline> m_passPipelines;
    ExportPass m_exportPass;
    std::vector<VkPipeline> m_shapePipelines;       // for the parts of a landscape that shapes change
    void bindPass(VkCommandBuffer cmd, uint32_t pass) const;
    // A driver that has not seen these shaders may take minutes to compile them.
    // They are made side by side on other threads, and the window says so.
    // A job cannot be stopped, and the device has to outlive it.
    struct MadePipeline {
        std::future<VkPipeline> pipeline;
        std::function<void(VkPipeline)> keep;
    };
    std::vector<MadePipeline> m_making;
    std::vector<VkShaderModule> m_makingFrom;
    // Versions of the passes that know bodies on a land. They are made in small
    // pieces when the land has settled, or at the first throw, and used while
    // there are bodies. Nothing waits for them but a throw, and the end of Ray
    // for a piece that a thread has begun.
    struct BodyShaders {
        enum State { Making, Ready, Failed };
        struct Job {
            std::vector<VkSpecializationMapEntry> entries;
            std::vector<char> constants;
            uint32_t pass = 0;
            bool shape = false, taken = false;
            std::function<VkPipeline()> make;
            VkPipeline made = VK_NULL_HANDLE; // by a thread, before `done`
            float seconds = 0;
            std::atomic<bool> done{false};
        };
        std::vector<std::unique_ptr<Job>> plan;
        std::vector<std::thread> workers;
        std::atomic<size_t> next{0};
        std::atomic<bool> stop{false};
        std::map<uint32_t, VkShaderModule> modules; // by pass
        State state = Making;
        size_t taken = 0;
        uint32_t inFlight = 0;
        unsigned background = 0;
        bool compiled = false; // handles remain live after the worker resources go
        bool checkpointed = false; // only once per scene/device, even after eviction
        std::map<uint32_t, VkPipeline> pass;
        std::vector<VkPipeline> shapes;
    } m_bodyShaders;
    void startBodyShaders(bool urgent);
    BodyShaders::State bodyShaders(); // takes over what is made
    void joinBodyWorkers();
    void endBodyShaders(bool keepPlan = false);
    bool bodiesShow() const;
    void lookAgain();
    QElapsedTimer m_makingSince;
    bool m_timeFirstSubmit = false;
    enum class TerrainModules { None, Plain, Mixed };
    void makePipeline(shaderTiming::Pass pass, VkShaderModule module, VkPipelineLayout layout, std::vector<VkSpecializationMapEntry> entries,
                      const void* constants, size_t size, std::function<void(VkPipeline)> keep, TerrainModules modules = TerrainModules::None);
    std::function<VkPipeline()> pipelineMaker(shaderTiming::Pass pass, VkShaderModule module, VkPipelineLayout layout, std::vector<VkSpecializationMapEntry> entries, const void* constants, size_t size) const;
    bool pipelinesReady(int milliseconds); // to wait at most, or below zero to the end
    void showNotice(const QString& text);
    void recordNotice(const QString& text, bool hold);
    QElapsedTimer m_openingSurface; // warm the restored walking view before its first receipt
    void releaseScene(RayRenderer* next);
    QTimer m_noticeAgain;
    bool m_toldPreparing = false, m_toldGrowing = false;
    VkPipelineLayout m_pipelineLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_descriptorSetLayout = VK_NULL_HANDLE;
    VkDescriptorPool m_descriptorPool = VK_NULL_HANDLE;
    VkDescriptorSet m_descriptorSet = VK_NULL_HANDLE;

    // Output image
    VkImage m_storageImage = VK_NULL_HANDLE;
    VkDeviceMemory m_storageImageMemory = VK_NULL_HANDLE;
    VkImageView m_storageImageView = VK_NULL_HANDLE;
    bool m_antialias = true;
    bool m_aaStorage = false;
    uint32_t m_aaFrames = 0;  // consecutive stationary frames using the antialiasing plane
    uint32_t m_lightQuiet = 0;   // frames since the diffuse field or photons last asked for work
    uint32_t m_lightBusy = 0;    // frames of such work since it was last quiet
    uint32_t m_aaRounds = 0;     // sampling rounds still owed once the light is quiet
    uint32_t m_aaRefreshed = 0;  // m_aaFrames at the last round
    VkBuffer m_lensBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_lensMemory = VK_NULL_HANDLE;

    // Each Qt frame slot is fenced before reuse. Only the job count returns to the CPU.
    VkBuffer m_feedbackBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_feedbackMemory = VK_NULL_HANDLE;
    uint32_t* m_feedback = nullptr;
    uint32_t m_quietFrames = 0;
    uint32_t m_displaySlices = 1;
    qint64 m_refineStart = 0;
    // RAY_CAUSTIC_PASSES lets a bake accumulate past the interactive limit.
    const uint32_t sunPassLimit = std::max(1, qEnvironmentVariableIntValue("RAY_CAUSTIC_PASSES") ?
                                              qEnvironmentVariableIntValue("RAY_CAUSTIC_PASSES") : 128);
    VkPipeline m_presentPipeline = VK_NULL_HANDLE;
    void createPresentPipeline();
    void presentImage(VkCommandBuffer cmd, const VkRect2D& area);
    // Splats behind what was traced, in a pass with a depth buffer, are dropped.
    // Wrong draws only these, into nothing, to count what must not be among them.
    // Planted draws the others the same way, to show that the count finds something.
    // OverWindow puts colors that are multiplied by their alpha on top.
    enum class Draws { Window, OverWindow, Splats, TracedDepth, SplatsInFront, Wrong, Planted };
    VkPipeline graphicsPipeline(VkRenderPass pass, VkPipelineLayout layout, const QString& vertex, const QString& color, Draws draws, const VkSpecializationInfo* constants = nullptr);
    bool blendsTowardZero(VkPipelineLayout layout);
    std::optional<parametric::SplatSet> m_splats;
    struct MemoryPass;
    std::shared_ptr<MemoryPass> m_memoryPass;
    int m_memoryRest = 0; // frames since a lamp last moved
    void bindLightMemory();
    void recordLightMemory(VkCommandBuffer cmd, RayPushConstants pc);
    void forgetLight();
    QString lightMemoryStatus() const;
    struct ShadowPass;
    std::shared_ptr<ShadowPass> m_shadowPass;
    bool m_cacheShadows = qEnvironmentVariable("RAY_SHADOW_CACHE") != "0";
    void bindShadowCache();
    void copyShadowCount(VkCommandBuffer cmd, VkDeviceSize at);
    bool m_shadowReset = false; // a shape changed
    void recordShadowCache(VkCommandBuffer cmd, RayPushConstants pc, bool shapesMoved);
    struct SplatPass;
    std::shared_ptr<SplatPass> m_splatPass;
    // Gaussians placed on this scene's meshes, drawn in place of them
    struct LiveSplat;
    std::shared_ptr<SplatPass> m_livePass;
    struct Placement {
        std::vector<LiveSplat> splats;
        std::vector<std::pair<uint32_t, uint32_t>> instances; // mesh and material they were placed for
    };
    std::vector<std::pair<uint32_t, uint32_t>> m_placed;
    std::shared_ptr<std::atomic<bool>> m_stopPlacing = std::make_shared<std::atomic<bool>>(false);
    std::future<Placement> m_placing;
    bool m_showSplats = false;
    float m_splatSize = 1;
    uint32_t m_splatBudget = 1000000, m_placedBudget = 0;
    void placeSplats();
    // A bake keeps the traced depth of every surface.
    // bindLiveSplats gives bindings 19/20 to levels while they are active.
    // Resume mesh placement draws only after their full-size buffers return.
    bool liveSplats() const { return !m_levelPass && m_showSplats && m_livePass && !m_window->property("splatExport").toBool(); }
    uint32_t liveSplatCount() const;
    float m_exposure = 0;
    bool m_eyeAdapts = true, m_centered = false, m_exposureChanged = false;
    float m_shownGpuMs = 0; // smoothed for the title
    void adoptSplats();
    void bindLiveSplats();
    void recordLiveSplats(VkCommandBuffer cmd, RayPushConstants pc);
    struct SplatWriter;
    std::shared_ptr<SplatWriter> m_writer;
    int m_bakeView=0, m_bakeViews=1;
    uint32_t m_bakeStart=0;
    RayCamera m_bakeOrigin;
    bool m_readbackQueued = false;
    uint64_t m_exportSerial = 0;
    RayPushConstants m_bakePC{};
    bool exportSplats(const QString&, QSize, void* staging, uint32_t skyCount,
                      const std::function<bool(uint32_t, uint32_t)>& settle,
                      const std::function<bool(uint32_t, uint32_t)>& trace);
    void initSplatPass();
    void releaseSplatPassImages();
    void dropSplatCaustics();
    struct SmoothPass;
    std::shared_ptr<SmoothPass> m_smooth;
    RayCamera m_restView;
    int m_restFrames = 1; // since the view changed
    uint32_t m_shift = 0;
    bool m_landMoved = false; // tiles changed since the last frame
    void smoothEdges(VkCommandBuffer cmd);
    struct MirrorPass;
    std::shared_ptr<MirrorPass> m_mirror;
    VkPipeline m_lakeLooks = VK_NULL_HANDLE; // sends the rays that lakes need beside the picture
    VkPipeline m_seaPass = VK_NULL_HANDLE;   // adds what the sea of a planet mirrors
    void createLakePicture();
    void releaseLakePicture();
    void clearLakePicture(VkCommandBuffer cmd);
    void mirrorLakes(VkCommandBuffer cmd, const RayPushConstants& pc, VkImageView splats, VkImageView depths, bool splatted);
    RayCamera shiftView();
    void recordSplatPass(VkCommandBuffer cmd, const RayPushConstants& pc);
    void rasterSplats(VkCommandBuffer cmd, SplatPass& pass, VkFramebuffer target);
    void scheduleProbes(VkCommandBuffer cmd);
    std::vector<uint32_t> m_probeRoots;
    bool splatOverlay(bool geometry) const; // whether it shows
    QImage m_radianceProbe;
    bool m_ground = true; // or the scene has nothing but what lies beyond the planet
    double m_air = 1; // the density of the air of a planet against that of the Earth
    float startSun() const; // the sine of the height of the sun that its color counts for
    struct DistantSky; // distant.cpp: balls and lights beyond the planet
    std::shared_ptr<DistantSky> m_distant;
    std::shared_ptr<distant::FocusGain> m_focusGain;
    std::shared_ptr<distant::FocusGain> focusExposure(const CameraSample&) const;
    void restoreFocusGain(VkCommandBuffer);
    void takeDistant(parametric::SceneData& scene);
    const std::vector<parametric::Distant>& distantBodies() const;
    void reportDistant(QJsonObject& sample) const;
    bool orientSky(const std::optional<EpochSky>& sky);
    void createDistantBuffer(std::vector<distant::Surface> pictures);
    VkBuffer distantBuffer() const;
    void releaseDistant();
    // How far the camera is from the nearest ball beyond the planet, or a very
    // large number.
    const std::vector<parametric::Distant>& guideBodies() const;
    std::vector<size_t> m_visibleGuides;
    std::optional<size_t> m_picked;
    std::shared_ptr<guides::Standpoint> m_standpoint;
    double toDistant() const;
    void keepOutside(); // of those balls
    bool distantReady(uint32_t slices, bool emission) const;
    bool distantShown() const; // in the last picture
    void recordDistant(VkCommandBuffer cmd, const RayPushConstants& pc);
    VkBuffer m_lakeBuffer = VK_NULL_HANDLE; // the lakes of a planet and their waves
    VkDeviceMemory m_lakeMemory = VK_NULL_HANDLE;
    VkBuffer m_lakePicture = VK_NULL_HANDLE; // what the pixels of lakes still need, only in a scene with lakes
    VkDeviceMemory m_lakePictureMemory = VK_NULL_HANDLE;
    VkBuffer m_blockBuffer = VK_NULL_HANDLE; // what each block of pixels may meet, on a land
    VkDeviceMemory m_blockMemory = VK_NULL_HANDLE;
    static constexpr VkDeviceSize cameraHeader = 96 + sizeof(LightField::Changes); // before the probe, see CameraHistory in scene_buffers.glsl
    VkBuffer m_cameraHistoryBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_cameraHistoryBufferMemory = VK_NULL_HANDLE;
    QVector3D m_prevCam[3];  // Position, target and up of the previous frame
    bool m_prevCamValid = false;

    // Tessellated mesh geometry (bindings 1-3)
    VkBuffer m_meshVertexBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_meshVertexBufferMemory = VK_NULL_HANDLE;
    VkBuffer m_meshTriBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_meshTriBufferMemory = VK_NULL_HANDLE;
    VkBuffer m_meshBoundsBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_meshBoundsBufferMemory = VK_NULL_HANDLE;
    std::vector<parametric::GPUVertex> m_meshVertices;
    std::vector<parametric::GPUTriangle> m_meshTriangles;
    struct MeshBounds {
        float minX, minY, minZ;
        uint32_t firstTriangle;
        float maxX, maxY, maxZ;
        uint32_t triangleCount;
    };
    std::vector<MeshBounds> m_meshBounds;
    struct WorldBounds { float lo[3], hi[3]; };
    WorldBounds worldBounds(uint32_t meshId, const float* worldFromLocal) const;
    void markReflectionChange(const parametric::GPUMeshInstance& instance);
    uint32_t m_photonRegion = 0;


    // Mesh instances: local-space meshes placed by transform (binding 4)
    struct MeshRange {  // One local-space mesh inside the shared buffers
        uint32_t vertBase, vertCount;
        uint32_t triBase, triCount;
        std::vector<parametric::OpticalPiece> opticalPieces{};
        uint8_t spectrum = 0;
        bool aggregate = false;
    };
    std::vector<MeshRange> m_meshRanges;
    uint32_t m_surfaceMesh = UINT32_MAX;
    struct MeshInstanceRecord {
        std::string name;
        parametric::Transform xform;
        uint32_t materialId;
        uint32_t meshId;
        bool castsCaustics;
        bool updateProbe = false;
        bool moves = false; // has moved since loading, so its light cannot be kept
        bool ground = false; // land whose corners carry colors
        bool plant = false; // scatter slot with bark and leaves up close
        bool falls = false; // a body on a land, see live_fall.h
        bool awake = false; // and in motion
        uint32_t tile = 0; // of a landscape: its level, and in the bit above whether it is an odd one
    };
    std::vector<MeshInstanceRecord> m_meshInstances;
    std::vector<parametric::GPUMeshInstance> m_uploadedInstances;
    // Bounded projectors can retain one sheet per source and band.
    std::vector<MeshInstanceRecord> m_sheetInstances;
    VkDeviceSize m_sheetBytes = 0;
    uint32_t m_sheetBands = 0; // Zero if no retained spectral layers are valid.
    bool m_verifySheets = false;
    uint64_t changedFootprint() const;
    std::unique_ptr<PhysicsWorld> m_physics;
    std::map<std::string,uint32_t> m_bodyMeshes;
    void initPhysics(const parametric::PhysicsScene&);
    void resetPhysicsCamera();
    VkBuffer m_meshInstanceBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_meshInstanceBufferMemory = VK_NULL_HANDLE;
    bool m_autoSpin = false;       // Spin the first instance every frame
    float m_orbitSpeed = 0;
    std::array<float, 5> m_reportedOrbit{};
    std::optional<Place> m_reportedPlace;
    std::optional<Place> m_recordedPlace; // of the last frame, for pictures of it
    bool m_outdated = false; // a command has come since that frame
    uint32_t m_totalFrames = 0;    // Frames rendered, including frames during motion

    // GPU frame timing: a ring of timestamp query pools, read back three frames later
    static constexpr int TIMESTAMP_RING = 3;
    VkQueryPool m_timestampPools[TIMESTAMP_RING] = {};
    bool m_timestampWritten[TIMESTAMP_RING] = {};
    // With RAY_LOG_FRAMES or figures, the GPU time of each part of a frame.
    static constexpr uint32_t mostMarks = 24;
    VkQueryPool m_markPools[TIMESTAMP_RING] = {};
    std::vector<const char*> m_marks[TIMESTAMP_RING];
    void mark(VkCommandBuffer cmd, const char* ended);
    bool m_marking = false; // this frame
    void createMarkPools();
    std::shared_ptr<stats::Frames> m_stats; // empty unless somebody wants figures
    bool m_statsForTerminal = false;
    void jumped(); // the camera is somewhere else now, which is no flight
    void describe(stats::Figures& to); // all that is no matter of frames
    bool m_showFigures = false, m_hudSolid = false;
    QVector2D m_discCentre{};
    int m_opticsProfile = 0;
    bool m_wetLens = false;
    bool m_windscreen = false;
    float m_liquidContact = 0, m_airSpeed = 0;
    SpectralRequest m_requestedMapping;
    SpectralView m_spectrum; // evaluated for the recorded frame
    SpectralView spectralView() const;
    bool m_bareGround = false;
    QElapsedTimer m_navigationClock;
    int m_hudMode = 0;
    void updatePlate();
    struct StatsPlate;
    std::shared_ptr<StatsPlate> m_statsPlate; // empty unless they are on the picture
    void refreshStats();
    void drawStats(VkCommandBuffer cmd, uint32_t width, uint32_t height);
    void releaseStatsPlate();
    // The rays that a frame asked for, in m_feedback behind the counts of all frames.
    VkDeviceSize raysAsked(int frame) const { return (4 * QVulkanWindow::MAX_CONCURRENT_FRAME_COUNT + 2 * frame) * sizeof(uint32_t); }
    void noteFrame(double ms);
    void readMemory(stats::Figures& to) const;
    void levelStats(stats::Figures& to) const;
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
    VkBuffer m_imageBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_imageBufferMemory = VK_NULL_HANDLE;
    struct Picture { VkImage image; VkImageView view; };
    struct Pictures {
        std::vector<Picture> images;
        std::vector<VkDeviceMemory> memory;
        size_t bytes = 0;
    };
    Pictures m_pictures; // the first is white
    std::array<Pictures,2> m_sheetPictures; // private base and detail, never shared with other spheres
    size_t m_sheetBudget = 0;
    uint32_t m_pictureSlots = 1; // descriptor capacity, including any white aliases
    VkSampler m_pictureSampler = VK_NULL_HANDLE;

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
    VkPipeline m_reversePipeline = VK_NULL_HANDLE;
    VkBuffer m_guideBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_guideMemory = VK_NULL_HANDLE;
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
    float m_dispersionOverride = -1;
    bool m_causticsNeedUpdate = true;    // Clear the hash and restart accumulation next frame
    bool m_lightGridNeeded = false;      // Analytic refractors or a shared projector
    bool m_solarMesh = false;           // Refractive mesh instances illuminated by the sun
    bool m_interleaveSun = false;        // Mesh solar passes rotate RGB after two full passes
    bool m_causticsActive = false;       // Scene has refractive materials to trace
    uint32_t m_causticPasses = 0;        // Sheet passes since the last clear (seeds the jitter)
    parametric::RenderSettings m_render;  // Scene render directives
    bool m_causticGridFromCli = false;    // --caustic-grid wins over the scene's setting
    uint32_t m_causticPhotonGrid = 384;  // Light grid per pass: grid^2 cells
    static constexpr uint32_t CAUSTIC_MAX_GRID = 512;
    float m_causticGridCenter[3] = {0, 0, 0};  // Bounding sphere of refractive geometry
    float m_causticGridExtent = 10.0f;
    void updateCausticGridBounds();
    VkBuffer m_causticSheetBuffer = VK_NULL_HANDLE;   // (grid+1)^2 sheet vertices
    VkDeviceMemory m_causticSheetBufferMemory = VK_NULL_HANDLE;
    VkBuffer m_causticMeshSheetBuffer = VK_NULL_HANDLE;   // One record per vertex of every mesh instance
    VkDeviceMemory m_causticMeshSheetBufferMemory = VK_NULL_HANDLE;

    // Hardware ray tracing acceleration structures (VK_KHR_ray_query)
    struct AccelerationStructure {
        VkAccelerationStructureKHR handle = VK_NULL_HANDLE;
        VkBuffer buffer = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
    };
    std::vector<AccelerationStructure> m_bottomLevels;
    std::vector<uint32_t> m_meshLevels; // the one of each mesh
    AccelerationStructure m_topLevel;
    // Every instance at its place in the world, see world_tree.cpp
    struct WorldTree;
    std::shared_ptr<WorldTree> m_worldTree;
    bool manyInstances() const { return m_land || (!m_physics && !m_causticsActive && m_meshInstances.size() >= 32 && qEnvironmentVariable("RAY_WORLD_TREE") != "0"); }
    bool m_treeDirty = false;
    QString m_frameNotes; // for RAY_LOG_FRAMES
    FrameLog m_frameLog;
    struct LiveLand; // see live_land.h
    std::shared_ptr<LiveLand> m_land;
    struct LiveFall; // see live_fall.h
    std::shared_ptr<LiveFall> m_falls; // on a land
    int m_dropped = 0;
    QVector3D m_walkSpeed; // of the walker, in units of the scene a second
    bool m_landChanged = false, m_landStarted = false;
    bool m_frameMoved = false; // the scene has moved along with the camera, not the camera in it
    void uploadLights(VkCommandBuffer cmd);
    static void updateStorage(QVulkanDeviceFunctions* dev, VkCommandBuffer cmd, VkBuffer buffer, size_t size, const void* data, VkDeviceSize start = 0);
    std::optional<double> m_surfaceGravity;
    std::array<float, 2> m_wind{};
    static double skyStart() {
        const double at = qEnvironmentVariable("RAY_SKY_START").toDouble();
        return std::isfinite(at) ? std::clamp(at, 0., 1e6) : 0;
    }
    double m_windTime = skyStart(), m_windFrom = 0; // clouds stand where they were at m_windFrom
    bool windy() const { return m_worldTree && (m_wind[0] || m_wind[1]); }
    QVector3D cloudDrift() const { return {float(m_wind[0] * (m_windTime - m_windFrom)), 0, float(m_wind[1] * (m_windTime - m_windFrom))}; }
    void moveInstances(VkCommandBuffer cmd, uint32_t first, uint32_t count);
    struct LevelPass;
    std::shared_ptr<LevelPass> m_levelPass;
    uint64_t m_opticalPieces = 0, m_groupedTriangles = 0;
    std::string m_gaussianFile;
    std::vector<parametric::Suspension> m_suspensions; // drops and ice, then those of the scene
    std::vector<std::string> m_suspensionNames;
    uint32_t suspensionRow(const std::string& name) const {
        const auto found = std::find(m_suspensionNames.begin(), m_suspensionNames.end(), name);
        return found == m_suspensionNames.end() ? 0 : uint32_t(found - m_suspensionNames.begin());
    }
    // For the shader: 0 without sheets above the heaps. Else 1, plus the row of
    // the sheets, plus 16 times that of the heaps.
    float sheetsAbove() const;
    float m_levelNear = 1, m_levelPixels = .6f, m_levelMargin = .2f, m_levelSharp = 1; // widths on screen: triangles above, coarsest splat
    float m_focusEdge = .5f; // the detail in a corner of the picture against the middle, see focus.h
    Focus focus() const;
    bool shapesReflect(bool onlyMetal = false) const; // so that things outside the view show in them
    uint32_t m_lateFrame = 0;
    uint32_t m_forgot = 0, m_forgotFrame = 0; // how often places on the ground forgot their rays, and when
    bool m_forgets = false;                   // they will as soon as they may again
    void pickLevels();
    bool levelsSettling() const;
    void settleLevels(); // go on drawing until a change has blended in
    bool lampsSettling() const; // or their light is still on its way
    QString levelStatus() const;
    bool drawsSun() const; // pass 7 of splat_resolve.comp does, and the camera shader leaves it out
    void reopenView(VkCommandBuffer cmd);
    void recordLevels(VkCommandBuffer cmd, RayPushConstants pc);
    uint32_t levelsSeen(const QVector3D& eye) const;
    void sendRays(VkCommandBuffer cmd, RayPushConstants pc, bool splats);
    void createWorldTree();
    void recordWorldTree(VkCommandBuffer cmd);

    // Ray tracing extension function pointers
    PFN_vkCreateAccelerationStructureKHR m_vkCreateAccelerationStructureKHR = nullptr;
    PFN_vkDestroyAccelerationStructureKHR m_vkDestroyAccelerationStructureKHR = nullptr;
    PFN_vkGetAccelerationStructureBuildSizesKHR m_vkGetAccelerationStructureBuildSizesKHR = nullptr;
    PFN_vkCmdBuildAccelerationStructuresKHR m_vkCmdBuildAccelerationStructuresKHR = nullptr;
    PFN_vkGetBufferDeviceAddressKHR m_vkGetBufferDeviceAddressKHR = nullptr;
    PFN_vkGetAccelerationStructureDeviceAddressKHR m_vkGetAccelerationStructureDeviceAddressKHR = nullptr;

    // Frame tracking
    qint64 m_budgetMs = 0;
    bool m_capturePending = false;
    bool m_ahead = false; // this frame did not wait for the screen
    bool m_hurry = false; // frames come late, so start them early
    uint32_t m_late = 0;  // a bit for each of the last frames
    uint32_t m_captureFrames = 0;
    uint32_t m_frameIndex = 0;
    bool m_needsImageTransition = true;
    bool m_scenePrepared = false;
    QElapsedTimer m_frameTimer;
    stats::RenderRate m_renderRate;
    qint64 m_lastFrameTime = 0, m_lastFrameTitle = 0;
    uint32_t m_meterMicros = 16667;

    // Helpers
    VkShaderModule createShaderModule(const QString& path, bool optional = false);
    void createStorageImage();
    void createSceneBuffers();
    void createMeshBuffers();
    uint32_t appendLocalMesh(const parametric::Mesh& mesh);  // Returns mesh id (index into m_meshRanges)
    void uploadMeshInstances(VkCommandBuffer cmd);
    bool m_meshDirty = true;
    void createCSGBuffers();
    void createMaterialBuffer();
    void createImageBuffer();
    void uploadPictures(const std::vector<texture::Compressed>& pictures);
    void uploadImages(const std::vector<texture::Compressed>& pictures, Pictures& target);
    bool replaceSheet(const EpochSheet& sheet, distant::Surface& map);
    void releaseImages(Pictures& pictures);
    void bindPictures();
    void destroyPictures();
    void createLightBuffer();

    void createEmissiveLightBuffer();
    void createGaussianBuffer();
    void createDescriptorSet();
    void createComputePipeline();
    bool indexedSun() const;
    void createCausticsPipeline();
    void scanCausticSources();
    void recordCausticsPass(VkCommandBuffer cmdBuf);
    void recordComputeCommands(VkCommandBuffer cmdBuf);

    // Hardware ray tracing (VK_KHR_ray_query)
    void loadRayTracingFunctions();
    void buildAccelerationStructures();

    uint32_t findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties);
    bool tryBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags properties,
                   VkBuffer& buffer, VkDeviceMemory& memory);
    bool createDirectBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VkBuffer& buffer, VkDeviceMemory& memory);
    void createBuffer(VkDeviceSize size, VkBufferUsageFlags usage,
                      VkMemoryPropertyFlags properties, VkBuffer& buffer,
                      VkDeviceMemory& memory);
    void findEmissiveLights();  // Scan CSG roots for emissive materials
    void createImage(uint32_t width, uint32_t height, VkFormat format,
                     VkImageUsageFlags usage, VkImage& image, VkDeviceMemory& memory);
    VkImageView createImageView(VkImage image, VkFormat format, VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT);
    void transitionImageLayout(VkCommandBuffer cmdBuf, VkImage image,
                               VkImageLayout oldLayout, VkImageLayout newLayout,
                               VkAccessFlags srcAccess, VkAccessFlags dstAccess,
                               VkPipelineStageFlags srcStage, VkPipelineStageFlags dstStage);
};

class RayWindow : public QVulkanWindow {
    Q_OBJECT
public:
    // The swapchain and the device have to go before the surface. Qt sees to it
    // in event(), which ~QWindow no longer reaches. A widget around the window
    // does the same, but a window of its own has none.
    ~RayWindow() override { destroy(); }
    bool event(QEvent* event) override;
    QVulkanWindowRenderer* createRenderer() override;

    RayRenderer* renderer() const { return m_renderer; }
    bool showingScene() const { return !m_scene && m_renderer && m_renderer->totalFrames(); }
    bool canReplaceScene(bool withView) const;
    bool setWalking(bool on);
    RayWindow();
    void resumeLook() { m_wantsPointer = true; if (isActive()) holdPointer(true); }
    bool looking() const { return m_wantsPointer; }
    const pointer::Gesture& gesture() const { return m_gesture; }
    void setPointerEase(std::optional<int> ms) { m_pointerEase = ms; }
    int pointerEaseMs() const { return m_pointerEase.value_or(m_gesture.controls.easeMs); }
    bool steeredBy(int key) const; // while the picture has the pointer
    // Lets this widget around the window take the mouse and the keys for it.
    // Otherwise the desktop gives the keyboard to the window on a click, and
    // nobody has it once the window goes with its scene.
    void takeInputFrom(QWidget& widget);
    // Runs a command as if it had been typed. Keys use it.
    std::function<bool(const QJsonArray&)> command;

    bool stays() const { return m_screenshotFilename.isEmpty(); } // open, and not for one picture from the command line
    // Screenshot on start: takes screenshot after N frames then optionally exits
    void setScreenshotOnStart(const QString& filename, uint32_t waitFrames = 30, bool exitAfter = true) {
        m_screenshotFilename = filename;
        m_screenshotWaitFrames = waitFrames;
        m_screenshotExitAfter = exitAfter;
    }

    // Scene file path (empty = use default scenes/showcase/demo.scene)
    void setScene(const QString& path, std::unique_ptr<parametric::SceneData> scene,
                  std::optional<parametric::SceneData::Viewpoint> launch = {}, QString token = {}) {
        m_launchRestore = std::move(token);
        m_scenePath = path;
        m_scene = std::move(scene);
        m_launchView = launch;
    }
    QString takeLaunchRestore() { return std::exchange(m_launchRestore, {}); }
    std::optional<parametric::SceneData::Viewpoint> takeLaunchView();
    void setSpinOnStart(bool on) { m_spinOnStart = on; }
    void countFrames() { m_countFrames = true; }
    void showStats(bool on) { m_showStats = on; }
    void setOrbitOnStart(bool on) { m_orbitOnStart = on; }
    void setRefinementBudget(qint64 ms) { m_budgetMs = ms; }
    void setExposure(float stops, bool adapts, bool centered) { m_exposure = stops, m_eyeAdapts = adapts, m_centered = centered; }
    void setOptics(DisplayOptics request) {
        m_optics = request;
        if (m_renderer) m_renderer->setOptics(request);
    }
    void setWindscreen(bool on) {
        m_windscreen = on;
        if (m_renderer) m_renderer->setWindscreen(on);
    }
    void setMappingRequest(const SpectralRequest& request) {
        m_mapping = request;
        if (m_renderer) m_renderer->setMappingRequest(request);
    }
    void setDispersion(float value) { m_initialDispersion = value; }
    void setCausticGrid(uint32_t grid) { m_causticGrid = grid; }
    const QString& scenePath() const { return m_scenePath; }

signals:
    void firstFrame();
    void exportProgress(int view, int views);
    void exportFinished(const QString& path, bool ok);
    void splatOverlayChanged(bool geometry, bool caustics);
    void lightMemoryChanged(bool on);
    void shadowCacheChanged(bool on);
    void liveSplatsChanged(bool on, int count, float size);
    void exposureChanged(float stops, bool adapts, bool centered);
    void statsChanged(bool shown);
    void contactsChanged(size_t tiles, size_t capacity, size_t faces, size_t evictions);
    void orbitChanged(float x, float y, float z, float distance, float degreesPerSecond);
    void placeChanged(); // on a planet
    void bodiesChanged(const std::vector<PhysicsWorld::Instance>&, int selected, bool paused);
    void walkChanged(bool on);
    void arrived(); // where goto has sent the camera
    void viewRestored(bool completed);
    void epochApplied(qint64 request, const QJsonObject& view);
    void closeRequested();

public slots:
    void checkScreenshotReady();

protected:
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;

private:
    class Surface;
    std::unique_ptr<RayRenderer> makeRenderer();
    RayRenderer* m_renderer = nullptr;
    DisplayOptics m_optics;
    bool m_windscreen = false;
    SpectralRequest m_mapping; // session request survives replacing the renderer
    QPointF m_lastMousePos;
    enum class Drag { None, Look, Orbit, Pan, Ground, Grab };
    Drag drag = Drag::None;
    bool pointerRay(QPointF point, bool pick);
    void focusOutEvent(QFocusEvent*) override;
    void focusInEvent(QFocusEvent*) override;

    bool walking() const;
    bool walkKey(QKeyEvent* event, bool down);
    void walkMouse(QMouseEvent* event);
    void holdPointer(bool on);
    void hideCursor(bool hide);
    QPointer<QWidget> m_shell;
    void centerPointer();
    PointerHold::Point pointerCenter() const;
    PointerHold m_pointer;
    pointer::Gesture m_gesture;
    std::optional<int> m_pointerEase;
    QPointF m_pressAt;
    std::optional<RayCamera::Vec> m_dragPivot;
    QSet<int> m_walkKeys;
    quint64 m_lastSpace = 0;
    bool m_holding = false, m_keyboard = false, m_wantsPointer = false;
    bool eventFilter(QObject* container, QEvent* event) override;

    qint64 m_budgetMs = 0;
    QString m_launchRestore;
    std::optional<parametric::SceneData::Viewpoint> m_launchView;
    bool m_spinOnStart = false;
    bool m_countFrames = false, m_showStats = false;
    bool m_orbitOnStart = false;
    float m_exposure = 0;
    bool m_eyeAdapts = true, m_centered = false;
    float m_initialDispersion = -1;
    uint32_t m_causticGrid = 0;  // 0 = default

    // Screenshot on start
    QString m_screenshotFilename;
    uint32_t m_screenshotWaitFrames = 0;
    bool m_screenshotExitAfter = false;

    // Scene file
    std::unique_ptr<parametric::SceneData> m_scene;
    QString m_scenePath;
};
