#pragma once
#include "live_land.h"
#include <QJsonObject>
#include "land_solids.h"
#include "walker_ground.h"
#include "lamp_tree.h"

// Falling bodies on a land, in the picture. Fall simulates them. This reads
// their positions once per frame and moves their instances. Without bodies it
// costs memory for three small meshes, and no time: the shaders for bodies are
// others, which are made in the background and used while there are any.
struct RayRenderer::LiveFall {
    LiveFall(RayRenderer& renderer, float bounce, const std::optional<parametric::LocalSolid>& solid);
    // Puts a thing in front of the camera: ball, box, teapot or lamp. Thrown,
    // it is faster and also gets the speed of the camera, in the scene.
    bool drop(const std::string& what, const QVector3D* carried = nullptr);
    // The lamps among them, as they stand in the scene, for frame `time`.
    void lamps(uint32_t time, std::vector<lamp_tree::Lamp>& out);
    void clear();
    QJsonObject observations() const;
    bool awaitingWaveStep(double epoch) const;
    std::string tell() const; // what there is, one line for each body
    void advance(double seconds);
    bool running() const { return fall && fall->running(); }
    // Into the scene as it lies now, after the land has moved it.
    void place(VkCommandBuffer cmd);
    // The buffers of the graphics card are gone, so the next frame places all.
    void release() { shown = 0, placed = contact = false; }
    // Ground and trunks around the walker, so high above the ground. False while
    // they are not solid.
    bool surround(Walker& walker, float above);
    void leave(Walker& walker) { around.forget(walker); } // for another place
    bool waits() const { return pendingSolid || bool(waiting); }
    uint32_t count() const { return fall ? uint32_t(fall->count()) : 0; }

    RayRenderer& r;
    float bounce;
    uint32_t first = 0; // of the instances

  private:
    using Vec = LandFrame::Vec;
    std::shared_ptr<const LandSolids> solids;
    std::unique_ptr<Fall> fall;
    std::optional<parametric::LocalSolid> solid;
    uint32_t solidMesh = 0;
    uint64_t solidBorn = 0; // identifies the box even if a later drop reuses its slot
    bool pendingSolid = false, failedSolid = false;
    void prepareFall();
    void releaseSolid();
    void added(size_t number);
    std::optional<WaveClock> appliedClock, appliedLakeClock;
    double seaRate = 0, lakeRate = 0; // wave seconds per simulated second
    std::vector<std::array<float, 3>> pot;
    std::array<uint32_t, 3> meshes{};
    std::optional<std::pair<std::string, bool>> waiting; // for the shaders: what, and whether it is thrown
    enum Placed : char { Moves, Rests, Hidden }; // in the last frame. The instance of a lamp is hidden once, and then stays there
    std::vector<Placed> rests;
    Vec placedFor{};         // the frame of the scene then
    bool placed = false;     // since the buffers are there
    bool contact = false; // a support plane accompanies the submitted hull
    uint32_t shown = 0;      // that the shaders know of
    std::vector<uint32_t> moved; // the frame plus 1 in which each last moved, for lamps
    WalkerGround around;
    parametric::Transform toScene(const Vec& at, const parametric::Quat& turn) const;
};
