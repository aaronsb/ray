// One hardware tree over all mesh instances, for scenes with many copies.
// hitWorldTree in shaders/includes/mesh.glsl follows it.
#include "world_tree.h"
#include "reflected_cover.h"
#include "canopy_surface.h"
#include "live_land.h"
#include "live_fall.h"
#include "air_tables.h"
#include <QVulkanFunctions>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <future>
#include <thread>
#include <utility>
#include "splat_levels.h"
#include "forest_density.h"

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
    vk->vkDestroyBuffer(dev, lamps, nullptr);
    vk->vkFreeMemory(dev, lampMemory, nullptr);
}

std::vector<RayRenderer::WorldTree::Placed> RayRenderer::WorldTree::standing() const {
    std::vector<Placed> all;
    if (r.m_land) return all; // the tiles bring their own
    for (const auto& rec : r.m_meshInstances) all.push_back({rec.meshId, rec.xform});
    return all;
}

// What each mesh takes from the light: where its leaves are, and a few
// hundred merged Gaussians.
void RayRenderer::WorldTree::learnPlants() {
    crowns.resize(r.m_meshRanges.size());
    plants.resize(crowns.size());
    sketches.resize(crowns.size());
    std::vector<uint32_t> copies(crowns.size());
    for (const auto& rec : r.m_meshInstances) copies[rec.meshId] += !rec.ground;
    std::vector<std::future<void>> work;
    for (size_t m = 0; m < crowns.size(); ++m) {
        const auto& range = r.m_meshRanges[m];
        auto& c = crowns[m];
        c.spectrum = range.spectrum;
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
        if (copies[m] < 8) continue;
        work.push_back(std::async(std::launch::async, [this, &range, m] {
            std::vector<SplatLevels::Triangle> list;
            for (uint32_t i = range.triBase; i < range.triBase + range.triCount; ++i) {
                const auto& t = r.m_meshTriangles[i];
                auto corner = [&](uint32_t k) { return QVector3D(r.m_meshVertices[k].px, r.m_meshVertices[k].py, r.m_meshVertices[k].pz); };
                list.push_back({corner(t.v0), corner(t.v1), corner(t.v2), t.materialId});
            }
            SplatLevels built;
            built.build(list, [](const QVector3D&) { return 0u; }, range.opticalPieces);
            for (const auto& level : built.levels)
                if (level.count <= 300) {
                    plants[m].assign(built.splats.begin() + level.first, built.splats.begin() + level.first + level.count);
                    break;
                }
            constexpr std::array<uint32_t, 3> limits{forest_density::normalLimit, 5, forest_density::closeLimit};
            for (size_t k = 0; k < limits.size(); ++k)
                for (const auto& level : built.levels)
                    if (level.count <= limits[k] || &level == &built.levels.back()) {
                        sketches[m][k].assign(built.splats.begin() + level.first, built.splats.begin() + level.first + level.count);
                        break;
                    }
        }));
    }
    for (auto& w : work) w.get();
}

// A map of what shades the ground from the sky, seen from above. Each cell
// holds the area of leaf over a unit of ground, and the mean and spread of
// its height. skyShare in shaders/includes/field/landscape.glsl reads it.
// Returns the corner and the size of a cell.
std::array<float, 3> RayRenderer::WorldTree::fillCanopy(const std::vector<Placed>& standing, const Sketched& sketched, std::vector<std::array<float, 4>>& cells) const {
    struct Copy { float x, y, z, area, wide, tall; bool low = false; };
    std::vector<Copy> list;
    float lo[2] = {1e30f, 1e30f}, hi[2] = {-1e30f, -1e30f};
    for (const auto& rec : standing) {
        // Low cover has its own area channel, separate from the crown moments.
        const auto& c = crowns[rec.mesh];
        if (c.area <= 0) continue;
        float m[12];
        rec.at.worldFromLocal(m);
        const float scale = rec.at.scale;
        Copy at{0, 0, 0, float(c.area) * scale * scale, scale * float(std::sqrt((c.xx[0] + c.xx[2]) / 2)), scale * float(std::sqrt(c.xx[1]))};
        at.low = rec.low;
        float* out[] = {&at.x, &at.y, &at.z};
        for (int k = 0; k < 3; ++k) *out[k] = float(m[4 * k] * c.x[0] + m[4 * k + 1] * c.x[1] + m[4 * k + 2] * c.x[2]) + m[4 * k + 3];
        lo[0] = std::min(lo[0], at.x), hi[0] = std::max(hi[0], at.x), lo[1] = std::min(lo[1], at.z), hi[1] = std::max(hi[1], at.z);
        list.push_back(at);
    }
    for (const auto& [group, place] : sketched) {
        float m[12];
        place.worldFromLocal(m);
        for (uint32_t i = 0; i < group->levels[0].count; ++i) {
            const auto& g = group->splats[group->levels[0].first + i];
            float at[3], wide[3];
            for (int k = 0; k < 3; ++k) {
                const float *a = m + 4 * k, *s = g.shape;
                at[k] = a[0] * g.at[0] + a[1] * g.at[1] + a[2] * g.at[2] + a[3];
                wide[k] = a[0] * a[0] * s[0] + a[1] * a[1] * s[3] + a[2] * a[2] * s[5] + 2 * (a[0] * a[1] * s[1] + a[0] * a[2] * s[2] + a[1] * a[2] * s[4]);
            }
            list.push_back({at[0], at[1], at[2], g.area, std::sqrt((wide[0] + wide[2]) / 2), std::sqrt(wide[1]), g.lowCover()});
            lo[0] = std::min(lo[0], at[0]), hi[0] = std::max(hi[0], at[0]), lo[1] = std::min(lo[1], at[2]), hi[1] = std::max(hi[1], at[2]);
        }
    }
    constexpr int n = canopySide;
    struct { float x, z, cell; } head{0, 0, 1};
    cells.assign(n * n, {});
    if (!list.empty()) {
        const bool understory = std::any_of(list.begin(), list.end(), [](const Copy& plant) { return plant.low; });
        head.cell = std::max(understory ? .25f : 1.f, 1.02f * std::max(hi[0] - lo[0], hi[1] - lo[1]) / (n - 4));
        head.x = lo[0] - 2 * head.cell;
        head.z = lo[1] - 2 * head.cell;
    }
    const size_t parts = std::clamp<size_t>(list.size() / 20000, 1, 16);
    std::vector<std::vector<std::array<float, 4>>> sheets(parts);
    std::vector<std::future<void>> work;
    for (size_t part = 0; part < parts; ++part) work.push_back(std::async(std::launch::async, [&, part] {
    nameThread("ray canopy");
    auto& cells = sheets[part];
    cells.assign(n * n, {});
    for (size_t k = list.size() * part / parts; k < list.size() * (part + 1) / parts; ++k) {
        const auto& c = list[k];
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
                    if (c.low) cell[3] += a;
                    else cell[0] += a, cell[1] += a * c.y, cell[2] += a * (c.y * c.y + c.tall * c.tall);
                }
    }
    }));
    for (auto& w : work) w.get();
    for (const auto& sheet : sheets)
        for (size_t k = 0; k < cells.size(); ++k)
            for (int j = 0; j < 4; ++j) cells[k][j] += sheet[k][j];
    for (auto& c : cells)
        if (c[0] > 0) c[1] /= c[0], c[2] = std::sqrt(std::max(.01f, c[2] / c[0] - c[1] * c[1]));
    return {head.x, head.z, head.cell};
}

// A planet that starts at night counts its sun as it is by day, since at dusk the
// same number would mean less light. The same where the scene gives the sun along
// the axes of the planet, or has another air than the Earth. Such a scene may start
// at sunrise, and the light must not depend on that.
float RayRenderer::startSun() const {
    float x, sine, z;
    m_lights.sun.getDirection(x, sine, z);
    return sine < .02f || m_lights.sun.ofPlanet || m_air < 1 || (m_land && m_land->gas) ? .5f : sine;
}

void RayRenderer::WorldTree::createCanopy() {
    constexpr int n = canopySide;
    struct { float x, z, cell, haze, u, v, size, base, color[8][4], eye[4]; parametric::Suspension suspension[parametric::suspensionRows]; BodyGroups bodies; Atmosphere atmosphere; Ground ground{}; } head{0, 0, 1, r.m_lights.haze(), 0, 0, 1, -1e9f, {}, {std::exp2(r.m_exposure), r.meter(), r.m_land && r.m_land->weather ? 0.f : 1.f, r.sheetsAbove()}, {}};
    static_assert(sizeof(head) == canopyHead);
    static_assert(offsetof(decltype(head), color) + 3 * sizeof(float) == eyeGainOffset);
    if (r.m_land && r.m_land->thermal) {
        const auto flux = *r.m_land->thermal;
        head.ground = {flux.base, flux.normal};
    }
    if (r.m_land && r.m_land->planet) {
        if (r.m_bareGround) head.ground.cover = Ground::Bare;
        if (const auto* patch = r.m_land->planet->scatter()) {
            if (patch->bareStream) head.ground.fineSupport = patch->frozenStream ? 4 : 3;
            else head.ground.cover = Ground::Planted;
        }
    }
    const auto* patch = r.m_land ? r.m_land->surfaceFragments() : nullptr;
    if (patch && patch->fines && patch->fines->share > 0) {
        const auto f = fragments::fineFrame(*r.m_land->planet, *patch->fines);
        fineOrigin = f.origin;
        head.ground.fineSupport = patch->frozen ? 2 : 1;
        head.ground.fineEast = f.east;
        head.ground.fineNorth = f.north;
        head.ground.fineFraction = f.fraction;
    }
    std::copy_n(r.m_suspensions.begin(), std::min(r.m_suspensions.size(), std::size(head.suspension)), head.suspension);
    for (size_t i = 0; i < colors.size(); ++i) std::copy_n(colors[i].data(), 3, head.color[i]);
    if (r.m_land && r.m_land->planet) head.color[4][3] = r.startSun(); // above 0 means a planet
    std::vector<std::array<float, 4>> cells;
    const auto place = fillCanopy(standing(), {}, cells);
    head.x = place[0], head.z = place[1], head.cell = place[2];
    // What lies in the light of the sun, in a map seen from the sun: how much
    // cloud each ray crosses, and the mean and spread of its place along it.
    std::vector<const std::vector<Puff>*> clouds;
    const bool planet = r.m_land && r.m_land->weather; // its clouds come with the maps of the land
    for (const auto& group : far)
        if (group[0].kind == 0 && !planet) clouds.push_back(&group);
    if (!clouds.empty()) {
        float x, y, z;
        r.m_lights.sun.getDirection(x, y, z);
        const QVector3D sun(x, y, z), u = QVector3D::crossProduct(above, sun).normalized(), v = QVector3D::crossProduct(sun, u);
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
    // tables of the air, a map of the sky, the shadows of hills, and the shade
    // of clouds along lines from the eye, as in field/air.glsl.
    // A scene states sunlight below the legacy Earth atmosphere. Keep
    // this reference independent of the selected column's optical depth.
    const AirTables earth(r.m_lights.haze());
    const double radius = r.m_land && r.m_land->planet ? r.m_land->planet->referenceRadius() : parametric::Planet::radius;
    const auto* gasTable = r.m_land && r.m_land->gas ? &*r.m_land->gas : nullptr;
    std::optional<AirTables> local;
    if (!gasTable && (r.m_air < 1 || radius != AirTables::legacyRadius)) local.emplace(r.m_lights.haze(), r.m_air, radius);
    const auto& air = gasTable ? *gasTable : local ? *local : earth;
    auto& medium = head.atmosphere;
    medium.density = float(r.m_air);
    medium.groundless = !r.m_ground;
    medium.referenceRadius = float(radius);
    if (air.gas || local) {
        const double sine = r.startSun();
        const auto ground = earth.sunlight(sine, 0);
        for (int k = 0; k < 3; ++k) {
            medium.referenceSun[k] = float(std::max(1e-3, ground[k]));
            medium.referenceDay[k] = float(earth.sky(sine, k) + 1.e-8);
        }
        medium.skyShare = float(air.sky(sine) / std::max(1.e-8,earth.sky(sine)));
    }
    if (const auto& gas = air.gas) {
        for (int k = 0; k < 3; ++k) {
            medium.gasScatter[k] = float(gas->scatter[k] / gas->height);
            medium.gasAbsorb[k] = float(gas->absorb[k] / gas->height);
        }
        medium.gasScatter[3] = float(gas->height);
        // Exposure and ambient hints only. Direct optics use the coefficients.
        const double peak = *std::max_element(gas->scatter.begin(), gas->scatter.end());
        medium.density = float(std::min(1., peak / (.0000331 * 8000)));
    }
    constexpr VkDeviceSize blocks = 480 * 271 * 24 * 16, map = 192 * 108 * 16, shafts = shaftLines * 513 * 32;
    nearStart = sizeof(head) + (n * n + 2048 * 2048ull + 256 * 256) * 16 + farBytes; // after the local and distant cloud shadows
    const VkDeviceSize clouded = nearStart + nearBytes;
    // A static material grid follows the mutable lighting storage. Pack
    // each byte pair as one exact integer-valued float (four nodes per vec4).
    const auto mixStart = clouded + blocks + air.cells.size() * 16 + map + hillBytes + shafts;
    const auto* mix = r.m_land ? r.m_land->surfaceMix.get() : nullptr;
    // The fourth lane is unused by the local material grid, whose
    // origin is refreshed in full on rebasing. Leave authored grids alone.
    if (!mix && r.m_land && r.m_land->planet)
        head.ground.mixOrigin[3] = std::clamp(qEnvironmentVariable("RAY_LAND_BANDS", "0").toFloat(), 0.f, 1.f);
    VkDeviceSize mixBytes = 0;
    if (mix) {
        const auto frame = fragments::fineFrame(*r.m_land->planet,
            {mix->latitudeDeg, mix->longitudeDeg, mix->widthM, 0., 0.});
        mixOrigin = frame.origin;
        head.ground.mixEast = frame.east;
        head.ground.mixNorth = frame.north;
        head.ground.mixNorth[3] = float(mix->side);
        head.ground.mixFraction = frame.fraction;
        head.ground.mixFraction[3] = float((mixStart - sizeof(head)) / 16);
        mixBytes = ((mix->rg8.size()/2 + 3) / 4) * 16;
    }
    r.createBuffer(mixStart + mixBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, canopy, canopyMemory);
    void* data = nullptr;
    if (r.m_devFuncs->vkMapMemory(r.m_window->device(), canopyMemory, 0, VK_WHOLE_SIZE, 0, &data) != VK_SUCCESS) qFatal("Cannot map the canopy");
    memcpy(data, &head, sizeof(head));
    if (mix) {
        auto* pixels = reinterpret_cast<float*>(static_cast<char*>(data) + mixStart);
        std::memset(pixels, 0, mixBytes);
        for (size_t i = 0; i < mix->rg8.size(); i += 2)
            pixels[i/2] = float(mix->rg8[i] + 256u * mix->rg8[i+1]);
    }
    memcpy(static_cast<char*>(data) + sizeof(head), cells.data(), cells.size() * sizeof(cells[0]));
    memcpy(static_cast<char*>(data) + clouded + blocks, air.cells.data(), air.cells.size() * 16);
    zenith = OpticalSample{air.sunlight(1,0), {air.sky(1,0),air.sky(1,1),air.sky(1,2)}};
    hillStart = clouded + blocks + air.cells.size() * 16 + map;
    memset(static_cast<char*>(data) + hillStart, 0, 16);
    memset(static_cast<char*>(data) + nearStart - farBytes, 0, 16);
    memset(static_cast<char*>(data) + nearStart, 0, 16);
    r.m_devFuncs->vkUnmapMemory(r.m_window->device(), canopyMemory);
}

// The shadows of all plants, in a map seen from the sun. A few hundred merged
// Gaussians stand for each plant, and the shadow of a Gaussian is a Gaussian.
// A cell holds how much leaf its ray of light crosses, and the mean and
// spread of the place along the ray. treeShade in field/landscape.glsl reads
// it, softly and without a ray.
void RayRenderer::WorldTree::fillShade(const std::vector<Placed>& standing, const Sketched& sketched, QVector3D sun, float valid, QVector3D middle, QVector3D cloudSun, void* to, float lowRange, float outer, bool wide) const {
    const QVector3D u = QVector3D::crossProduct(above, sun).normalized(), v = QVector3D::crossProduct(sun, u);
    std::vector<std::future<void>> work;
    const int side = wide ? scatter_shadow::side : shadeSide;
    struct { float u, v, cell, on, sun[3], from, middle[4], clouds[4]; } head{0, 0, 1, 0, {sun.x(), sun.y(), sun.z()}, 0, {middle.x(), middle.z(), lowRange, outer}, {cloudSun.x(), cloudSun.y(), cloudSun.z(), middle.y()}};
    static_assert(sizeof(head) == 64);
    // Places along the light count from here, since they have few bits.
    // A wide map can span more than 8 km. Count either way from the
    // observer so a page at one end cannot clip depth at the other.
    if (wide || valid > LiveLand::sketchReach) head.from = QVector3D::dotProduct(middle, sun);
    else if (!standing.empty()) head.from = QVector3D::dotProduct({standing[0].at.px, standing[0].at.py, standing[0].at.pz}, sun);
    else if (!sketched.empty()) head.from = QVector3D::dotProduct({sketched[0].at.px, sketched[0].at.py, sketched[0].at.pz}, sun);
    float lo[2] = {1e30f, 1e30f}, hi[2] = {-1e30f, -1e30f};
    for (const auto& rec : standing) {
        if (plants[rec.mesh].empty()) continue;
        const QVector3D at(rec.at.px, rec.at.py, rec.at.pz);
        const float a[] = {QVector3D::dotProduct(at, u), QVector3D::dotProduct(at, v)};
        for (int k = 0; k < 2; ++k) lo[k] = std::min(lo[k], a[k]), hi[k] = std::max(hi[k], a[k]);
        head.on = 1;
    }
    // The directions of the map in the axes of something that is placed, and
    // where its middle lies on them.
    struct Seen { QVector3D u, v, s; float bu, bv, bs, low = 1e30f, high = -1e30f; SplatLevels::Level level{}; };
    auto seen = [&](const parametric::Transform& at) {
        float m[12];
        at.worldFromLocal(m);
        auto turned = [&](const QVector3D& d) {
            return QVector3D(m[0] * d.x() + m[4] * d.y() + m[8] * d.z(), m[1] * d.x() + m[5] * d.y() + m[9] * d.z(), m[2] * d.x() + m[6] * d.y() + m[10] * d.z());
        };
        const QVector3D base(m[3], m[7], m[11]);
        return Seen{turned(u), turned(v), turned(sun), QVector3D::dotProduct(base, u), QVector3D::dotProduct(base, v), QVector3D::dotProduct(base, sun)};
    };
    std::vector<Seen> groups;
    for (const auto& [group, place] : sketched) {
        auto& s = groups.emplace_back(seen(place));
        // Reuse the same area-preserving hierarchy as the visible page.
        // Only combine pieces smaller than a shadow texel on a wide map.
        s.level = group->levels.front();
        if (wide || valid > LiveLand::sketchReach)
            for (const auto& level : group->levels) {
                // Keep sub-cell openings between distinct clumps on the outer map.
                if (level.sigma > (wide ? .35f*scatter_shadow::cell : 2 * valid / side)) break;
                s.level = level;
            }
        for (uint32_t i = 0; i < s.level.count; ++i) {
            const auto& g = group->splats[s.level.first + i];
            const QVector3D at(g.at[0], g.at[1], g.at[2]);
            const float a[] = {QVector3D::dotProduct(at, s.u) + s.bu, QVector3D::dotProduct(at, s.v) + s.bv};
            for (int k = 0; k < 2; ++k) lo[k] = std::min(lo[k], a[k]), hi[k] = std::max(hi[k], a[k]);
            s.low = std::min(s.low, a[1]), s.high = std::max(s.high, a[1]);
            head.on = 1;
        }
    }
    if (head.on && valid) head.on = valid;
    constexpr float tall = 60; // a plant reaches this far from its foot
    if (wide) {
        head.cell = scatter_shadow::cell;
        head.u = QVector3D::dotProduct(middle,u)-scatter_shadow::radius;
        head.v = QVector3D::dotProduct(middle,v)-scatter_shadow::radius;
    } else if (head.on) {
        head.cell = (std::max(hi[0] - lo[0], hi[1] - lo[1]) + 2 * tall) / side;
        head.u = lo[0] - tall;
        head.v = lo[1] - tall;
    }
    struct Cell { float amount = 0; double place = 0, square = 0; };
    if (!wide) memcpy(to, &head, sizeof(head));
    if (!wide && !head.on) return; // the outer map can be the only one in use
    auto* packed = reinterpret_cast<uint32_t*>(static_cast<char*>(to) + (wide ? 0 : sizeof(head)));
    const int strips = std::clamp(int(std::thread::hardware_concurrency()), 1, 32);
    for (int strip = 0; strip < strips; ++strip)
        work.push_back(std::async(std::launch::async, [&, strip] {
            nameThread("ray shade");
            const int first = side * strip / strips, last = side * (strip + 1) / strips;
            // Each worker owns these rows through packing. Avoid two serial
            // walks over the full grid and release scratch as strips finish.
            std::vector<Cell> cells(size_t(side) * (last - first));
            auto draw = [&](const SplatLevels::Splat& p, const QVector3D& lu, const QVector3D& lv, const QVector3D& ls, float bu, float bv, float bs, float scale2) {
                const QVector3D at(p.at[0], p.at[1], p.at[2]);
                auto along = [&](const QVector3D& a, const QVector3D& b) {
                    return a.x() * (p.shape[0] * b.x() + p.shape[1] * b.y() + p.shape[2] * b.z()) + a.y() * (p.shape[1] * b.x() + p.shape[3] * b.y() + p.shape[4] * b.z()) +
                           a.z() * (p.shape[2] * b.x() + p.shape[4] * b.y() + p.shape[5] * b.z());
                };
                // Widened a little by the cell and by the disk of the sun.
                const float grow = (wide ? .15f : .3f) * head.cell * head.cell;
                const float uu = along(lu, lu) + grow, vv = along(lv, lv) + grow, uv = along(lu, lv), det = uu * vv - uv * uv;
                const float a = (bu + QVector3D::dotProduct(at, lu)) / head.cell - .5f, b = (bv + QVector3D::dotProduct(at, lv)) / head.cell - .5f;
                const float place = bs + QVector3D::dotProduct(at, ls), far = along(ls, ls);
                const int ru = int(2.5f * std::sqrt(uu) / head.cell) + 1, rv = int(2.5f * std::sqrt(vv) / head.cell) + 1;
                // Leaves that face any way show half of their area.
                float peak = .5f * p.area * scale2 / (6.2831853f * std::sqrt(det));
                if (wide) {
                    if (std::abs(place-head.from) > scatter_shadow::radius+scatter_shadow::margin) return;
                    peak = scatter_shadow::clumped(peak,(uu-grow)*(vv-grow)-uv*uv,det);
                }
                for (int j = std::max(first, int(std::lround(b)) - rv); j <= std::min(last - 1, int(std::lround(b)) + rv); ++j)
                    for (int i = std::max(0, int(std::lround(a)) - ru); i <= std::min(side - 1, int(std::lround(a)) + ru); ++i) {
                        const float du = (i - a) * head.cell, dv = (j - b) * head.cell;
                        const float e = .5f * (vv * du * du - 2 * uv * du * dv + uu * dv * dv) / det;
                        if (e > 6) continue;
                        const float t = peak * std::exp(-e);
                        auto& c = cells[size_t(j - first) * side + i];
                        c.amount += t, c.place += double(t) * place, c.square += double(t) * (double(place) * place + far);
                    }
            };
            // A merged stand can span several rows of workers.
            const float support = wide ? scatter_shadow::margin : tall;
            for (size_t k = 0; k < sketched.size(); ++k) {
                const auto* group = sketched[k].splats;
                const auto& s = groups[k];
                if ((s.high - head.v + support) / head.cell < first || (s.low - head.v - support) / head.cell > last) continue;
                for (uint32_t i = 0; i < s.level.count; ++i) {
                    const auto& g = group->splats[s.level.first + i];
                    const float foot = (g.at[0] * s.v.x() + g.at[1] * s.v.y() + g.at[2] * s.v.z() + s.bv - head.v) / head.cell;
                    if (foot > first - support / head.cell && foot < last + support / head.cell) draw(g, s.u, s.v, s.s, s.bu - head.u, s.bv - head.v, s.bs, group->shadowAreaScale);
                }
            }
            for (const auto& rec : standing) {
                const auto& plant = wide || rec.low ? sketches[rec.mesh][1] : plants[rec.mesh];
                const float foot = (QVector3D::dotProduct({rec.at.px, rec.at.py, rec.at.pz}, v) - head.v) / head.cell;
                if (plant.empty() || foot < first - tall / head.cell || foot > last + tall / head.cell) continue;
                const auto at = seen(rec.at);
                const float scale2 = rec.at.scale * rec.at.scale;
                for (const auto& p : plant) draw(p, at.u, at.v, at.s, at.bu - head.u, at.bv - head.v, at.bs, scale2);
            }
            auto* out = packed + 2 * size_t(first) * side;
            for (const auto& c : cells) {
                // Preserve the old depth encoding on the detail grid.
                const double mean = c.amount > 0 ? c.place / c.amount : 0;
                const float spread = c.amount > 0 ? float(std::sqrt(std::max(.04, c.square / c.amount - mean * mean))) : 1;
                *out++ = scatter_shadow::pack(mean-head.from,spread,wide);
                *out++ = uint32_t(std::clamp(c.amount * 4096, 0.f, 4294967040.f));
            }
        }));
    for (auto& w : work) w.get();
}

// Share the already resident hierarchy with rays outside the primary
// frustum. Rebuild with the light maps, never in the per-frame LOD loop.
// The same cut used for shadows, including single instances. No second
// placement query and no parent/child overlap during a visual fade.
void RayRenderer::WorldTree::fillSurface(const std::vector<Placed>& standing, const Sketched& pages, QVector3D eye, char* to) const {
    canopy_surface::Grid grid(eye.x(), eye.z());
    const auto& materials = r.m_materials.materials();
    const auto project = [&](const parametric::Transform& pose, const SplatLevels::Splat* first, size_t count, float gain, unsigned profile) {
        float m[12];
        pose.worldFromLocal(m);
        const auto scale2 = pose.scale * pose.scale;
        for (size_t i=0; i<count; ++i) {
            const auto& g = first[i];
            if (g.lowCover()) continue;
            canopy_surface::RGB color;
            float roughness=1;
            if (g.material < materials.size()) {
                const auto& mat = materials[g.material];
                color = {mat.r, mat.g, mat.b};
                roughness = mat.roughness;
            } else if (g.material - 0xffffff00u < colors.size()) color = colors[g.material - 0xffffff00u];
            else continue;
            const auto at = [&](int j) { return m[j]*g.at[0]+m[j+1]*g.at[1]+m[j+2]*g.at[2]+m[j+3]; };
            const auto* s = g.shape;
            const float sigma = std::sqrt(.5f*scale2*(s[0]+s[3]+s[5]));
            grid.add(at(0), at(8), g.area*gain*scale2, sigma, color, roughness,
                     profile ? profile : canopy_surface::spectrum(g.spread));
        }
    };
    for (const auto& rec : standing) if (!rec.low) {
        const auto& sketch = sketches[rec.mesh][1];
        project(rec.at, sketch.data(), sketch.size(), 1, crowns[rec.mesh].spectrum);
    }
    for (const auto& [group, pose] : pages) {
        const auto& level = group->levels.front();
        project(pose, group->splats.data()+level.first, level.count, group->shadowAreaScale, 0);
    }
    grid.pack(reinterpret_cast<uint32_t*>(to));
    if (qEnvironmentVariableIsSet("RAY_LOG_LAND")) {
        const auto count = std::count_if(grid.cells.begin(), grid.cells.end(), [](const auto& c) {
            return c.mass >= .5f/1024 && (c.broad > 0 || c.fine > 0);
        });
        printf("land canopy cells with shape spectra %zu\n", size_t(count));
    }
}

void RayRenderer::WorldTree::fillReflection(const std::vector<Placed>& standing, const Sketched& pages, QVector3D eye, char* to) const {
    const auto& materials = r.m_materials.materials();
    const auto fill = [&](float cell, uint32_t* dst) {
        reflected_cover::Grid grid(eye.x(),eye.z(),cell);
        const auto project = [&](const parametric::Transform& pose, const SplatLevels::Splat* first, size_t count) {
            float m[12];
            pose.worldFromLocal(m);
            for (size_t i = 0; i < count; ++i) {
                const auto& g = first[i];
                if (g.lowCover()) continue; // as for individual low plants
                reflected_cover::RGB color;
                if (g.material < materials.size()) {
                    const auto& mat = materials[g.material];
                    color = {mat.r,mat.g,mat.b};
                } else if (g.material - 0xffffff00u < colors.size()) color = colors[g.material - 0xffffff00u];
                else continue;
                float p[3];
                for (int j = 0; j < 3; ++j) {
                    const float* a = m + 4*j;
                    p[j] = a[0]*g.at[0]+a[1]*g.at[1]+a[2]*g.at[2]+a[3];
                }
                const float* s = g.shape;
                const float scale2 = pose.scale*pose.scale;
                const float y = m[4]*m[4]*s[0]+m[5]*m[5]*s[3]+m[6]*m[6]*s[5]+
                                2*(m[4]*m[5]*s[1]+m[4]*m[6]*s[2]+m[5]*m[6]*s[4]);
                grid.add(p[0],p[1]-eye.y(),p[2],g.area*scale2,
                         .5f*((s[0]+s[3]+s[5])*scale2-y),std::max(0.f,y),color);
            }
        };
        for (const auto& rec : standing) {
            if (rec.low) continue;
            const auto& sketch = sketches[rec.mesh][1];
            project(rec.at,sketch.data(),sketch.size());
        }
        for (const auto& [group, pose] : pages) {
            auto selected = group->levels.front();
            for (const auto& level : group->levels) {
                if (level.sigma > .95f*cell) break;
                selected = level;
            }
            project(pose,group->splats.data()+selected.first,selected.count);
        }
        // Updating bounds reads them repeatedly. Keep those reads in
        // cached memory and only write the final result into staging.
        std::vector<uint32_t> packed(2*reflected_cover::layer);
        grid.pack(packed.data());
        std::memcpy(dst,packed.data(),packed.size()*sizeof(uint32_t));
    };
    auto* packed = reinterpret_cast<uint32_t*>(to);
    auto fine = std::async(std::launch::async, fill, 2.5f, packed);
    fill(12.f, packed+2*reflected_cover::layer);
    fine.get();
}

void RayRenderer::WorldTree::createShade() {
    constexpr auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    constexpr auto properties = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    void* data = nullptr;
    reflectedCover = r.m_land && r.shapesReflect(true) && !qEnvironmentVariableIsSet("RAY_MESH_REFLECTIONS");
    canopySurface = r.m_land && r.m_land->regions && qEnvironmentVariableIntValue("RAY_CANOPY_SURFACE") == 1;
    wideShade = r.m_land && r.m_ground && r.m_land->tiles() && r.m_land->vegetated() &&
                !(r.m_land->regions && r.m_land->planet->scatter()->bareStream) &&
                !qEnvironmentVariableIsSet("RAY_LOCAL_SHADE_ONLY") &&
                (r.m_land->tryWideMaps(*this, data) ||
                 (std::exchange(canopySurface, false) && r.m_land->tryWideMaps(*this, data)) ||
                 (std::exchange(reflectedCover, false) && r.m_land->tryWideMaps(*this, data)));
    if (!wideShade) {
        canopySurface = false;
        reflectedCover = false;
        r.createBuffer(shadeBytes,usage,properties,shade,shadeMemory);
        if (r.m_devFuncs->vkMapMemory(r.m_window->device(), shadeMemory, 0, VK_WHOLE_SIZE, 0, &data) != VK_SUCCESS)
            qFatal("Cannot map the shade");
    }
    QVector3D sun;
    r.m_lights.sun.getDirection(sun[0], sun[1], sun[2]);
    fillShade(standing(), {}, sun, 0, {}, sun, data);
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
        // A cloudless planet can still use distant forest from the same file.
        // Remove cloud samples before building both the splats and their shade.
        if (r.m_land && r.m_land->cloudless) {
            group.erase(std::remove_if(group.begin(), group.end(), [](const Puff& p) { return p.kind == 0; }), group.end());
            if (group.empty()) {
                far.pop_back();
                continue;
            }
        }
        total += group.size();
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
    if (m_land && m_land->weather)
        for (const auto& m : parametric::Weather::models()) {
            auto& group = t.far.emplace_back();
            for (const auto& p : m.puffs) {
                WorldTree::Puff puff{};
                std::copy_n(p.at, 3, puff.at);
                std::copy_n(p.shape, 6, puff.cov);
                puff.area = p.area;
                group.push_back(puff);
            }
        }
    else if (!m_gaussianFile.empty()) t.loadGaussians(m_gaussianFile);
    if (m_land)
        for (size_t i = 0; i < t.colors.size(); ++i) t.colors[i] = parametric::Land::forestColors[i];
    t.learnPlants();
    t.createCanopy();
    t.createShade();
    t.createLamps();
    createBuffer(WorldTree::sunBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                     VK_BUFFER_USAGE_TRANSFER_SRC_BIT, // for figures, which can be wanted later
                 VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, t.sun, t.sunMemory);
    if (m_land) {
        t.instances.resize(t.count);
        for (uint32_t i = 0; i < m_land->others; ++i) t.write(i);
    }
    printf("  Instance tree over %u meshes\n", t.count);
}

void RayRenderer::WorldTree::clearAsked(VkCommandBuffer cmd) {
    constexpr auto compute = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    constexpr auto shader = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, shader, VK_ACCESS_TRANSFER_WRITE_BIT};
    r.m_devFuncs->vkCmdPipelineBarrier(cmd, compute | VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &b, 0, nullptr, 0, nullptr);
    r.m_devFuncs->vkCmdFillBuffer(cmd, sun, 0, 16, 0);
    b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    b.dstAccessMask = shader;
    r.m_devFuncs->vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT | compute, compute, 0, 1, &b, 0, nullptr, 0, nullptr);
}

void RayRenderer::WorldTree::write(uint32_t i) {
    const auto& rec = r.m_meshInstances[i];
    auto& inst = instances[i];
    rec.xform.worldFromLocal(&inst.transform.matrix[0][0]);
    inst.instanceCustomIndex = i;
    inst.accelerationStructureReference = levels[r.m_meshLevels[rec.meshId]];
}

void RayRenderer::recordWorldTree(VkCommandBuffer cmd) {
    auto& t = *m_worldTree;
    const int frame = m_window->currentFrame();
    auto* out = t.mapped + size_t(frame) * t.count;
    uint32_t count = t.count;
    auto mask = [&](uint32_t i) { return m_meshInstances[i].falls ? 16u : (m_meshInstances[i].moves ? 2u : 1u) | (t.asSplats[i] ? 0u : 4u) | (m_meshInstances[i].ground ? 8u : 0u); };
    if (m_land) {
        // Only the ground and plants that this view needs.
        count = 0;
        // Authored instances have no representative in the scatter map.
        // Keep them independently traceable past the local shadow handoff.
        auto add = [&](uint32_t i) {
            out[count] = t.instances[i];
            // Mirror rays can stop tracing the tall meshes at a different
            // distance than the primary camera. Keep other geometry exact.
            const bool crown = t.reflectedCover && m_meshInstances[i].plant && !m_land->smallInstance(i) &&
                               !t.sketches[m_meshInstances[i].meshId][1].empty();
            out[count++].mask = mask(i) | (i < m_land->others ? 32u : 0u) |
                                (t.reflectedCover && !m_meshInstances[i].falls && !crown ? 64u : 0u);
        };
        for (uint32_t i = 0; i < m_land->others; ++i) add(i);
        for (uint32_t i = 0; i < m_falls->count(); ++i) add(m_falls->first + i);
        for (const auto* n : m_land->shown[LiveLand::Ground]) {
            add(m_land->groundBase(*n));
            if (const auto* batch = m_land->fragmentsOn(*n))
                for (const auto& group : batch->groups)
                    if (group.wanted) add(group.instance);
        }
        if (m_levelPass) for (uint32_t i : t.near) add(i);
        else for (const auto* n : m_land->shown[LiveLand::Forest]) {
            if (n->tile.level) continue;
            for (uint32_t i = 0; i < n->trees; ++i) add(m_land->treeBase(*n) + i);
            for (uint32_t i = 0; n->small >= 0 && i < std::min(uint32_t(n->plants.size()) - n->trees, m_land->smallEach); ++i) add(m_land->smallBase(*n) + i);
        }
    } else {
        // Most of it stays the same, so only moving meshes are worked out again.
        const bool first = t.instances.empty();
        if (first) t.instances.resize(t.count);
        for (uint32_t i = 0; i < t.count; ++i) {
            if (first || m_meshInstances[i].moves || m_meshDirty) t.write(i);
            t.instances[i].mask = mask(i);
        }
    }
    if (m_land) {
    } else if (t.left.empty()) memcpy(out, t.instances.data(), t.count * sizeof(t.instances[0]));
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
