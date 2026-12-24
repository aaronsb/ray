#pragma once
#include "live_land.h"
#include "land_solids.h"
#include <map>

// Things that fall on a land, in the picture. Fall works out where they are.
// This asks it once a frame and puts them there. Without any, it costs three
// small meshes.
struct RayRenderer::LiveFall {
    LiveFall(RayRenderer& renderer, float bounce);
    // Puts a thing in front of the camera: ball, box or teapot.
    bool drop(const std::string& what);
    void clear();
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
    bool moved = false; // in this frame

  private:
    using Vec = LandFrame::Vec;
    std::shared_ptr<const LandSolids> solids;
    std::unique_ptr<Fall> fall;
    std::vector<std::array<float, 3>> pot;
    std::array<uint32_t, 3> meshes{};
    std::vector<char> rests; // and stand where they stood in the last frame
    Vec placedFor{};         // the frame of the scene then
    std::map<Solids::Key, std::shared_ptr<const Solids::Piece>> ground; // of the walker
    const Walker* walks = nullptr;
    Vec walkedFor{};
    std::multimap<uint32_t, std::string> script; // RAY_DROP, for pictures: 30:ball,60:throw
    parametric::Transform toScene(const Vec& at, const parametric::Quat& turn) const;
};
