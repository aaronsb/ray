#pragma once
#include "live_land.h"
#include "land_solids.h"
#include "lamp_tree.h"
#include <map>

// Falling bodies on a land, in the picture. Fall simulates them. This reads
// their positions once per frame and moves their instances. Without bodies it
// costs memory for three small meshes, and no time.
struct RayRenderer::LiveFall {
    LiveFall(RayRenderer& renderer, float bounce);
    // Puts a thing in front of the camera: ball, box, teapot or lamp. Thrown,
    // it is faster and also gets the speed of the camera, in the scene.
    bool drop(const std::string& what, const QVector3D* carried = nullptr);
    // The lamps among them, as they stand in the scene, for frame `time`.
    void lamps(uint32_t time, std::vector<lamp_tree::Lamp>& out);
    void clear();
    std::string tell() const; // what there is, one line for each body
    void advance(double seconds);
    bool running() const { return fall && fall->running(); }
    // Into the scene as it lies now, after the land has moved it.
    void place(VkCommandBuffer cmd);
    // Ground and trunks around the walker. False while some are being made.
    bool surround(Walker& walker, const parametric::Vec3& eye, float reach);
    uint32_t count() const { return fall ? uint32_t(fall->count()) : 0; }

    RayRenderer& r;
    float bounce;
    uint32_t first = 0; // of the instances

  private:
    using Vec = LandFrame::Vec;
    std::shared_ptr<const LandSolids> solids;
    std::unique_ptr<Fall> fall;
    std::vector<std::array<float, 3>> pot;
    std::array<uint32_t, 3> meshes{};
    enum Placed : char { Moves, Rests, Hidden }; // in the last frame. The instance of a lamp is hidden once, and then stays there
    std::vector<Placed> rests;
    Vec placedFor{};         // the frame of the scene then
    uint32_t shown = 0;      // that the shaders know of
    std::vector<uint32_t> moved; // the frame plus 1 in which each last moved, for lamps
    std::map<Solids::Key, std::shared_ptr<const Solids::Piece>> ground; // of the walker
    const Walker* walks = nullptr;
    Vec walkedFor{};
    parametric::Transform toScene(const Vec& at, const parametric::Quat& turn) const;
};
