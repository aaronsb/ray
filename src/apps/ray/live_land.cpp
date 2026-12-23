#include "live_land.h"
#include <QElapsedTimer>
#include <QVulkanFunctions>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <future>

namespace {
// The ground bends down with distance from the middle, as on the Earth.
double bend(double x, double z) { return (x * x + z * z) / (2 * 6371000.); }
constexpr uint32_t standMaterial = 0xffffff00u; // as in field/clouds.glsl
uint64_t keyOf(const parametric::Land::Tile& t) { return uint64_t(t.face) << 60 | uint64_t(t.level) << 54 | uint64_t(t.x) << 27 | uint64_t(t.z); }
} // namespace

RayRenderer::LiveLand::LiveLand(RayRenderer& renderer, int64_t seed, const std::vector<uint32_t>& meshes, uint32_t covers)
    : r(renderer), land(seed), models(meshes), groundOwner(groundSlots), treeOwner(treeSlots), smallOwner(smallSlots) {
    const auto& range = r.m_meshRanges[covers];
    for (uint32_t i = 0; i < range.triCount; ++i) coverMaterial.push_back(r.m_meshTriangles[range.triBase + i].materialId);
    for (const auto& m : Land::models()) {
        const std::string name = m.name;
        isSmall.push_back(name == "bush" || name == "fern" || name == "grass");
    }
    // Every slot of ground is a mesh from the start, so that its hierarchy
    // and its part of the buffers exist. Flat squares fill them until then.
    firstMesh = uint32_t(r.m_meshRanges.size());
    std::vector<parametric::GPUTriangle> faces;
    auto at = [](int i, int j) { return uint32_t(j * side + i); };
    for (int j = 0; j < Land::cells; ++j)
        for (int i = 0; i < Land::cells; ++i) {
            faces.push_back({at(i, j), at(i + 1, j), at(i + 1, j + 1), 0});
            faces.push_back({at(i, j), at(i + 1, j + 1), at(i, j + 1), 0});
        }
    for (int edge = 0; edge < 4; ++edge)
        for (int i = 0; i < Land::cells; ++i) {
            auto top = [&](int k) { return edge == 0 ? at(k, 0) : edge == 1 ? at(k, side - 1) : edge == 2 ? at(0, k) : at(side - 1, k); };
            const uint32_t foot = uint32_t(side * side + edge * side + i);
            faces.push_back({top(i), top(i + 1), foot, 0});
            faces.push_back({top(i + 1), foot + 1, foot, 0});
        }
    for (uint32_t slot = 0; slot < groundSlots; ++slot) {
        const auto vertBase = uint32_t(r.m_meshVertices.size()), triBase = uint32_t(r.m_meshTriangles.size());
        for (uint32_t k = 0; k < vertsEach; ++k) r.m_meshVertices.push_back({float(k % side), 0, float(k / side), 0, 1, 0, 0, 0});
        for (auto f : faces) r.m_meshTriangles.push_back({f.v0 + vertBase, f.v1 + vertBase, f.v2 + vertBase, coverMaterial[0]});
        r.m_meshBounds.push_back({0, -1e4f, 0, triBase, float(Land::side), 1e4f, float(Land::side), trisEach});
        r.m_meshRanges.push_back({vertBase, vertsEach, triBase, trisEach});
    }
    auto add = [&](uint32_t mesh) {
        MeshInstanceRecord rec{};
        rec.xform.py = -1e6f;
        rec.materialId = UINT32_MAX;
        rec.meshId = mesh;
        r.m_meshInstances.push_back(rec);
    };
    firstGround = uint32_t(r.m_meshInstances.size());
    others = firstGround - 1; // the last one carries the colors of the ground
    for (uint32_t i = 0; i < groundSlots; ++i) add(firstMesh + i), r.m_meshInstances.back().ground = true;
    firstTree = uint32_t(r.m_meshInstances.size());
    for (uint32_t i = 0; i < treeSlots * treesEach; ++i) add(models[i % models.size()]);
    firstSmall = uint32_t(r.m_meshInstances.size());
    for (uint32_t i = 0; i < smallSlots * smallEach; ++i) add(models[i % models.size()]);
    const int count = std::clamp(int(std::thread::hardware_concurrency()) * 3 / 4, 1, 24);
    for (int i = 0; i < count; ++i) threads.emplace_back([this] { work(); });
}

RayRenderer::LiveLand::~LiveLand() {
    {
        std::lock_guard hold(lock);
        stop = true;
    }
    wake.notify_all();
    for (auto& t : threads) t.join();
}

void RayRenderer::LiveLand::releaseBuffers() {
    for (auto& m : maps) m.wait();
    maps.clear();
    for (auto& kind : nodes) {
        for (auto& [key, n] : kind) {
            std::unique_lock hold(lock);
            done.wait(hold, [&] { return n->made.load(std::memory_order_acquire); });
        }
        kind.clear();
    }
    for (auto* owners : {&groundOwner, &treeOwner, &smallOwner}) std::fill(owners->begin(), owners->end(), nullptr);
    for (auto& s : shown) s.clear();
    rebuilt.clear();
    frame = 0;
    auto* vk = r.m_devFuncs;
    const auto dev = r.m_window->device();
    if (vertexMap) vk->vkUnmapMemory(dev, r.m_meshVertexBufferMemory);
    if (triangleMap) vk->vkUnmapMemory(dev, r.m_meshTriBufferMemory);
    for (auto [buffer, memory] : {std::pair{&index, &indexMemory}, {&scratch, &scratchMemory}, {&spare, &spareMemory}}) {
        vk->vkDestroyBuffer(dev, *buffer, nullptr);
        vk->vkFreeMemory(dev, *memory, nullptr);
        *buffer = {}, *memory = {};
    }
    vertexMap = nullptr, triangleMap = nullptr, spareMap = nullptr;
}

void RayRenderer::LiveLand::createBuffers() {
    auto* vk = r.m_devFuncs;
    const auto dev = r.m_window->device();
    auto address = [&](VkBuffer buffer) {
        VkBufferDeviceAddressInfo info{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
        info.buffer = buffer;
        return r.m_vkGetBufferDeviceAddressKHR(dev, &info);
    };
    auto map = [&](VkDeviceMemory memory, auto*& to) {
        void* p = nullptr;
        if (vk->vkMapMemory(dev, memory, 0, VK_WHOLE_SIZE, 0, &p) != VK_SUCCESS) qFatal("Cannot map the land");
        to = static_cast<std::remove_reference_t<decltype(to)>>(p);
    };
    map(r.m_meshVertexBufferMemory, vertexMap);
    map(r.m_meshTriBufferMemory, triangleMap);
    vertexAddress = address(r.m_meshVertexBuffer);
    // All slots join their points alike.
    const auto& range = r.m_meshRanges[firstMesh];
    r.createBuffer(trisEach * 12, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, index, indexMemory);
    uint32_t* to = nullptr;
    map(indexMemory, to);
    for (uint32_t i = 0; i < trisEach; ++i) {
        const auto& t = r.m_meshTriangles[range.triBase + i];
        for (uint32_t v : {t.v0, t.v1, t.v2}) *to++ = v - range.vertBase;
    }
    vk->vkUnmapMemory(dev, indexMemory);
    indexAddress = address(index);
}

float RayRenderer::LiveLand::height(float x, float z) const { return float(land.height(x, z, 2) - bend(x, z)); }

// ---- Threads

void RayRenderer::LiveLand::work() {
    for (;;) {
        Node* n = nullptr;
        {
            std::unique_lock hold(lock);
            wake.wait(hold, [this] { return stop || !jobs.empty(); });
            if (stop) return;
            n = jobs.front();
            jobs.pop_front();
        }
        make(*n);
        {
            std::lock_guard hold(lock);
            n->made.store(true, std::memory_order_release);
        }
        done.notify_all();
    }
}

void RayRenderer::LiveLand::make(Node& n) const {
    const auto& t = n.tile;
    const auto ground = land.ground(t, t.level <= 2);
    n.low = 1e30f, n.high = -1e30f;
    std::vector<float> height(ground.height.size());
    for (int j = 0; j < side; ++j)
        for (int i = 0; i < side; ++i) {
            const size_t k = size_t(j) * side + i;
            height[k] = float(ground.height[k] - bend(t.west() + i * t.cell(), t.north() + j * t.cell()));
            n.low = std::min(n.low, height[k]), n.high = std::max(n.high, height[k]);
        }
    if (n.kind == Ground) {
        n.vertices.reserve(vertsEach);
        auto add = [&](int i, int j, float down) {
            const size_t k = size_t(j) * side + i;
            const auto& u = ground.normal[k];
            // The mean color of the cells around, as groundColor reads it.
            float sum[3]{}, count = 0;
            for (int b = std::max(0, j - 1); b < std::min(j + 1, Land::cells); ++b)
                for (int a = std::max(0, i - 1); a < std::min(i + 1, Land::cells); ++a, ++count)
                    for (int c = 0; c < 3; ++c) sum[c] += Land::coverColors[ground.cover[size_t(b) * Land::cells + a]][c];
            uint32_t packed = 0x3f000000u; // never the bits of a number that is none
            for (int c = 0; c < 3; ++c) packed |= uint32_t(std::lround(255 * std::sqrt(std::min(1.f, sum[c] / count)))) << 8 * c;
            float color;
            memcpy(&color, &packed, 4);
            n.vertices.push_back({float(i * t.cell()), height[k] - down, float(j * t.cell()), u[0], u[1], u[2], color, float(t.cell())});
        };
        for (int j = 0; j < side; ++j)
            for (int i = 0; i < side; ++i) add(i, j, 0);
        // Skirts hide the gaps to a coarser neighbor.
        const float down = float(4 * t.cell());
        for (int edge = 0; edge < 4; ++edge)
            for (int i = 0; i < side; ++i) edge < 2 ? add(i, edge ? side - 1 : 0, down) : add(edge == 3 ? side - 1 : 0, i, down);
        for (auto c : ground.cover) n.materials.push_back(coverMaterial[c]);
        return;
    }
    if (t.level == 0) {
        n.plants = land.plants(ground);
        for (auto& p : n.plants) p.y = float(p.y - bend(p.x, p.z));
        while (n.trees < n.plants.size() && !isSmall[n.plants[n.trees].model]) ++n.trees;
        n.trees = std::min(n.trees, treesEach);
        n.high += 50;
        return;
    }
    std::map<uint32_t, std::vector<SplatLevels::Piece>> pieces;
    QVector3D lo(1e30f, 1e30f, 1e30f), hi = -lo;
    auto add = [&](const SplatLevels::Piece& p, uint32_t material) {
        pieces[material].push_back(p);
        for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], p.at[k]), hi[k] = std::max(hi[k], p.at[k]);
    };
    if (t.level <= 2) {
        // The same trees as on the smallest tiles, each as a few Gaussians
        // merged from its model.
        std::vector<Tile> small{t};
        for (int level = t.level; level; --level) {
            std::vector<Tile> next;
            for (const auto& s : small)
                for (int i = 0; i < 4; ++i) next.push_back(s.child(i));
            small = std::move(next);
        }
        for (const auto& s : small)
            for (const auto& tree : land.plants(land.ground(s))) {
                if (isSmall[tree.model]) break; // trees come first
                const float turn = tree.turn * float(M_PI / 180), c = tree.scale * std::cos(turn), d = tree.scale * std::sin(turn);
                const QVector3D foot(tree.x, float(ground.at(tree.x, tree.z) - .1 - bend(tree.x, tree.z)), tree.z);
                for (const auto& g : r.m_worldTree->sketches[models[tree.model]][t.level - 1]) {
                    // Turned around y, as fromAxisAngle does it.
                    SplatLevels::Piece p;
                    p.at = foot + QVector3D(c * g.at[0] + d * g.at[2], tree.scale * g.at[1], c * g.at[2] - d * g.at[0]);
                    p.area = double(g.area) * tree.scale * tree.scale;
                    const float *m = g.shape, s1 = tree.scale;
                    p.cov = {c * c * m[0] + 2 * c * d * m[2] + d * d * m[5], s1 * (c * m[1] + d * m[4]), c * c * m[2] - c * d * m[0] + c * d * m[5] - d * d * m[2],
                             s1 * s1 * m[3], s1 * (c * m[4] - d * m[1]), d * d * m[0] - 2 * c * d * m[2] + c * c * m[5]};
                    for (int k : {0, 3, 5}) p.facing[k] = p.area / 3;
                    add(p, g.material);
                }
            }
    } else
    for (const auto& g : land.forest(ground)) {
        SplatLevels::Piece p;
        p.at = QVector3D(g.at[0], float(g.at[1] - bend(g.at[0], g.at[2])), g.at[2]);
        p.area = 2 * g.area; // half of a piece that faces any way shows
        for (int k = 0; k < 6; ++k) p.cov[k] = g.shape[k];
        for (int k : {0, 3, 5}) p.facing[k] = p.area / 3;
        add(p, standMaterial + uint32_t(g.kind) - 1);
    }
    if (pieces.empty()) return;
    n.splats.build(pieces, packNormal);
    n.asset.levels = n.splats.levels;
    n.asset.center = (lo + hi) / 2;
    n.asset.radius = (hi - lo).length() / 2 + float(t.cell());
    n.high += 50;
}

// ---- The quadtrees

RayRenderer::LiveLand::Node& RayRenderer::LiveLand::want(Kind kind, const Tile& tile) {
    auto& slot = nodes[kind][keyOf(tile)];
    if (!slot) {
        slot = std::make_unique<Node>();
        slot->kind = kind;
        slot->tile = tile;
        slot->stamp = ++stamps;
        ++pending;
        {
            std::lock_guard hold(lock);
            jobs.push_back(slot.get());
        }
        wake.notify_one();
    }
    slot->used = frame;
    return *slot;
}

// A tile gives way to four when its cells, or the Gaussians on them, would
// look too wide from here.
bool RayRenderer::LiveLand::splits(Node& n) const {
    const auto& t = n.tile;
    if (!t.level) return false;
    const float size = float(t.size());
    if (n.kind == Ground) return n.away < 1.5f * size;
    // Whole trees, then about 10 Gaussians for each, then 4, then stands.
    return n.away < (t.level == 1 ? reach : t.level == 2 ? sketchReach : 3.25f * size);
}

void RayRenderer::LiveLand::visit(Node& n) {
    const float x = float(n.tile.west()), z = float(n.tile.north()), size = float(n.tile.size());
    auto outside = [](float v, float lo, float hi) { return std::max({lo - v, v - hi, 0.f}); };
    n.away = QVector3D(outside(eye.x(), x, x + size), outside(eye.y(), n.low, n.high), outside(eye.z(), z, z + size)).length();
    if (splits(n)) {
        Node* child[4];
        bool all = true;
        for (int i = 0; i < 4; ++i) {
            child[i] = &want(n.kind, n.tile.child(i));
            all &= child[i]->ready;
        }
        if (all) {
            for (auto* c : child) visit(*c);
            return;
        }
    }
    shown[n.kind].push_back(&n);
}

void RayRenderer::LiveLand::update(VkCommandBuffer cmd, QVector3D at) {
    eye = at;
    ++frame;
    const bool first = frame == 1;
    std::vector<uint64_t> before[2];
    for (int k : {Ground, Forest})
        for (auto* n : shown[k]) before[k].push_back(n->stamp);
    while (!freed.empty() && freed.front().frame + 5 < frame) {
        const auto f = freed.front();
        freed.pop_front();
        auto next = gaps.emplace(f.first, f.count).first;
        if (auto after = std::next(next); after != gaps.end() && next->first + next->second == after->first) next->second += after->second, gaps.erase(after);
        if (next != gaps.begin())
            if (auto prior = std::prev(next); prior->first + prior->second == next->first) prior->second += next->second, gaps.erase(next);
    }
    {
        // Tiles that a fast camera has left behind need not be made.
        std::lock_guard hold(lock);
        jobs.erase(std::remove_if(jobs.begin(), jobs.end(), [&](Node* n) {
            if (n->used + 30 >= frame) return false;
            nodes[n->kind].erase(keyOf(n->tile));
            return true;
        }), jobs.end());
    }
    for (;;) {
        // Bring what the threads made to the GPU, the nearest first.
        std::vector<Node*> made;
        for (auto& kind : nodes)
            for (auto& [key, n] : kind)
                if (!n->ready && n->used + 2 >= frame && n->made.load(std::memory_order_acquire)) made.push_back(n.get());
        std::sort(made.begin(), made.end(), [](auto* a, auto* b) { return a->tile.level > b->tile.level; });
        QElapsedTimer spent;
        spent.start();
        bool full = false;
        for (auto* n : made) {
            if (!first && spent.nsecsElapsed() > 3000000) break;
            n->ready = place(cmd, *n);
            full |= !n->ready;
        }
        for (int k : {Ground, Forest}) {
            shown[k].clear();
            Node& root = want(Kind(k), Tile{0, Land::levels - 1, 0, 0});
            if (root.ready) visit(root);
        }
        // Everything is there before the first picture.
        pending = 0;
        for (auto& kind : nodes)
            for (auto& [key, n] : kind) pending += !n->ready && n->used == frame;
        static const bool report = qEnvironmentVariableIsSet("RAY_LOG_LAND");
        if (report) {
            int room[2]{}, tiles[2][Land::levels]{}, wait[2][Land::levels]{};
            size_t splats = 0;
            for (auto* o : groundOwner) room[0] += o != nullptr;
            for (auto* o : treeOwner) room[1] += o != nullptr;
            for (auto& kind : nodes)
                for (auto& [key, n] : kind) wait[n->kind][n->tile.level] += !n->ready, splats += n->first == UINT32_MAX ? 0 : n->splats.splats.size();
            for (auto& s : shown) for (auto* n : s) ++tiles[n->kind][n->tile.level];
            printf("land frame %llu full %d reach %.0f slots %d %d splats %.2f million\n", (unsigned long long)frame, full, reach, room[0], room[1], splats * 1e-6);
            for (int k = 0; k < 2; ++k, printf("\n")) for (int l = 0; l < Land::levels; ++l) printf(" %d+%d", tiles[k][l], wait[k][l]);
        }
        if (!first || !pending || full) break;
        std::unique_lock hold(lock);
        done.wait_for(hold, std::chrono::milliseconds(2));
    }
    // Fewer whole trees when there is too much of everything, until it fits.
    bool fits = makeRoom();
    size_t idle = 0;
    for (auto* n : treeOwner) idle += !n || n->used + 5 < frame;
    fits &= idle > treeSlots / 16;
    static const float most = qEnvironmentVariableIsSet("RAY_TREE_REACH") ? qEnvironmentVariable("RAY_TREE_REACH").toFloat() : treeReach;
    reach = fits ? std::min(most, reach * 1.02f) : reach * .97f;
    rebuild(cmd);
    // Grass and ferns only show close by.
    for (auto* n : shown[Forest]) {
        if (n->tile.level) continue;
        const uint32_t count = std::min(uint32_t(n->plants.size()) - n->trees, smallEach);
        if (n->small < 0 && n->away < smallReach && count) {
            n->small = take(smallOwner, &Node::small, *n);
            if (n->small >= 0) plant(cmd, smallBase(*n), n->plants.data() + n->trees, count), n->stamp = ++stamps;
        } else if (n->small >= 0 && n->away > smallReach + 60) {
            smallOwner[n->small] = nullptr;
            n->small = -1;
            n->stamp = ++stamps;
        }
    }
    changed = first;
    for (int k : {Ground, Forest}) {
        std::vector<uint64_t> now;
        for (auto* n : shown[k]) now.push_back(n->stamp);
        changed |= now != before[k];
    }
    // Forget tiles that nobody asked for in a while.
    if (frame % 64 == 0)
        for (auto& kind : nodes)
            for (auto it = kind.begin(); it != kind.end();) {
                Node& n = *it->second;
                if (n.used + 1200 < frame && n.made.load(std::memory_order_acquire)) drop(n), it = kind.erase(it);
                else ++it;
            }
    refreshMaps(cmd, first);
}

// ---- The GPU

// A free slot, or the one that was out of use for longest.
int RayRenderer::LiveLand::take(std::vector<Node*>& owners, int Node::* slot, Node& n) {
    int best = -1;
    for (size_t i = 0; i < owners.size(); ++i) {
        if (!owners[i]) { best = int(i); break; }
        if (owners[i]->used + 5 < frame && (best < 0 || owners[i]->used < owners[best]->used)) best = int(i);
    }
    if (best < 0) return -1;
    if (auto* old = owners[best]) {
        old->*slot = -1;
        old->stamp = ++stamps;
        if (slot == &Node::slot) old->ready = false;
    }
    owners[best] = &n;
    return best;
}

void RayRenderer::LiveLand::drop(Node& n) {
    if (n.slot >= 0) (n.kind == Ground ? groundOwner : treeOwner)[n.slot] = nullptr;
    if (n.small >= 0) smallOwner[n.small] = nullptr;
    if (n.first != UINT32_MAX) freed.push_back({frame, n.first, uint32_t(n.splats.splats.size())});
}

bool RayRenderer::LiveLand::place(VkCommandBuffer cmd, Node& n) {
    if (n.kind == Forest && n.tile.level) return store(n);
    if (n.slot < 0) n.slot = n.kind == Ground ? take(groundOwner, &Node::slot, n) : take(treeOwner, &Node::slot, n);
    if (n.slot < 0) return false;
    if (n.kind == Forest) {
        plant(cmd, treeBase(n), n.plants.data(), n.trees);
        return true;
    }
    const auto& range = r.m_meshRanges[firstMesh + n.slot];
    memcpy(vertexMap + range.vertBase, n.vertices.data(), n.vertices.size() * sizeof(n.vertices[0]));
    for (uint32_t i = 0; i < trisEach; ++i) {
        auto t = r.m_meshTriangles[range.triBase + i];
        // The skirt looks like the cell above it.
        uint32_t cell = i / 2;
        if (cell >= n.materials.size()) {
            const uint32_t k = cell - uint32_t(n.materials.size()), edge = k / Land::cells, along = k % Land::cells, last = Land::cells - 1;
            cell = edge == 0 ? along : edge == 1 ? last * Land::cells + along : edge == 2 ? along * Land::cells : along * Land::cells + last;
        }
        t.materialId = n.materials[cell];
        triangleMap[range.triBase + i] = t;
    }
    auto& rec = r.m_meshInstances[groundBase(n)];
    rec.xform = {};
    rec.xform.px = float(n.tile.west());
    rec.xform.pz = float(n.tile.north());
    r.moveInstances(cmd, groundBase(n), 1);
    rebuilt.push_back(&n);
    return true;
}

void RayRenderer::LiveLand::plant(VkCommandBuffer cmd, uint32_t base, const Land::Plant* from, uint32_t count) {
    for (uint32_t i = 0; i < count; ++i) {
        auto& rec = r.m_meshInstances[base + i];
        const auto& p = from[i];
        rec.meshId = models[p.model];
        rec.xform.px = p.x, rec.xform.py = p.y, rec.xform.pz = p.z;
        rec.xform.scale = p.scale;
        rec.xform.rotation = parametric::Quat::fromAxisAngle(0, 1, 0, p.turn * float(M_PI / 180));
    }
    if (count) r.moveInstances(cmd, base, count);
}

void RayRenderer::LiveLand::rebuild(VkCommandBuffer cmd) {
    if (rebuilt.empty()) return;
    constexpr uint32_t together = 16;
    const auto dev = r.m_window->device();
    VkAccelerationStructureGeometryKHR geometry{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
    geometry.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
    geometry.flags = VK_GEOMETRY_OPAQUE_BIT_KHR; // as buildAccelerationStructures made it
    auto& data = geometry.geometry.triangles;
    data.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
    data.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
    data.vertexData.deviceAddress = vertexAddress;
    data.vertexStride = sizeof(parametric::GPUVertex);
    data.maxVertex = uint32_t(r.m_meshVertices.size() - 1);
    data.indexType = VK_INDEX_TYPE_UINT32;
    data.indexData.deviceAddress = indexAddress;
    VkAccelerationStructureBuildGeometryInfoKHR info{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
    info.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
    info.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
    info.geometryCount = 1;
    info.pGeometries = &geometry;
    constexpr VkDeviceSize alignment = 256;
    if (!scratch) {
        VkAccelerationStructureBuildSizesInfoKHR sizes{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
        const uint32_t count = trisEach;
        r.m_vkGetAccelerationStructureBuildSizesKHR(dev, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &info, &count, &sizes);
        scratchEach = (sizes.buildScratchSize + alignment - 1) & ~(alignment - 1);
        r.createBuffer(scratchEach * together + alignment, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                       VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, scratch, scratchMemory);
        VkBufferDeviceAddressInfo where{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
        where.buffer = scratch;
        scratchAddress = (r.m_vkGetBufferDeviceAddressKHR(dev, &where) + alignment - 1) & ~(alignment - 1);
    }
    info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
    for (size_t from = 0; from < rebuilt.size(); from += together) {
        std::vector<VkAccelerationStructureBuildGeometryInfoKHR> builds;
        std::vector<VkAccelerationStructureBuildRangeInfoKHR> ranges;
        for (size_t i = from; i < std::min(rebuilt.size(), from + together); ++i) {
            const uint32_t mesh = firstMesh + rebuilt[i]->slot;
            info.dstAccelerationStructure = r.m_bottomLevels[r.m_meshLevels[mesh]].handle;
            info.scratchData.deviceAddress = scratchAddress + (i - from) * scratchEach;
            builds.push_back(info);
            ranges.push_back({trisEach, 0, r.m_meshRanges[mesh].vertBase, 0});
        }
        std::vector<const VkAccelerationStructureBuildRangeInfoKHR*> pointers;
        for (const auto& range : ranges) pointers.push_back(&range);
        VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        b.srcAccessMask = b.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
        constexpr auto building = VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
        r.m_devFuncs->vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | building, building, 0, 1, &b, 0, nullptr, 0, nullptr);
        r.m_vkCmdBuildAccelerationStructuresKHR(cmd, uint32_t(builds.size()), builds.data(), pointers.data());
    }
    rebuilt.clear();
}

void RayRenderer::LiveLand::lend(SplatLevels::Splat* to, uint32_t first, uint32_t count) {
    splatMap = to;
    gaps.clear();
    freed.clear();
    if (to) gaps[first] = count;
    for (auto& [key, n] : nodes[Forest])
        if (n->tile.level) {
            n->first = UINT32_MAX;
            // One that finds no place comes back when it is asked for.
            if (n->ready && to) n->ready = store(*n);
        }
}

// Keep some of the buffer free ahead of time. Tiles that are out of use for
// longest go first, and their place is free once no frame in flight reads it.
// Returns false when all that is left is in use.
bool RayRenderer::LiveLand::makeRoom() {
    constexpr size_t enough = 1500000;
    size_t room = 0;
    for (const auto& [first, count] : gaps) room += count;
    for (const auto& f : freed) room += f.count;
    if (!splatMap || room >= enough) return true;
    std::vector<Node*> idle;
    for (auto& [key, n] : nodes[Forest])
        if (n->first != UINT32_MAX && n->used + 5 < frame) idle.push_back(n.get());
    std::sort(idle.begin(), idle.end(), [](auto* a, auto* b) { return a->used < b->used; });
    for (auto* n : idle) {
        if (room >= enough) break;
        const auto count = uint32_t(n->splats.splats.size());
        freed.push_back({frame, n->first, count});
        n->first = UINT32_MAX;
        n->ready = false;
        room += count;
    }
    return room >= enough / 4;
}

bool RayRenderer::LiveLand::store(Node& n) {
    const auto count = uint32_t(n.splats.splats.size());
    if (!splatMap || !count) return true; // traced only, or bare land
    if (n.first != UINT32_MAX) return true;
    auto gap = std::find_if(gaps.begin(), gaps.end(), [&](const auto& g) { return g.second >= count; });
    if (gap == gaps.end()) return false; // makeRoom has some ready in a few frames
    n.first = gap->first;
    const uint32_t rest = gap->second - count;
    gaps.erase(gap);
    if (rest) gaps[n.first + count] = rest;
    auto copy = n.splats.splats;
    for (auto& s : copy) s.below += 128 * n.first;
    memcpy(splatMap + n.first, copy.data(), count * sizeof(copy[0]));
    n.asset.levels = n.splats.levels;
    for (auto& l : n.asset.levels) l.first += n.first;
    return true;
}

// ---- Light

std::vector<RayRenderer::WorldTree::Placed> RayRenderer::LiveLand::standing() const {
    std::vector<WorldTree::Placed> all;
    for (const auto* n : shown[Forest])
        if (!n->tile.level)
            for (uint32_t i = 0; i < n->trees; ++i) {
                const auto& rec = r.m_meshInstances[treeBase(*n) + i];
                all.push_back({rec.meshId, rec.xform});
            }
    return all;
}

// The height that the shadow of the hills reaches at each place. Seen from a
// place, the hills toward the sun shade it up to their own height less what
// the light falls on the way. One sweep that starts on the side of the sun
// carries that along, and coarser grids tell what lies beyond the edge.
void RayRenderer::LiveLand::fillHills(QVector3D around, QVector3D sun, float* to) const {
    constexpr int n = WorldTree::hillSide, grids = WorldTree::hillGrids;
    constexpr double finest = 12;
    const float sx = sun.x(), sy = sun.y(), sz = sun.z();
    const double flat = std::max(1e-3, std::hypot(double(sx), double(sz))), dx = sx / flat, dz = sz / flat, fall = sy / flat;
    const double x = std::floor(around.x() / 768) * 768, z = std::floor(around.z() / 768) * 768; // whole cells of the widest grid
    to[0] = float(x), to[1] = float(z), to[2] = float(finest), to[3] = 1;
    std::vector<std::vector<float>> height(grids), shadow(grids);
    for (int grid = grids - 1; grid >= 0; --grid) {
        const double cell = finest * (1 << 2 * grid), west = x - n / 2 * cell, north = z - n / 2 * cell;
        height[grid] = land.grid(west, north, cell, n);
        auto &h = height[grid], &s = shadow[grid];
        s.assign(size_t(n) * n, -1e6f);
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) h[size_t(j) * n + i] -= float(bend(west + i * cell, north + j * cell));
        // What reaches a point from one step toward the sun.
        auto from = [&](int g, double px, double pz) {
            const double c = finest * (1 << 2 * g), u = (px - x) / c + n / 2, v = (pz - z) / c + n / 2;
            const int i = int(std::floor(u)), j = int(std::floor(v));
            if (i < 0 || j < 0 || i >= n - 1 || j >= n - 1) return -2e6;
            double out = 0;
            for (int k = 0; k < 4; ++k) {
                const size_t at = size_t(j + (k >> 1)) * n + i + (k & 1);
                out += (k & 1 ? u - i : 1 - u + i) * (k >> 1 ? v - j : 1 - v + j) * std::max(height[g][at], shadow[g][at]);
            }
            return out;
        };
        // Steps cross one row or one column, whichever the light crosses faster.
        const bool rows = std::abs(dz) >= std::abs(dx);
        const double step = cell / std::max(std::abs(dx), std::abs(dz));
        for (int a = 0; a < n; ++a) {
            const int line = (rows ? dz : dx) > 0 ? n - 1 - a : a;
            for (int b = 0; b < n; ++b) {
                const int i = rows ? b : line, j = rows ? line : b;
                const double px = west + i * cell, pz = north + j * cell;
                double top = from(grid, px + dx * step, pz + dz * step);
                if (top < -1.5e6) top = grid + 1 < grids ? from(grid + 1, px + dx * step * 4, pz + dz * step * 4) - 3 * step * fall : -1e6;
                s[size_t(j) * n + i] = float(std::max(-1e6, top - step * fall));
            }
        }
        for (size_t k = 0; k < s.size(); ++k) to[4 + 4 * (size_t(grid) * n * n + k)] = s[k];
    }
}

// Threads draw new maps into a second buffer, and the GPU copies them over.
void RayRenderer::LiveLand::refreshMaps(VkCommandBuffer cmd, bool first) {
    auto& tree = *r.m_worldTree;
    constexpr VkDeviceSize cells = VkDeviceSize(WorldTree::canopySide) * WorldTree::canopySide * 16;
    if (!spare) {
        r.createBuffer(WorldTree::shadeBytes + 12 + cells + WorldTree::hillBytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                       VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, spare, spareMemory);
        void* p = nullptr;
        if (r.m_devFuncs->vkMapMemory(r.m_window->device(), spareMemory, 0, VK_WHOLE_SIZE, 0, &p) != VK_SUCCESS) qFatal("Cannot map the maps");
        spareMap = static_cast<char*>(p);
    }
    QVector3D sun;
    r.m_lights.sun.getDirection(sun[0], sun[1], sun[2]);
    const bool stale = QVector2D(eye.x() - mapped.x(), eye.z() - mapped.z()).length() > 250 || (mappedEarly && !pending) ||
                       QVector3D::dotProduct(sun, mappedSun) < .99998f; // a third of a degree
    if (maps.empty() && (first || (stale && frame > mappedAt + 8))) {
        mapped = eye;
        mappedSun = sun;
        mappedEarly = pending;
        // Trees of a tile are in use now, so the tile stays for long enough.
        WorldTree::Sketched sketched;
        for (const auto* n : shown[Forest])
            if (n->tile.level == 1 && !n->splats.levels.empty()) sketched.push_back(&n->splats);
        const float up = eye.y() - height(eye.x(), eye.z()), all = sketchReach;
        const float valid = std::max(2.f, std::sqrt(std::max(0.f, all * all - up * up)) - 100);
        maps.push_back(std::async(std::launch::async, [this, &tree, all = standing(), sketched, valid, around = eye, sun] {
            QElapsedTimer timer;
            timer.start();
            fillHills(around, sun, reinterpret_cast<float*>(spareMap + WorldTree::shadeBytes + 12 + cells));
            const auto hills = timer.elapsed();
            tree.fillShade(all, sketched, sun, valid, spareMap);
            std::vector<std::array<float, 4>> canopy;
            const auto place = tree.fillCanopy(all, sketched, canopy);
            memcpy(spareMap + WorldTree::shadeBytes, place.data(), 12);
            memcpy(spareMap + WorldTree::shadeBytes + 12, canopy.data(), cells);
            if (qEnvironmentVariableIsSet("RAY_LOG_LAND")) printf("land maps %lld ms, hills %lld\n", timer.elapsed(), hills);
        }));
    }
    if (maps.empty()) return;
    if (!first && maps[0].wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    maps[0].get();
    maps.clear();
    mappedAt = frame;
    changed = true;
    constexpr VkDeviceSize head = 8 * 4 + 8 * 16; // before the cells, see createCanopy
    VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT};
    r.m_devFuncs->vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &b, 0, nullptr, 0, nullptr);
    const VkBufferCopy shadow{0, 0, WorldTree::shadeBytes}, crown[] = {{WorldTree::shadeBytes, 0, 12}, {WorldTree::shadeBytes + 12, head, cells},
                                                                             {WorldTree::shadeBytes + 12 + cells, tree.hillStart, WorldTree::hillBytes}};
    r.m_devFuncs->vkCmdCopyBuffer(cmd, spare, tree.shade, 1, &shadow);
    r.m_devFuncs->vkCmdCopyBuffer(cmd, spare, tree.canopy, 3, crown);
    b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    r.m_devFuncs->vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &b, 0, nullptr, 0, nullptr);
}
