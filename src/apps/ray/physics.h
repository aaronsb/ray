#pragma once
#include "scene/scene_loader.h"
#include "transform.h"
#include <memory>

// The simulation owns its collision shapes. Vulkan consumes only local meshes
// and snapshots of the rigid transforms in creation order.
class PhysicsWorld {
  public:
    static constexpr size_t capacity = parametric::PhysicsScene::capacity;
    struct SurfaceStats {
        size_t warmTiles, fineFaces, totalFaces;
        size_t capacity, byteLimit, evictions, generatedFaces;
    };
    SurfaceStats surfaceStats() const;
    // Packed world-space triangle vertices for the geometry inspector.
    std::vector<float> contactTriangles() const;
    // Stream capture evidence once, during the GPU upload.
    void sampleSplat(const float* xyzOpacity, unsigned normalAxis);
    void finishSplats();
    struct Instance {
        std::string shape, material;
        parametric::Transform transform;
        bool fixed;
        bool updateProbe = false;
    };
    explicit PhysicsWorld(const parametric::PhysicsScene&);
    ~PhysicsWorld();
    const parametric::PhysicsScene& scene() const;
    const std::map<std::string, parametric::Mesh>& meshes() const;
    bool command(const std::string& op, const std::string& name = {});
    bool key(const std::string&);
    bool move(size_t index, float x, float y, float z);
    using Vec = parametric::PhysicsScene::Vec;
    bool select(int index);
    int selected() const;
    bool paused() const;
    bool impulse(size_t index, float x, float y, float z);
    // Ray direction is unnormalized, with unit depth along the view axis.
    bool pick(Vec origin, Vec direction);
    void drag(Vec origin, Vec direction);
    void release();
    bool advance(double seconds);
    bool running() const;
    std::vector<Instance> instances() const;
    std::optional<Instance> chain() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
