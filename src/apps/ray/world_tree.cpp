// One hardware tree over all mesh instances, for scenes with many copies.
// hitWorldTree in shaders/includes/mesh.glsl follows it.
#include "world_tree.h"
#include "air_tables.h"
#include <QVulkanFunctions>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <future>
#include <thread>
#include "splat_levels.h"

RayRenderer::WorldTree::~WorldTree() {
    auto* vk = r.m_devFuncs;
    const VkDevice dev = r.m_window->device();
    if (tree.handle) r.m_vkDestroyAccelerationStructureKHR(dev, tree.handle, nullptr);
    vk->vkDestroyBuffer(dev, tree.buffer, nullptr);
    vk->vkFreeMemory(dev, tree.memory, nullptr);
    vk->vkDestroyBuffer(dev, scratch, nullptr);
    vk->vkFreeMemory(dev, scratchMemory, nullptr);
    vk->vkDestroyBuffer(dev, input, nullptr);
    vk->vkFreeMemory(dev, inputMemory, nullptr);
    vk->vkDestroyBuffer(dev, canopy, nullptr);
    vk->vkFreeMemory(dev, canopyMemory, nullptr);
    vk->vkDestroyBuffer(dev, shade, nullptr);
    vk->vkFreeMemory(dev, shadeMemory, nullptr);
    vk->vkDestroyBuffer(dev, sun, nullptr);
    vk->vkFreeMemory(dev, sunMemory, nullptr);
}

// A map of what shades the ground from the sky, seen from above. Each cell
// holds the area of leaf over a unit of ground, and the mean and spread of
// its height. skyShare in shaders/includes/field/landscape.glsl reads it.
void RayRenderer::WorldTree::createCanopy() {
    struct Crown { double area = 0, x[3]{}, xx[3]{}; };
    std::vector<Crown> crowns(r.m_meshRanges.size());
    std::vector<uint32_t> copies(crowns.size());
    for (const auto& rec : r.m_meshInstances) ++copies[rec.meshId];
    for (size_t m = 0; m < crowns.size(); ++m) {
        const auto& range = r.m_meshRanges[m];
        auto& c = crowns[m];
        if (copies[m] < 2) continue; // the ground itself
        for (uint32_t i = 0; i < range.triCount; ++i) {
            const auto& t = r.m_meshTriangles[range.triBase + i];
            const auto &a = r.m_meshVertices[t.v0], &b = r.m_meshVertices[t.v1], &d = r.m_meshVertices[t.v2];
            const QVector3D p(a.px, a.py, a.pz), q(b.px, b.py, b.pz), s(d.px, d.py, d.pz);
            const double area = .5 * QVector3D::crossProduct(q - p, s - p).length();
            const auto at = (p + q + s) / 3;
            c.area += area;
            for (int k = 0; k < 3; ++k) c.x[k] += area * at[k], c.xx[k] += area * at[k] * at[k];
        }
        for (int k = 0; k < 3 && c.area > 0; ++k) c.x[k] /= c.area, c.xx[k] = std::max(0., c.xx[k] / c.area - c.x[k] * c.x[k]);
    }
    struct Copy { float x, y, z, area, wide, tall; };
    std::vector<Copy> list;
    float lo[2] = {1e30f, 1e30f}, hi[2] = {-1e30f, -1e30f};
    for (const auto& rec : r.m_meshInstances) {
        const auto& c = crowns[rec.meshId];
        if (c.area <= 0) continue;
        float m[12];
        rec.xform.worldFromLocal(m);
        const float scale = std::sqrt(m[1] * m[1] + m[5] * m[5] + m[9] * m[9]);
        Copy at{0, 0, 0, float(c.area) * scale * scale, scale * float(std::sqrt((c.xx[0] + c.xx[2]) / 2)), scale * float(std::sqrt(c.xx[1]))};
        float* out[] = {&at.x, &at.y, &at.z};
        for (int k = 0; k < 3; ++k) *out[k] = float(m[4 * k] * c.x[0] + m[4 * k + 1] * c.x[1] + m[4 * k + 2] * c.x[2]) + m[4 * k + 3];
        lo[0] = std::min(lo[0], at.x), hi[0] = std::max(hi[0], at.x), lo[1] = std::min(lo[1], at.z), hi[1] = std::max(hi[1], at.z);
        list.push_back(at);
    }
    constexpr int n = 512;
    struct { float x, z, cell, haze, u, v, size, base, color[8][4]; } head{0, 0, 1, r.m_lights.haze(), 0, 0, 1, -1e9f, {}};
    for (size_t i = 0; i < colors.size(); ++i) std::copy_n(colors[i].data(), 3, head.color[i]);
    std::vector<std::array<float, 4>> cells(n * n);
    if (!list.empty()) {
        head.cell = std::max(1.f, 1.02f * std::max(hi[0] - lo[0], hi[1] - lo[1]) / (n - 4));
        head.x = lo[0] - 2 * head.cell;
        head.z = lo[1] - 2 * head.cell;
    }
    for (const auto& c : list) {
        // At least a cell wide, so that every copy leaves its whole area.
        const float s = std::max(c.wide, .5f * head.cell), u = (c.x - head.x) / head.cell - .5f, w = (c.z - head.z) / head.cell - .5f;
        const int reach = std::min(8, int(2 * s / head.cell) + 1);
        float sum = 0;
        for (const bool add : {false, true})
            for (int j = -reach; j <= reach; ++j)
                for (int i = -reach; i <= reach; ++i) {
                    const int x = int(std::lround(u)) + i, z = int(std::lround(w)) + j;
                    if (x < 0 || z < 0 || x >= n || z >= n) continue;
                    const float dx = (x - u) * head.cell, dz = (z - w) * head.cell, share = std::exp(-.5f * (dx * dx + dz * dz) / (s * s));
                    if (!add) { sum += share; continue; }
                    const float a = c.area * share / sum / (head.cell * head.cell);
                    auto& cell = cells[z * n + x];
                    cell[0] += a, cell[1] += a * c.y, cell[2] += a * (c.y * c.y + c.tall * c.tall);
                }
    }
    for (auto& c : cells)
        if (c[0] > 0) c[1] /= c[0], c[2] = std::sqrt(std::max(.01f, c[2] / c[0] - c[1] * c[1]));
    // What lies in the light of the sun, in a map seen from the sun: how much
    // cloud each ray crosses, and the mean and spread of its place along it.
    std::vector<const std::vector<Puff>*> clouds;
    for (const auto& group : far)
        if (group[0].kind == 0) clouds.push_back(&group);
    if (!clouds.empty()) {
        float x, y, z;
        r.m_lights.sun.getDirection(x, y, z);
        const QVector3D sun(x, y, z), u = QVector3D::crossProduct({0, 1, 0}, sun).normalized(), v = QVector3D::crossProduct(sun, u);
        constexpr int side = 2048;
        float low[2] = {1e30f, 1e30f}, high[2] = {-1e30f, -1e30f};
        head.base = 1e30f;
        for (const auto* cloud : clouds)
            for (const auto& p : *cloud) {
                const QVector3D at(p.at[0], p.at[1], p.at[2]);
                const float a[] = {QVector3D::dotProduct(at, u), QVector3D::dotProduct(at, v)};
                for (int k = 0; k < 2; ++k) low[k] = std::min(low[k], a[k]), high[k] = std::max(high[k], a[k]);
                head.base = std::min(head.base, at.y());
            }
        head.size = 1.02f * std::max(high[0] - low[0], high[1] - low[1]) / (side - 8);
        head.u = low[0] - 4 * head.size;
        head.v = low[1] - 4 * head.size;
        const size_t first = cells.size();
        cells.resize(first + size_t(side) * side);
        std::vector<double> squares(size_t(side) * side); // too large for a float
        for (const auto* cloud : clouds)
            for (const auto& p : *cloud) {
                const QVector3D at(p.at[0], p.at[1], p.at[2]);
                auto along = [&](const QVector3D& d) {
                    return d.x() * d.x() * p.cov[0] + d.y() * d.y() * p.cov[3] + d.z() * d.z() * p.cov[5] +
                           2 * (d.x() * d.y() * p.cov[1] + d.x() * d.z() * p.cov[2] + d.y() * d.z() * p.cov[4]);
                };
                const float wide = std::max(std::sqrt((along(u) + along(v)) / 2), .5f * head.size), far = along(sun), place = QVector3D::dotProduct(at, sun);
                const float a = (QVector3D::dotProduct(at, u) - head.u) / head.size - .5f, b = (QVector3D::dotProduct(at, v) - head.v) / head.size - .5f;
                const int reach = int(2.5f * wide / head.size) + 1;
                const float peak = p.area / (6.2831853f * wide * wide), sharp = .5f * head.size * head.size / (wide * wide);
                for (int j = int(std::lround(b)) - reach; j <= int(std::lround(b)) + reach; ++j)
                    for (int i = int(std::lround(a)) - reach; i <= int(std::lround(a)) + reach; ++i) {
                        if (i < 0 || j < 0 || i >= side || j >= side) continue;
                        const float t = peak * std::exp(-sharp * ((i - a) * (i - a) + (j - b) * (j - b)));
                        auto& cell = cells[first + size_t(j) * side + i];
                        cell[0] += t, cell[1] += t * place, squares[size_t(j) * side + i] += t * (double(place) * place + far);
                    }
            }
        for (size_t i = first; i < cells.size(); ++i) {
            auto& c = cells[i];
            if (c[0] < 1e-4f) { c = {}; continue; }
            c[1] /= c[0], c[2] = std::sqrt(std::max(25.f, float(squares[i - first] / c[0] - double(c[1]) * c[1])));
        }
    }
    // After the clouds, the light in the air along each block of pixels, the
    // tables of the air, and a map of the sky, as in field/air.glsl.
    const AirTables air(r.m_lights.haze());
    constexpr VkDeviceSize blocks = 480 * 271 * 16 * 16, map = 192 * 108 * 16;
    const VkDeviceSize clouded = sizeof(head) + (n * n + 2048 * 2048ull) * 16;
    r.createBuffer(clouded + blocks + air.cells.size() * 16 + map, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, canopy, canopyMemory);
    void* data = nullptr;
    if (r.m_devFuncs->vkMapMemory(r.m_window->device(), canopyMemory, 0, VK_WHOLE_SIZE, 0, &data) != VK_SUCCESS) qFatal("Cannot map the canopy");
    memcpy(data, &head, sizeof(head));
    memcpy(static_cast<char*>(data) + sizeof(head), cells.data(), cells.size() * sizeof(cells[0]));
    memcpy(static_cast<char*>(data) + clouded + blocks, air.cells.data(), air.cells.size() * 16);
    r.m_devFuncs->vkUnmapMemory(r.m_window->device(), canopyMemory);
}

// The shadows of all plants, in a map seen from the sun. A few hundred merged
// Gaussians stand for each plant, and the shadow of a Gaussian is a Gaussian.
// A cell holds how much leaf its ray of light crosses, and the mean and
// spread of the place along the ray. treeShade in field/landscape.glsl reads
// it, softly and without a ray.
void RayRenderer::WorldTree::createShade() {
    float x, y, z;
    r.m_lights.sun.getDirection(x, y, z);
    const QVector3D sun(x, y, z), u = QVector3D::crossProduct({0, 1, 0}, sun).normalized(), v = QVector3D::crossProduct(sun, u);
    std::vector<uint32_t> copies(r.m_meshRanges.size());
    for (const auto& rec : r.m_meshInstances) ++copies[rec.meshId];
    std::vector<std::vector<SplatLevels::Splat>> plants(copies.size());
    std::vector<std::future<void>> work;
    for (size_t m = 0; m < copies.size(); ++m) {
        if (copies[m] < 8) continue; // the ground
        work.push_back(std::async(std::launch::async, [&, m] {
            const auto& range = r.m_meshRanges[m];
            std::vector<SplatLevels::Triangle> list;
            for (uint32_t i = range.triBase; i < range.triBase + range.triCount; ++i) {
                const auto& t = r.m_meshTriangles[i];
                auto corner = [&](uint32_t k) { return QVector3D(r.m_meshVertices[k].px, r.m_meshVertices[k].py, r.m_meshVertices[k].pz); };
                list.push_back({corner(t.v0), corner(t.v1), corner(t.v2), t.materialId});
            }
            SplatLevels built;
            built.build(list, [](const QVector3D&) { return 0u; });
            for (const auto& level : built.levels)
                if (level.count <= 300) {
                    plants[m].assign(built.splats.begin() + level.first, built.splats.begin() + level.first + level.count);
                    break;
                }
        }));
    }
    for (auto& w : work) w.get();
    work.clear();
    constexpr int side = shadeSide;
    struct { float u, v, cell, on; } head{0, 0, 1, 0};
    float lo[2] = {1e30f, 1e30f}, hi[2] = {-1e30f, -1e30f};
    for (const auto& rec : r.m_meshInstances) {
        if (plants[rec.meshId].empty()) continue;
        const QVector3D at(rec.xform.px, rec.xform.py, rec.xform.pz);
        const float a[] = {QVector3D::dotProduct(at, u), QVector3D::dotProduct(at, v)};
        for (int k = 0; k < 2; ++k) lo[k] = std::min(lo[k], a[k]), hi[k] = std::max(hi[k], a[k]);
        head.on = 1;
    }
    constexpr float tall = 60; // a plant reaches this far from its foot
    if (head.on) {
        head.cell = (std::max(hi[0] - lo[0], hi[1] - lo[1]) + 2 * tall) / side;
        head.u = lo[0] - tall;
        head.v = lo[1] - tall;
    }
    struct Cell { float amount = 0; double place = 0, square = 0; };
    std::vector<Cell> cells(size_t(side) * side);
    const int strips = std::clamp(int(std::thread::hardware_concurrency()), 1, 32);
    for (int strip = 0; strip < strips && head.on; ++strip)
        work.push_back(std::async(std::launch::async, [&, strip] {
            const int first = side * strip / strips, last = side * (strip + 1) / strips;
            for (const auto& rec : r.m_meshInstances) {
                const auto& plant = plants[rec.meshId];
                const float foot = (QVector3D::dotProduct({rec.xform.px, rec.xform.py, rec.xform.pz}, v) - head.v) / head.cell;
                if (plant.empty() || foot < first - tall / head.cell || foot > last + tall / head.cell) continue;
                float m[12];
                rec.xform.worldFromLocal(m);
                const float scale2 = rec.xform.scale * rec.xform.scale;
                // The directions of the map as the plant sees them.
                auto turned = [&](const QVector3D& d) {
                    return QVector3D(m[0] * d.x() + m[4] * d.y() + m[8] * d.z(), m[1] * d.x() + m[5] * d.y() + m[9] * d.z(), m[2] * d.x() + m[6] * d.y() + m[10] * d.z());
                };
                const auto lu = turned(u), lv = turned(v), ls = turned(sun);
                const QVector3D base(m[3], m[7], m[11]);
                const float bu = QVector3D::dotProduct(base, u) - head.u, bv = QVector3D::dotProduct(base, v) - head.v, bs = QVector3D::dotProduct(base, sun);
                for (const auto& p : plant) {
                    const QVector3D at(p.at[0], p.at[1], p.at[2]);
                    auto along = [&](const QVector3D& a, const QVector3D& b) {
                        return a.x() * (p.shape[0] * b.x() + p.shape[1] * b.y() + p.shape[2] * b.z()) + a.y() * (p.shape[1] * b.x() + p.shape[3] * b.y() + p.shape[4] * b.z()) +
                               a.z() * (p.shape[2] * b.x() + p.shape[4] * b.y() + p.shape[5] * b.z());
                    };
                    // Widened a little by the cell and by the disk of the sun.
                    const float grow = .3f * head.cell * head.cell;
                    const float uu = along(lu, lu) + grow, vv = along(lv, lv) + grow, uv = along(lu, lv), det = uu * vv - uv * uv;
                    const float a = (bu + QVector3D::dotProduct(at, lu)) / head.cell - .5f, b = (bv + QVector3D::dotProduct(at, lv)) / head.cell - .5f;
                    const float place = bs + QVector3D::dotProduct(at, ls), far = along(ls, ls);
                    const int ru = int(2.5f * std::sqrt(uu) / head.cell) + 1, rv = int(2.5f * std::sqrt(vv) / head.cell) + 1;
                    // Leaves that face any way show half of their area.
                    const float peak = .5f * p.area * scale2 / (6.2831853f * std::sqrt(det));
                    for (int j = std::max(first, int(std::lround(b)) - rv); j <= std::min(last - 1, int(std::lround(b)) + rv); ++j)
                        for (int i = std::max(0, int(std::lround(a)) - ru); i <= std::min(side - 1, int(std::lround(a)) + ru); ++i) {
                            const float du = (i - a) * head.cell, dv = (j - b) * head.cell;
                            const float e = .5f * (vv * du * du - 2 * uv * du * dv + uu * dv * dv) / det;
                            if (e > 6) continue;
                            const float t = peak * std::exp(-e);
                            auto& c = cells[size_t(j) * side + i];
                            c.amount += t, c.place += double(t) * place, c.square += double(t) * (double(place) * place + far);
                        }
                }
            }
        }));
    for (auto& w : work) w.get();
    const VkDeviceSize bytes = sizeof(head) + cells.size() * 8;
    r.createBuffer(bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, shade, shadeMemory);
    void* data = nullptr;
    if (r.m_devFuncs->vkMapMemory(r.m_window->device(), shadeMemory, 0, VK_WHOLE_SIZE, 0, &data) != VK_SUCCESS) qFatal("Cannot map the shade");
    memcpy(data, &head, sizeof(head));
    auto* out = reinterpret_cast<uint32_t*>(static_cast<char*>(data) + sizeof(head));
    for (const auto& c : cells) {
        // The place to 24 bits, over 16 km, then the spread and the amount.
        const double mean = c.amount > 0 ? c.place / c.amount : 0;
        const float spread = c.amount > 0 ? float(std::sqrt(std::max(.04, c.square / c.amount - mean * mean))) : 1;
        *out++ = uint32_t(std::clamp((mean + 8192) * 1024, 0., 16777215.)) | uint32_t(std::clamp(spread * 2, 1.f, 255.f)) << 24;
        *out++ = uint32_t(std::clamp(c.amount * 4096, 0.f, 4294967040.f));
    }
    r.m_devFuncs->vkUnmapMemory(r.m_window->device(), shadeMemory);
}

void RayRenderer::WorldTree::loadGaussians(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    uint32_t n = 0;
    size_t total = 0;
    auto read = [&](void* to, size_t bytes) { return bool(file.read(static_cast<char*>(to), std::streamsize(bytes))); };
    if (!read(&n, 4) || n > colors.size() || !read(colors.data(), 12 * n)) {
        qWarning("Cannot read Gaussians from %s", path.c_str());
        return;
    }
    const uint32_t kinds = n;
    while (read(&n, 4) && n && n < 4000000) {
        auto& group = far.emplace_back(n);
        if (!read(group.data(), n * sizeof(Puff)) ||
            std::any_of(group.begin(), group.end(), [&](const Puff& p) { return !(p.kind >= 0 && p.kind <= kinds); })) {
            qWarning("Bad Gaussians in %s", path.c_str());
            far.pop_back();
            break;
        }
        total += n;
    }
    printf("  %zu distant Gaussians in %zu groups\n", total, far.size());
}

void RayRenderer::createWorldTree() {
    if (!manyInstances()) return;
    m_worldTree = std::make_shared<WorldTree>(*this);
    auto& t = *m_worldTree;
    const VkDevice dev = m_window->device();
    t.count = uint32_t(m_meshInstances.size());
    t.asSplats.assign(t.count, 0);
    auto address = [&](VkBuffer buffer) {
        VkBufferDeviceAddressInfo info{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
        info.buffer = buffer;
        return m_vkGetBufferDeviceAddressKHR(dev, &info);
    };
    for (const auto& level : m_bottomLevels) {
        VkAccelerationStructureDeviceAddressInfoKHR info{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR};
        info.accelerationStructure = level.handle;
        t.levels.push_back(m_vkGetAccelerationStructureDeviceAddressKHR(dev, &info));
    }
    // One copy of the input per frame in flight, written by the CPU.
    const int frames = m_window->concurrentFrameCount();
    const VkDeviceSize bytes = t.count * sizeof(VkAccelerationStructureInstanceKHR);
    createBuffer(bytes * frames, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, t.input, t.inputMemory);
    void* mapped = nullptr;
    if (m_devFuncs->vkMapMemory(dev, t.inputMemory, 0, VK_WHOLE_SIZE, 0, &mapped) != VK_SUCCESS) qFatal("Cannot map mesh instances");
    t.mapped = static_cast<VkAccelerationStructureInstanceKHR*>(mapped);
    t.inputAddress = address(t.input);

    VkAccelerationStructureGeometryKHR geometry = t.geometry(t.inputAddress);
    VkAccelerationStructureBuildGeometryInfoKHR build = t.buildInfo(geometry);
    VkAccelerationStructureBuildSizesInfoKHR sizes{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
    m_vkGetAccelerationStructureBuildSizesKHR(dev, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &build, &t.count, &sizes);
    createBuffer(sizes.accelerationStructureSize, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                 VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, t.tree.buffer, t.tree.memory);
    VkAccelerationStructureCreateInfoKHR create{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR};
    create.buffer = t.tree.buffer;
    create.size = sizes.accelerationStructureSize;
    create.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
    if (m_vkCreateAccelerationStructureKHR(dev, &create, nullptr, &t.tree.handle) != VK_SUCCESS) qFatal("Failed to create the instance tree");
    constexpr VkDeviceSize alignment = 256; // no device asks for more
    createBuffer(sizes.buildScratchSize + alignment, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                 VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, t.scratch, t.scratchMemory);
    t.scratchAddress = (address(t.scratch) + alignment - 1) & ~(alignment - 1);
    if (!m_gaussianFile.empty()) t.loadGaussians(m_gaussianFile);
    t.createCanopy();
    t.createShade();
    createBuffer(WorldTree::sunBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                 VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, t.sun, t.sunMemory);
    printf("  Instance tree over %u meshes\n", t.count);
}

void RayRenderer::recordWorldTree(VkCommandBuffer cmd) {
    auto& t = *m_worldTree;
    const int frame = m_window->currentFrame();
    // Most of it stays the same, so only moving meshes are worked out again.
    const bool first = t.instances.empty();
    if (first) t.instances.resize(t.count);
    for (uint32_t i = 0; i < t.count; ++i) {
        const auto& rec = m_meshInstances[i];
        auto& inst = t.instances[i];
        if (first || rec.moves || m_meshDirty) {
            rec.xform.worldFromLocal(&inst.transform.matrix[0][0]);
            inst.instanceCustomIndex = i;
            inst.accelerationStructureReference = t.levels[m_meshLevels[rec.meshId]];
        }
        inst.mask = (rec.moves ? 2u : 1u) | (t.asSplats[i] ? 0u : 4u);
    }
    auto* out = t.mapped + size_t(frame) * t.count;
    uint32_t count = t.count;
    if (t.left.empty()) memcpy(out, t.instances.data(), t.count * sizeof(t.instances[0]));
    else {
        count = 0;
        for (uint32_t i = 0; i < t.count; ++i)
            if (!t.left[i]) out[count++] = t.instances[i];
    }
    t.traced = count;
    auto geometry = t.geometry(t.inputAddress + frame * VkDeviceSize(t.count) * sizeof(t.instances[0]));
    auto build = t.buildInfo(geometry);
    build.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
    build.dstAccelerationStructure = t.tree.handle;
    build.scratchData.deviceAddress = t.scratchAddress;
    VkAccelerationStructureBuildRangeInfoKHR range{count, 0, 0, 0};
    const auto* ranges = &range;
    VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    b.srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
    b.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
    constexpr auto compute = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    constexpr auto building = VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
    m_devFuncs->vkCmdPipelineBarrier(cmd, compute | building, building, 0, 1, &b, 0, nullptr, 0, nullptr);
    if (t.sunStale || m_meshDirty) {
        VkMemoryBarrier forget{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT};
        m_devFuncs->vkCmdPipelineBarrier(cmd, compute, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &forget, 0, nullptr, 0, nullptr);
        m_devFuncs->vkCmdFillBuffer(cmd, t.sun, 0, VK_WHOLE_SIZE, 0);
        forget.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        forget.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        m_devFuncs->vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, compute, 0, 1, &forget, 0, nullptr, 0, nullptr);
        t.sunStale = false;
    }
    m_vkCmdBuildAccelerationStructuresKHR(cmd, 1, &build, &ranges);
    b.srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
    b.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
    m_devFuncs->vkCmdPipelineBarrier(cmd, building, compute, 0, 1, &b, 0, nullptr, 0, nullptr);
}
