#include "live_land.h"
#include "current_packet.h"
#include "reflected_cover.h"
#include "canopy_surface.h"
#include "land_solids.h"
#include "lens_contact.h"
#include "forest_density.h"
#include "stand_transition.h"
#include "canopy_survey.h"
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QFile>
#include <QVulkanFunctions>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <future>
#include <limits>

bool RayRenderer::LiveLand::coverWavelets() {
    static const bool enabled = qEnvironmentVariable("RAY_COVER_WAVELETS", "1").toInt() == 1;
    return enabled;
}

namespace {
bool blendCrowns() {
    static const bool enabled = qEnvironmentVariable("RAY_CROWN_BLEND", "1").toInt() == 1;
    return enabled;
}

// Near zenith and nadir the vertical component can round to exactly +/-1.
// The horizontal components still carry the small angle away from vertical.
void aimSun(parametric::SunLight& sun, const QVector3D& toward) {
    sun.elevation = std::atan2(toward.y(), std::hypot(toward.x(), toward.z())) * float(180 / M_PI);
    sun.azimuth = std::atan2(toward.x(), toward.z()) * float(180 / M_PI);
}

// The ground bends down with distance from the middle, as on the Earth.
double bend(double x, double z) { return (x * x + z * z) / (2 * 6371000.); }
constexpr uint32_t standMaterial = 0xffffff00u, suspended = 0xffffffc0u, heap = 16; // as in field/clouds.glsl
constexpr int topStand = scatter_shadow::topStand; // from here on up, the color of the ground stands for forest
using Land = parametric::Land;
using Planet = parametric::Planet;
using Vec = Planet::Vec;
using namespace land_math;
Land::Tile flat(const Planet::Tile& t) { return {0, t.level, t.x, t.z}; }
// Droplets hide the same from all sides, where half of a leaf's area shows.
SplatLevels::Piece pieceOf(const parametric::Weather::Puff& p) {
    SplatLevels::Piece out;
    out.at = QVector3D(p.at[0], p.at[1], p.at[2]);
    out.area = 2 * p.area;
    for (int k = 0; k < 6; ++k) out.cov[k] = p.shape[k];
    for (int k : {0, 3, 5}) out.facing[k] = out.area / 3;
    return out;
}
} // namespace

parametric::Transform RayRenderer::LiveLand::placed(const Node& n, const Frame& in) const {
    const auto at = in.toScene(n.origin);
    return {at.x(), at.y(), at.z(), 1, in.turn};
}

parametric::Transform RayRenderer::LiveLand::placed(const Node& n, const Plant& p, const Frame& in) const {
    const auto at = in.toScene({n.origin[0] + p.at.x(), n.origin[1] + p.at.y(), n.origin[2] + p.at.z()});
    return {at.x(), at.y(), at.z(), p.scale, (in.turn * p.turn).normalized()};
}

RayRenderer::LiveLand::LiveLand(RayRenderer& renderer, int64_t seed, const std::optional<parametric::PlanetSpec>& ball, const std::vector<parametric::Clearing::Box>& clearing, bool zeroCover, const std::string& substance, const std::map<std::string, parametric::Liquid>& liquids, bool windSpeedSet, const std::vector<uint32_t>& meshes, uint32_t covers)
    : gravity(renderer.m_surfaceGravity.value_or(9.81)),
      seaWind{windSpeedSet ? renderer.m_wind[0] : 6., renderer.m_wind[1]}, defaultSeaWind(!windSpeedSet),
      r(renderer), land(seed, ball || clearing.empty() ? nullptr : std::make_shared<parametric::Clearing>(clearing)), models(meshes) {
    if (ball) {
        QElapsedTimer spent;
        spent.start();
        if (r.m_frameLog && qEnvironmentVariableIsSet("RAY_LOG_SHADE_TILE")) {
            const auto parts = qgetenv("RAY_LOG_SHADE_TILE").split(',');
            bool f = false, i = false, j = false;
            const Tile tile{parts.value(0).toInt(&f), 0, parts.value(1).toInt(&i), parts.value(2).toInt(&j)};
            if (parts.size() == 3 && f && i && j && tile.face >= 0 && tile.face < 6 &&
                tile.x >= 0 && tile.x < tile.count() && tile.z >= 0 && tile.z < tile.count())
                shadeTrace = ShadeTrace{tile};
            else qWarning("RAY_LOG_SHADE_TILE expects a level zero face,x,z");
        }
        solidFacets = ball->solidFacets;
        planet.emplace(planetOf(*ball));
        if (ball->gas) gas.emplace(*ball->gas, planet->referenceRadius());
        radiusExplicit = ball->radiusM.has_value();
        const Vec home = planet->home();
        body = ball->name();
        cartesian = canonicalFrame = ball->canonicalFrame;
        frame = next = start = sky = nextSky = Frame::above(home, planet->referenceRadius());
        placement = start;
        if (const auto& origin = ball->placementOrigin) {
            const Place site{body, origin->latitude, origin->longitude, origin->height, -origin->yaw};
            placement = site.localFrame(start.radius);
        }
        // Boxes stay where they are when the scene moves along.
        if (!clearing.empty()) planet.emplace(planet->cleared(std::make_shared<parametric::Clearing>(clearing, placement.at, placement.axis[0], placement.axis[1], placement.axis[2])));
        if (const auto* scene=planet->scatter(); scene && !scene->stream.empty()) {
            regions=std::make_shared<RegionCache>(QString::fromStdString(scene->stream));
            if (qEnvironmentVariableIntValue("RAY_SURFACE_SELECTION")) selection=std::make_unique<Selection>();
            planet.emplace(planet->withSurfaceSource(regions));
        }
        // A patch may span just a handful of tiles. Prune empty forest
        // branches before requesting their terrain, mesh slots or pages.
        if (const auto* patch = planet->scatter())
            for (const auto& entry : patch->tiles) {
                const auto& home = entry.first;
                for (int l = 0; l < Planet::levels; ++l)
                    if (!occupiedForest.insert(keyOf(Forest, {int(home[0]), l, home[1] >> l, home[2] >> l})).second) break;
            }
        for (const auto& it : planet->bodies()) {
            if (!r.m_ground) break;
            if (!it.radius) {
                const auto own = liquids.find(it.liquid);
                sea = Lake{{}, float(it.level), 0, own == liquids.end() ? parametric::Liquid{} : own->second,
                           own == liquids.end() ? 1.333f : r.m_materials.materials().at(r.m_materials.find(it.liquid)).ior, it.liquid};
                continue;
            }
            const double from = planet->referenceRadius() + it.level;
            const auto& liquid = liquids.at(it.liquid);
            lakes.push_back({{it.middle[0] * from, it.middle[1] * from, it.middle[2] * from}, float(it.level), float(it.radius * Planet::Body::reach), liquid,
                             r.m_materials.materials().at(r.m_materials.find(it.liquid)).ior, it.liquid});
            widest = std::max(widest, 2 * it.radius);
        }
        conditions = ball->weatherGrid;
        if (conditions) {
            for (const auto& flow : conditions->currents)
                for (const auto& k : flow.knots) flowing |= k.ice < 1.;
            shoreline.emplace(*conditions);
            const place_math::Axes axes(shoreline->anchor);
            const auto a = conditions->at(axes.up);
            const auto tangent = [&](int k) {
                const Vec v{a[k],a[k+1],a[k+2]};
                return std::array<double,2>{land_math::dot(v,axes.east),-land_math::dot(v,axes.north)};
            };
            seaWind = tangent(4);
            current = tangent(7);
            flux = tangent(10);
            for (int j=0; j<2; ++j) seaWind[j] = conditions->surfaceWind*seaWind[j]-current[j];
            defaultSeaWind = false;
            if (a[15] >= .5f) {
                seaRms = conditions->heightPerSqrtEnergy * std::sqrt(a[13]) / 4;
                swellRms = conditions->heightPerSqrtEnergy * std::sqrt(a[14]) / 4;
            }
        } else if (const auto& request = ball->seaWind) {
            shoreline.emplace(*request, *planet, r.m_ground);
            if (anchoredWaves()) {
                seaFetchM = shoreline->fetch.fetchM;
                const double angle = request->toward * place_math::degree;
                seaWind = {std::sin(angle) * request->speed, -std::cos(angle) * request->speed};
                defaultSeaWind = false;
            }
        }
        makeWaves();
        const double made = spent.nsecsElapsed() * 1e-9;
        skyField = ball->cloudField ? ball->cloudField : conditions;
        cloudless = zeroCover || (skyField && !skyField->hasClouds());
        if (r.m_air > 0 && skyField && !cloudless) {
            const int64_t weatherSeed = skyField->seed ? *skyField->seed : seed;
            weather.emplace(weatherSeed, skyField, *planet);
            rows[0] = r.suspensionRow("drops");
            rows[1] = r.suspensionRow("ice");
            rows[2] = r.suspensionRow(substance);
            if (ball->cloudField && !substance.empty()) rows[0] = rows[1] = rows[2];
            heaps = rows[skyField->layered ? skyField->substances[0] : substance.empty() ? 0 : 2];
            if (skyField->layered) {
                parametric::HighClouds::Source source{
                    [this](const std::vector<Vec>& up, double cell, Weather::Column* out) { weather->columns(up, cell, out); },
                    [this](const Vec& up) { return weather->along(up); }, {}, weatherSeed, planet->referenceRadius()};
                // Ordinary coupled columns already include their convection.
                if (!skyField->storms.empty()) source.storms = [this](const Tile& t) { return weather->storms(t); };
                high.emplace(std::move(source));
            }
        }
        if (qEnvironmentVariableIsSet("RAY_LOG_LAND")) printf("planet %s made in %.2f s, its weather in %.2f s\n", body.c_str(), made, spent.nsecsElapsed() * 1e-9 - made);
        // The wind of the scene at the start turns the whole sky.
        const double speed = std::hypot(r.m_wind[0], r.m_wind[1]);
        const Vec toward = start.toWorld({r.m_wind[0], 0, r.m_wind[1]});
        if (speed > 0) windAxis = unit(cross(start.axis[1], {toward[0] - start.at[0], toward[1] - start.at[1], toward[2] - start.at[2]}));
        // Wind can carry a spatially uniform sounding. Geographic fields
        // and storm bands stay registered to their supplied coordinates.
        const bool anchored = skyField && (conditions || skyField->rows.size() != 1 || !skyField->storms.empty());
        windTurn = anchored ? 0 : speed / planet->referenceRadius();
    }
    // A groundless planet supplies a moving frame, but has no tiles, workers,
    // or cover instance. All meshes so far were placed by the scene itself.
    if (!r.m_ground) {
        others = uint32_t(r.m_meshInstances.size());
        return;
    }
    const auto& range = r.m_meshRanges[covers];
    for (uint32_t i = 0; i < range.triCount; ++i) coverMaterial.push_back(r.m_meshTriangles[range.triBase + i].materialId);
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
        const float far = planet ? 1.3f * float(planet->referenceRadius()) : float(Land::side);
        r.m_meshBounds.push_back({-far, -far, -far, triBase, far, far, far, trisEach});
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
    // Keep authored poses in the starting frame. Instance tracks update
    // these local poses so a later origin change carries the latest sample.
    const bool anchored = r.m_scene && !r.m_scene->localSolid && !r.m_scene->physics.active();
    if (ball && (ball->placementOrigin || anchored)) {
        authored.reserve(others);
        for (uint32_t i = 0; i < others; ++i) authored.push_back(r.m_meshInstances[i].xform);
        if (ball->placementOrigin) placeAuthored(frame);
    }
    for (uint32_t i = 0; i < groundSlots; ++i) {
        add(firstMesh + i);
        auto& slot = r.m_meshInstances.back();
        slot.ground = true;
        if (ball && ball->groundFinish) slot.materialId = *ball->groundFinish;
    }
    if (ball) surfaceMix = ball->surfaceMix;
    if (ball && ball->fragments) {
        fragmentPatch = ball->fragments;
        buildFragments();
    }
    if (vegetated()) {
        const auto* patch = planet ? planet->scatter() : nullptr;
        const auto& palette = patch ? patch->palette() : Land::models();
        for (size_t i = 0; i < models.size(); ++i) {
            isSmall.push_back(palette[i].small());
            flexible.push_back(palette[i].flexible);
        }
        if (std::find(flexible.begin(), flexible.end(), true) != flexible.end()) prepareBlades();
        firstTree = uint32_t(r.m_meshInstances.size());
        for (uint32_t i = 0; i < treeSlots * treesEach; ++i) add(models[i % models.size()]), r.m_meshInstances.back().plant = true;
        firstSmall = uint32_t(r.m_meshInstances.size());
        if (planet && planet->scatter() && planet->scatter()->layered)
            smallEach *= parametric::ScatterPatch::layerFactor;
        for (uint32_t i = 0; i < smallCapacity; ++i) add(models[i % models.size()]), r.m_meshInstances.back().plant = true;
    }
    firstAnchor = uint32_t(r.m_meshInstances.size());
    for (uint32_t i = 0; i < anchors; ++i) add(firstMesh), r.m_meshInstances.back().ground = true;
    firstSky = uint32_t(r.m_meshInstances.size());
    // Clouds of their own shape have a material here, which tells them from the
    // fields of cloud in tiles, see sampleLight in ray.comp.
    for (uint32_t i = 0; weather && i < skySlots * skyEach; ++i) add(firstMesh), r.m_meshInstances.back().ground = true, r.m_meshInstances.back().materialId = suspended + heap + heaps;
    if (weather)
        for (const auto& m : Weather::models()) {
            std::map<uint32_t, std::vector<SplatLevels::Piece>> pieces;
            QVector3D lo(1e30f, 1e30f, 1e30f), hi = -lo;
            for (const auto& p : m.puffs) {
                pieces[0].push_back(pieceOf(p));
                for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], p.at[k]), hi[k] = std::max(hi[k], p.at[k]);
            }
            cloudMiddles.push_back((lo + hi) / 2);
            SplatLevels built;
            built.build(pieces, packNormal);
            for (const bool close : {false, true})
                for (const auto& level : built.levels)
                    if (level.count <= (close ? 2000u : 200u)) {
                        cloudSketches[close].emplace_back(built.splats.begin() + level.first, built.splats.begin() + level.first + level.count);
                        break;
                    }
        }
    TileStore::Setup rooms;
    rooms[TileStore::Ground] = {groundSlots}, rooms[TileStore::Clouds] = {skySlots};
    if (vegetated()) rooms[TileStore::Trees] = {treeSlots}, rooms[TileStore::Grass] = {smallCapacity / smallEach};
    rooms[TileStore::Pages] = {tilePages, anchors};
    store = std::make_unique<TileStore>(rooms, [this](TileStore::Tile& t) {
        [[maybe_unused]] static thread_local const bool named = (nameThread("ray tiles"), true);
        make(node(t)), weigh(node(t));
    }, std::clamp(int(std::thread::hardware_concurrency()) * 3 / 4, 1, 24));
    store->trade(trade = std::max(0.f, qEnvironmentVariable("RAY_TILE_TRADE").toFloat()));
    if (qEnvironmentVariableIsSet("RAY_LAND_MEMORY")) store->limit(uint64_t(std::max(1, qEnvironmentVariableIntValue("RAY_LAND_MEMORY"))) * 1000000);
}

// Fixed tile-local meshes live immediately after the ground instances. They
// have no plant slots, no colliders and no fixed-scene transform to pin the
// frame. The parent ground slot owns visibility and frame changes.
void RayRenderer::LiveLand::buildFragments() {
    using Patch = parametric::FragmentPatch;
    std::map<Patch::Color, uint32_t> palette;
    const auto material = [&](const Patch::Color& rgb) {
        auto [entry, inserted] = palette.emplace(rgb, 0);
        if (inserted) {
            Material matte{rgb[0], rgb[1], rgb[2], uint32_t(parametric::MaterialType::Diffuse), 1, 0, 1, 0};
            entry->second = r.m_materials.add(matte);
        }
        return entry->second;
    };
    for (const auto& [home, items] : fragmentPatch->tiles) {
        const auto batch = fragments::build(*planet, home, *fragmentPatch, material);
        if (!batch.accepted) continue;
        const auto key = keyOf(Ground, {int(home[0]), 0, home[1], home[2]});
        const uint64_t bit = uint64_t(1) << fragmentTiles.size();
        for (int l = 1; l < Planet::levels; ++l)
            fragmentDescendants[keyOf(Ground, {int(home[0]), l, home[1] >> l, home[2] >> l})] |= bit;
        auto& tile = fragmentTiles[key];
        tile.bit = bit;
        fragmentsAccepted += batch.accepted;
        for (const auto& [octave, group] : batch.groups) {
            tile.groups.push_back({group.projection, uint32_t(r.m_meshInstances.size()), group.count});
            r.m_meshInstances.push_back({"", {}, UINT32_MAX, r.appendLocalMesh(group.mesh), false});
            ++fragmentGroups;
        }
    }
}

void RayRenderer::LiveLand::chooseFragments() {
    wantedTiles = fragmentsWanted = 0;
    const float pixel = view().pixel;
    for (auto& [key, tile] : fragmentTiles)
        for (auto& group : tile.groups) {
            group.wanted = group.projection.resolves(eyeWorld, pixel, group.wanted);
            if (!group.wanted) continue;
            wantedTiles |= tile.bit;
            fragmentsWanted += group.count;
        }
}

bool RayRenderer::LiveLand::refineForFragments(const Node& n) {
    // A piece on a decimated triangle can float or disappear under a ridge.
    // Keep its original support. Allow up to 128 extra child slots within
    // the existing terrain pool, below the 136-slot coast reserve.
    if (!wantedTiles || n.kind != Ground || !n.tile.level || fragmentSplits >= 32) return false;
    const auto entry = fragmentDescendants.find(n.key);
    if (entry == fragmentDescendants.end() || !(wantedTiles & entry->second)) return false;
    ++fragmentSplits;
    return true;
}

WaveClock RayRenderer::LiveLand::seaClock() const {
    return WaveClock::select(anchoredWaves(), r.m_epochSeconds, r.m_trackTime, r.m_windTime);
}

void RayRenderer::LiveLand::makeWaves() {
    if (conditions) {
        regionalSea = {};
        seaWaves = {};
        seaStats = {};
    } else if (sea) {
        seaWaves = parametric::Waves(seaWind[0], seaWind[1], seaFetchM, gravity, sea->liquid, mostWaves);
        seaStats = seaWaves.statistics();
    }
    // Hills around a lake keep about half of the wind away.
    if (!lakes.empty()) {
        waves = parametric::Waves(.5 * r.m_wind[0], .5 * r.m_wind[1], widest, gravity, lakes[0].liquid, mostWaves);
        lakeStats = waves.statistics();
    }
    wavesFrom = {};
    packet.words.clear();
}

RayRenderer::LiveLand::~LiveLand() {
    if (regions) regions->cancel();
    if (recoverRegion.valid()) recoverRegion.wait();
    if (refreshedLeaf.valid()) refreshedLeaf = {};
    waitForMaps();
}

// Both maps can still be reading tiles when the store is resized or released.
void RayRenderer::LiveLand::waitForMaps() {
    for (auto& m : maps) m.wait();
    for (auto& m : nearWork) m.wait();
}

void RayRenderer::LiveLand::releaseBuffers() {
    if (!store) {
        now = 0;
        return;
    }
    idle.reset();
    waitForMaps();
    maps.clear(), nearWork.clear();
    if (regions) regions->cancel();
    if (recoverRegion.valid()) recoverRegion.wait();
    if (refreshedLeaf.valid()) refreshedLeaf = {};
    store->clear();
    recentFields.clear();
    recoveryHome.reset();
    if (regions) regions->resume();
    for (auto& s : shown) s.clear();
    blending.clear();
    sheetShadows.clear();
    rebuilt.clear();
    now = mappedAt = cloudMapAt = nearAt = 0, cloudReach = 0;
    dropMaps = dropNear = false;
    auto* vk = r.m_devFuncs;
    const auto dev = r.m_window->device();
    if (vertexMap) vk->vkUnmapMemory(dev, r.m_meshVertexBufferMemory);
    if (triangleMap) vk->vkUnmapMemory(dev, r.m_meshTriBufferMemory);
    for (auto [buffer, memory] : {std::pair{&index, &indexMemory}, {&scratch, &scratchMemory}, {&spare, &spareMemory}}) {
        vk->vkDestroyBuffer(dev, *buffer, nullptr);
        vk->vkFreeMemory(dev, *memory, nullptr);
        *buffer = {}, *memory = {};
    }
    vertexMap = nullptr, triangleMap = nullptr, indexMap = nullptr, spareMap = nullptr;
}

void RayRenderer::LiveLand::createBuffers() {
    if (!store) return;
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
    r.createBuffer(VkDeviceSize(groundSlots) * trisEach * 12, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, index, indexMemory);
    map(indexMemory, indexMap);
    indexAddress = address(index);
    // A view at rest and a hidden window draw no frames, and other programs may
    // need the memory of tiles all the same.
    idle = std::make_unique<QTimer>();
    QObject::connect(idle.get(), &QTimer::timeout, [this] {
        if (now && now == idleSince) {
            // Maps that are done stay here until the next frame, and read no tile any more.
            const auto runs = [](auto& m) { return m.wait_for(std::chrono::seconds(0)) != std::future_status::ready; };
            store->pin(std::any_of(maps.begin(), maps.end(), runs) || std::any_of(nearWork.begin(), nearWork.end(), runs));
            store->rest();
        }
        idleSince = now;
    });
    idle->start(3000);
}

float RayRenderer::LiveLand::height(float x, float z) const {
    if (!planet) return float(land.height(x, z, 2) - bend(x, z));
    // The ball at this place, then the hill on it.
    const double r = planet->referenceRadius(), side2 = double(x)*x + double(z)*z;
    const double down = r == Planet::radius ? bend(x, z) : side2 / (r + std::sqrt(std::max(0., r*r - side2)));
    return float(planet->surface(frame.toWorld({x, float(-down), z}), 2) - down);
}

float RayRenderer::LiveLand::floorAt(float x, float y, float z) const {
    if (!planet) return height(x, z);
    // A tangent-plane projection to sea level can land on the opposite
    // bank. Probe along the eye's radius while collision tiles arrive,
    // just as the approach does. Express clearance in local metres.
    const Vec eye = frame.toWorld({x, y, z});
    const double radius = std::sqrt(dot(eye, eye));
    if (!(radius > 0)) return height(x, z);
    return float(y - (radius - planet->referenceRadius() - planet->surface(unit(eye), 2)));
}

// ---- Making tiles, on the threads of the store

// What the tile needs in video memory, and what it takes here.
void RayRenderer::LiveLand::weigh(Node& n) const {
    n.needs = n.pool == TileStore::Pages ? n.layout.pages : n.pool == TileStore::Clouds ? !n.plants.empty() : 1;
    const auto of = [](const auto& list) { return list.capacity() * sizeof(list[0]); };
    n.bytes = sizeof(Node) + of(n.vertices) + of(n.materials) + of(n.turned) + of(n.plants) + of(n.splats.splats) + of(n.layout.runs);
}

void RayRenderer::LiveLand::makeSky(Node& n) const {
    const auto& t = n.tile;
    n.origin = t.origin(planet->referenceRadius());
    const Vec up = unit(n.origin), x = unit(cross(std::abs(up[1]) < .9 ? Vec{0, 1, 0} : Vec{1, 0, 0}, up));
    n.axis[0] = narrow(x), n.axis[1] = narrow(up), n.axis[2] = narrow(cross(x, up));
    n.lo = QVector3D(1e30f, 1e30f, 1e30f), n.hi = -n.lo;
    // A box around the middles of 8 x 8 parts, and what is around those.
    for (int k = 0; k < 64; ++k) {
        const Vec p = Tile{t.face, t.level - 3, 8 * t.x + k % 8, 8 * t.z + k / 8}.origin(planet->referenceRadius());
        const auto d = narrow(Vec{p[0] - n.origin[0], p[1] - n.origin[1], p[2] - n.origin[2]});
        for (int a = 0; a < 3; ++a) {
            const float along = QVector3D::dotProduct(d, n.axis[a]);
            n.lo[a] = std::min(n.lo[a], along), n.hi[a] = std::max(n.hi[a], along);
        }
    }
    const float edge = float(t.size() * planet->metresPerNominal() / 13) + 2000;
    n.lo -= QVector3D(edge, 0, edge), n.hi += QVector3D(edge, n.kind == High ? float(Weather::highest) : 9000, edge);
    if (n.kind == High) {
        std::map<uint32_t, std::vector<SplatLevels::Piece>> pieces;
        for (const auto& p : high->tile(t)) pieces[suspended + (p.heap ? heap : 0) + rows[p.substance]].push_back(pieceOf(p));
        pack(n, pieces);
        n.asset.soft = true;
        return;
    }
    if (t.level == Weather::cloudLevel) {
        for (const auto& c : weather->clouds(t)) {
            // The provider can request banks wider and taller than the
            // ordinary sky margins. Include their actual scaled support.
            if (skyField) {
                const auto& model = Weather::models()[c.model];
                for (int a = 0; a < 3; ++a) {
                    const float mid = QVector3D::dotProduct(narrow(c.at), n.axis[a]);
                    const float span = c.scale * (a == 1 ? model.tall : model.wide);
                    if (a != 1) n.lo[a] = std::min(n.lo[a], mid - span);
                    n.hi[a] = std::max(n.hi[a], mid + span);
                }
            }
            const auto axes = Planet::axes(t.face, c);
            auto big = [](const Planet::Small& v) { return Vec{v[0], v[1], v[2]}; };
            n.plants.push_back({c.model, narrow(c.at), turnTo(big(axes[0]), big(axes[1]), big(axes[2])), c.scale});
        }
        return;
    }
    std::map<uint32_t, std::vector<SplatLevels::Piece>> pieces;
    for (const auto& p : weather->deck(t)) pieces[suspended + heap + heaps].push_back(pieceOf(p));
    pack(n, pieces);
    n.asset.soft = true;
}

// Levels over the Gaussians of a tile.
void RayRenderer::LiveLand::pack(Node& n, std::map<uint32_t, std::vector<SplatLevels::Piece>>& pieces, const std::vector<QVector3D>& ground) const {
    if (pieces.empty()) return;
    QVector3D lo(1e30f, 1e30f, 1e30f), hi = -lo;
    for (const auto& [material, list] : pieces)
        for (const auto& p : list)
            for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], p.at[k]), hi[k] = std::max(hi[k], p.at[k]);
    n.splats.build(pieces, packNormal);
    // Low, solid scatter shares page storage with stands, but has no crown.
    if (n.kind == Forest && !(regions && planet->scatter()->bareStream)) {
        const bool sampled = regions && n.fieldPieces && !n.fieldHome;
        const float width = sampled ? float(n.tile.cell()*planet->metresPerNominal()*(n.tile.level==1 ? 4 : 8)) : 0.f;
        forest_density::crowns(n.splats, ground, planet ? n.axis[1] : QVector3D(0, 1, 0),
                               n.tile.level > 2, bool(regions), width);
    }
    n.asset.levels = n.splats.levels;
    n.layout = PageLayout(n.splats);
    n.own = (lo + hi) / 2;
    n.asset.radius = (hi - lo).length() / 2 + float(n.tile.cell());
    if (aloft(n.kind)) n.asset.boundCloud(n.splats, n.own);
}

void RayRenderer::LiveLand::make(Node& n) const {
    const auto& t = n.tile;
    if (aloft(n.kind)) return makeSky(n);
    const bool extended = n.kind == Forest && planet && planet->scatter() && planet->scatter()->meadow;
    const bool trees = t.level <= (extended ? parametric::ScatterPatch::fieldLevel : 2);
    const double spacing = t.cell() * (planet ? planet->metresPerNominal() : 1.);
    // What both worlds give, relative to the middle of the tile.
    std::vector<QVector3D> point, normal;
    std::vector<Land::Cover> cover;
    std::vector<std::array<float, 3>> color; // a cell of the flat land has that of its cover
    std::optional<Land::Ground> square;
    std::optional<Planet::Ground> piece;
    std::shared_ptr<const Planet::SurfaceRegion> material;
    const double west = flat(t).west(), north = flat(t).north(); // of the flat land
    if (planet) {
        // A field page copies the original transforms. Its shadow density
        // needs the same terrain footprint, without a new placement query.
        // Survey the actual bed. The sea surface is clamped to the datum
        // and rounded to float, so its height can exceed seaLevel().
        const bool survey = n.kind == Forest && regions && !planet->scatter()->bareStream && t.level >= 2;
        piece = survey ? planet->ground(t, trees) : planet->surface(n.fieldHome.value_or(t), trees);
        if (regions && n.kind == Ground && !t.level) {
            material = planet->surfaceRegion(t, true);
            n.missingLeaf = !material && planet->streamed(t);
        }
        n.origin = piece->origin;
        for (const auto& p : piece->point) point.push_back(narrow(p));
        for (const auto& u : piece->normal) normal.push_back(narrow(u));
        cover = piece->cover, color = piece->color;
        const Vec up = unit(n.origin), z = unit(cross(wide(point[side - 1] - point[0]), up));
        n.axis[0] = narrow(cross(up, z)), n.axis[1] = narrow(up), n.axis[2] = narrow(z);
    } else {
        square = land.ground(flat(t), trees);
        n.origin = {west + t.size() / 2, 0, north + t.size() / 2};
        for (int j = 0; j < side; ++j)
            for (int i = 0; i < side; ++i) {
                const double x = west + i * t.cell(), z = north + j * t.cell();
                point.push_back({float(x - n.origin[0]), float(square->height[size_t(j) * side + i] - bend(x, z)), float(z - n.origin[2])});
            }
        for (const auto& u : square->normal) normal.push_back(narrow(u));
        cover = square->cover;
        for (int k = 0; k < 3; ++k) n.axis[k][k] = 1;
    }
    n.lo = QVector3D(1e30f, 1e30f, 1e30f), n.hi = -n.lo;
    for (const auto& p : point)
        for (int k = 0; k < 3; ++k) {
            const float along = QVector3D::dotProduct(p, n.axis[k]);
            n.lo[k] = std::min(n.lo[k], along), n.hi[k] = std::max(n.hi[k], along);
        }
    if (n.kind == Ground) {
        // Hash the actual post-inundation grid as it enters mesh construction.
        // Never resample the provider for diagnostics.
        static const bool trace = qEnvironmentVariableIsSet("RAY_LOG_LAND");
        if (trace && piece && !planet->heightRevision().empty()) {
            const QByteArrayView bytes(reinterpret_cast<const char*>(piece->height.data()),
                                       qsizetype(piece->height.size() * sizeof(float)));
            n.sourceDigest = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex().toStdString();
        }
        n.finishDigest.clear();
        if (piece && !piece->finish.empty() && t.level == 0) {
            const QByteArrayView bytes(reinterpret_cast<const char*>(piece->finish.data()),
                                       qsizetype(piece->finish.size()*sizeof(uint32_t)));
            n.finishDigest = QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex().toStdString();
        }
        n.coast = piece && piece->low == float(planet->seaLevel()) && piece->high > piece->low;
        n.vertices.reserve(vertsEach);
        const auto down = [&](size_t k) { return planet ? -narrow(unit({n.origin[0] + point[k].x(), n.origin[1] + point[k].y(), n.origin[2] + point[k].z()})) : QVector3D(0, -1, 0); };
        auto add = [&](int i, int j, float deep) {
            const size_t k = size_t(j) * side + i;
            const auto& u = normal[k];
            const auto p = deep > 0 ? point[k] + deep * down(k) : point[k];
            // The mean color of the cells around, as groundColor reads it.
            float sum[3]{}, count = 0, snow = 0;
            for (int b = std::max(0, j - 1); b < std::min(j + 1, Land::cells); ++b)
                for (int a = std::max(0, i - 1); a < std::min(i + 1, Land::cells); ++a, ++count) {
                    const size_t cell = size_t(b) * Land::cells + a;
                    snow += cover[cell] == Land::Snow;
                    for (int c = 0; c < 3; ++c) sum[c] += color.empty() ? Land::coverColors[cover[cell]][c] : color[cell][c];
                }
            // Never the bits of a number that is none. As a number it is .5 to
            // 2, or below .5 for a corner on the sea, which groundColor leaves
            // plain.
            const bool seaCorner = piece && piece->height[k] == float(planet->seaLevel());
            uint32_t packed = seaCorner ? 0x3e000000u : 0x3f000000u;
            if (seaCorner && conditions && !conditions->seaIce.empty()) {
                const float frozen = conditions->iceFraction(unit({n.origin[0] + point[k].x(),
                    n.origin[1] + point[k].y(), n.origin[2] + point[k].z()}));
                // Keep the sea flag and all RGB bits. Exponent bytes
                // 0x3e..0x20 encode open through solid for the sea pass.
                packed -= uint32_t(std::lround(30*frozen)) << 24;
                for (int c = 0; c < 3; ++c)
                    sum[c] += frozen*(count*conditions->iceReflectance[c] - sum[c]);
            }
            for (int c = 0; c < 3; ++c) packed |= uint32_t(std::lround(255 * std::sqrt(std::min(1.f, sum[c] / count)))) << 8 * c;
            float bits;
            if (piece && !piece->finish.empty() && !seaCorner && !snow) packed = piece->finish[k];
            memcpy(&bits, &packed, 4);
            float cell = float(spacing);
            if (material) {
                // L0 spacing follows from the radius. Store the two raw
                // channels and an edge weight in the mantissa of a negative
                // finite V, decoded by groundColor. Skirts have zero weight.
                const auto [r, g] = material->sample(2*i, 2*j);
                // Mineral grain is world anchored and its diameter and phase
                // continue across regions, including the four-way junction
                // at latitude and longitude zero. Never cut a bare strip there.
                const double edge = planet->scatter()->bareStream ? 1. :
                    std::min({i, j, Land::cells - i, Land::cells - j, 2}) * .5;
                const double support = planet->scatter()->frozenStream ? 1. :
                    piece->height[k] <= planet->seaLevel() ? 0. : 1. - snow / count;
                const auto weight = uint32_t(std::lround(127 * edge * support));
                const uint32_t detail = 0xbf800000u | (weight << 16) |
                    (uint32_t(std::lround(255 * g)) << 8) | uint32_t(std::lround(255 * r));
                memcpy(&cell, &detail, 4);
            }
            n.vertices.push_back({p.x(), p.y(), p.z(), u.x(), u.y(), u.z(), bits, cell});
        };
        for (int j = 0; j < side; ++j)
            for (int i = 0; i < side; ++i) add(i, j, 0);
        // A skirt spans both physical curvature and relief differences.
        // Bound the relief allowance so small bodies never pierce their opposite side.
        const float deep = float(std::max(4 * spacing, std::min(4 * t.cell(), 18000.)));
        for (int edge = 0; edge < 4; ++edge)
            for (int i = 0; i < side; ++i) edge < 2 ? add(i, edge ? side - 1 : 0, deep) : add(edge == 3 ? side - 1 : 0, i, deep);
        for (auto c : cover) n.materials.push_back(coverMaterial[c]);
        for (int j = 0; j < Land::cells; ++j)
            for (int i = 0; i < Land::cells; ++i) {
                const auto* a = &point[size_t(j) * side + i];
                n.turned.push_back(cutOther(a[0], a[1], a[side], a[side + 1], n.axis[1]));
            }
        return;
    }
    n.hi[1] += planet && planet->scatter() ? parametric::ScatterPatch::maxHeightM : 50;
    if (planet && t.level > topStand) return;
    if (regions && !planet->scatter()->bareStream && t.level >= 2) {
        std::optional<Planet::SurfaceRegion::CoverLayer> layer;
        const auto survey = regions->survey(*planet, *piece, layer);
        std::map<uint32_t, std::vector<SplatLevels::Piece>> pieces;
        n.sketched = canopy_survey::reduce(survey, *piece, planet->seaLevel(), models,
                                          r.m_worldTree->crowns, r.m_worldTree->sketches, pieces);
        if (layer) {
            n.fieldPieces=canopy_survey::cover(*layer,*piece,planet->seaLevel(),models,r.m_worldTree->sketches,pieces,-1,coverWavelets());
            if (n.fieldPieces) n.coverContrast=canopy_survey::coverContrast(*layer);
        }
        pack(n, pieces, point);
        return;
    }
    if (regions && t.level > 2) return;
    // Trees up to level 2 are the same on all levels, and stand on this one.
    if (planet && trees && !n.fieldHome)
        for (const auto& p : planet->plants(*piece,true,&n.missingLeaf,(selection || (regions && planet->scatter()->detailSpan)) ? &n.sourceDigest : nullptr)) {
            const auto axes = Planet::axes(t.face, p);
            auto big = [](const Planet::Small& v) { return Vec{v[0], v[1], v[2]}; };
            auto x = big(axes[0]), up = big(axes[1]), z = big(axes[2]);
            if (tipLean > 0 && flexible[p.model]) {
                const Vec across = cross(standWind, up);
                if (dot(across, across) > 1e-10) {
                    z = unit(across);
                    x = cross(up, z);
                    // Retain a little authored variation inside a stand.
                    const double yaw = .36 * std::sin(p.turn * place_math::degree);
                    for (int j = 0; j < 3; ++j) x[j] = x[j] * std::cos(yaw) - z[j] * std::sin(yaw);
                    z = cross(x, up);
                }
            }
            n.plants.push_back({p.model, narrow(p.at), turnTo(x, up, z), p.scale});
        }
    else if (!planet && trees) {
        std::vector<Tile> small{t};
        for (int level = t.level; level; --level) {
            std::vector<Tile> next;
            for (const auto& s : small)
                for (int i = 0; i < 4; ++i) next.push_back(s.child(i));
            small = std::move(next);
        }
        for (const auto& s : small)
            for (const auto& p : land.plants(t.level ? land.ground(flat(s)) : *square)) {
                if (t.level && isSmall[p.model]) break; // trees come first
                const double y = (t.level ? square->at(p.x, p.z) - .1 : p.y) - bend(p.x, p.z);
                n.plants.push_back({p.model, {float(p.x - n.origin[0]), float(y), float(p.z - n.origin[2])},
                                    parametric::Quat::fromAxisAngle(0, 1, 0, p.turn * float(M_PI / 180)), p.scale});
            }
    }
    if (t.level == 0) {
        while (n.trees < n.plants.size() && !isSmall[n.plants[n.trees].model]) ++n.trees;
        n.trees = std::min(n.trees, treesEach);
        return;
    }
    std::map<uint32_t, std::vector<SplatLevels::Piece>> pieces;
    auto add = [&](const SplatLevels::Piece& p, uint32_t material) { pieces[material].push_back(p); };
    // Collapse grass in spatial bins before building the ordinary projected
    // hierarchy. Preserve each material, projected area and second moment.
    using Cell = std::array<int, 3>;
    std::map<uint32_t, std::map<Cell, std::vector<SplatLevels::Piece>>> fields;
    const float fieldWidth = n.fieldHome ? 16.f : std::ldexp(2.f, 2 * t.level); // 8, 32, 128... metres
    // Preserve separate silhouettes in the first page of a small-only
    // stream. The ordinary splat hierarchy merges them by projected size.
    const bool bare = regions && planet->scatter()->bareStream;
    const bool compact = bare && t.level == 1;
    n.sketched = 0;
    // Give sparse first pages one more level of branch detail. Keep
    // their finest crown allocation within four ordinary child tiles.
    static const bool refine = qEnvironmentVariable("RAY_CROWN_REFINE", "1").toInt() == 1;
    bool close = refine && regions && t.level == 1 && !bare && !n.fieldHome;
    if (close) {
        size_t count = 0;
        for (const auto& tree : n.plants)
            if (!isSmall[tree.model]) count += r.m_worldTree->sketches[models[tree.model]][2].size();
        close = forest_density::fitsClose(count, treesEach);
    }
    forest_density::CrownSpacing crownSpacing;
    // Each tree as a few Gaussians merged from its model.
    for (const auto& tree : n.plants) {
        float m[9];
        tree.turn.toMatrix(m);
        for (auto& v : m) v *= tree.scale;
        const auto& choices = r.m_worldTree->sketches[models[tree.model]];
        const auto& sketch = choices[isSmall[tree.model] || t.level >= 2 ? 1 : close ? 2 : 0];
        if (close && sketch.size() > choices[0].size()) {
            const auto& crown = r.m_worldTree->crowns[models[tree.model]];
            crownSpacing.add(crown.area, crown.xx[0] + crown.xx[2], tree.scale);
        }
        if (!isSmall[tree.model] && !sketch.empty()) ++n.sketched;
        for (const auto& g : sketch) {
            SplatLevels::Piece p;
            if (isSmall[tree.model] && !bare) p.layer = SplatLevels::Layer::Ground;
            const float *s = g.shape, full[9] = {s[0], s[1], s[2], s[1], s[3], s[4], s[2], s[4], s[5]};
            for (int i = 0, k = 0; i < 3; ++i) {
                p.at[i] = tree.at[i] + m[3 * i] * g.at[0] + m[3 * i + 1] * g.at[1] + m[3 * i + 2] * g.at[2];
                float half[3]{};
                for (int b = 0; b < 3; ++b)
                    for (int a = 0; a < 3; ++a) half[b] += m[3 * i + a] * full[3 * a + b];
                for (int j = i; j < 3; ++j, ++k) p.cov[k] = half[0] * m[3 * j] + half[1] * m[3 * j + 1] + half[2] * m[3 * j + 2];
            }
            p.spectrum = r.m_meshRanges[models[tree.model]].spectrum;
            p.area = double(g.area) * tree.scale * tree.scale;
            for (int k : {0, 3, 5}) p.facing[k] = p.area / 3;
            if (compact) {
                add(p, g.material);
                n.asset.fieldArea += float(p.area);
            } else if (isSmall[tree.model] || t.level > 2) {
                Cell cell{};
                if (t.level < parametric::ScatterPatch::fieldLevel)
                    for (int j = 0; j < 3; ++j)
                        cell[j] = int(std::floor(QVector3D::dotProduct(p.at, n.axis[j]) / fieldWidth));
                fields[g.material][cell].push_back(p);
            } else add(p, g.material);
        }
    }
    n.fieldPieces = 0;
    if (compact)
        for (const auto& entry : pieces) n.fieldPieces += uint32_t(entry.second.size());
    for (const auto& [material, bins] : fields)
        for (const auto& [cell, group] : bins) {
            const auto merged = SplatLevels::merge(group.data(), group.size());
            if (n.fieldHome) n.asset.fieldArea += float(merged.area);
            add(merged, material);
            ++n.fieldPieces;
        }
    if (regions && t.level==1 && !n.fieldHome && !compact) {
        // plants() has just resolved these four coarse children. Reuse
        // their estimates without another worker request.
        for (int q=0; q<4; ++q) {
            const auto child=planet->surfaceRegion(t.child(q),false,true);
            if (child && child->layer)
                n.fieldPieces+=canopy_survey::cover(*child->layer,*piece,planet->seaLevel(),
                                                    models,r.m_worldTree->sketches,pieces,q,coverWavelets());
        }
    }
    std::vector<Plant>().swap(n.plants); // the page owns only the reduced representation
    if (!trees)
        for (const auto& g : planet ? planet->forest(*piece) : land.forest(*square)) {
            SplatLevels::Piece p;
            p.at = planet ? QVector3D(g.at[0], g.at[1], g.at[2])
                          : QVector3D(float(g.at[0] - n.origin[0]), float(g.at[1] - bend(g.at[0], g.at[2])), float(g.at[2] - n.origin[2]));
            p.area = 2 * g.area; // half of a piece that faces any way shows
            for (int k = 0; k < 6; ++k) p.cov[k] = g.shape[k];
            for (int k : {0, 3, 5}) p.facing[k] = p.area / 3;
            add(p, standMaterial + uint32_t(g.kind) - 1);
        }
    pack(n, pieces, point);
    crownSpacing.apply(n.asset.levels);
}

// ---- The quadtrees

RayRenderer::LiveLand::Node& RayRenderer::LiveLand::want(Kind kind, const Tile& tile, const Node* parent) {
    const uint64_t key = keyOf(kind, tile);
    auto* found = store->find(key);
    if (!found) {
        auto fresh = std::make_unique<Node>();
        fresh->kind = kind;
        fresh->tile = tile;
        fresh->pool = kind == Ground ? TileStore::Ground : kind == Forest && !tile.level ? TileStore::Trees : kind == Sky && tile.level == Weather::cloudLevel ? TileStore::Clouds : TileStore::Pages;
        fresh->top = fresh->always = !parent;
        if (parent) fresh->height = (parent->lo[1] + parent->hi[1]) / 2;
        fresh->residency = fresh->stamp = ++stamps;
        found = &store->add(key, std::move(fresh));
    }
    Node& n = node(*found);
    const bool asked = store->want(n, parent);
    // Restore the ordinary score before descendants inherit this rank.
    if (asked && n.ready && n.urgency.load(std::memory_order_relaxed) == std::numeric_limits<float>::max())
        rank(n);
    else if (asked && trade > 0 && (!n.ready || store->left(n.pool) < 64)) rank(n), n.order = n.urgency.load(std::memory_order_relaxed);
    else if (asked && !n.ready) {
        rank(n);
        // Coarse tiles are sent first, and the four of a parent together, since only
        // all four can show.
        const float share = (parent ? parent : &n)->urgency.load(std::memory_order_relaxed);
        n.order = float(tile.level) + share / (1 + share);
    }
    return n;
}

void RayRenderer::LiveLand::rank(Node& n) const {
    const auto& t = n.tile;
    const auto square = flat(t);
    const Vec& from = aloft(n.kind) ? eyeSky : eyeWorld;
    const double width = t.size() * (planet ? planet->metresPerNominal() : 1.);
    Vec at = planet ? t.origin(planet->referenceRadius()) : Vec{square.west() + t.size() / 2, 0, square.north() + t.size() / 2};
    const Vec up = planet ? unit(at) : Vec{0, 1, 0};
    for (int k = 0; k < 3; ++k) at[k] += n.height * up[k];
    const double away = std::hypot(from[0] - at[0], from[1] - at[1], from[2] - at[2]) - .7 * width;
    // What shows in the middle comes before what is behind the camera.
    const auto d = frameOf(n).toScene(at) - eye;
    const float look = std::max(focus.at(d, float(.7 * width)), soon.at(d, float(.7 * width)));
    n.urgency.store(float(width / std::max(away, .3 * width)) * (n.kind == Ground ? 2 : n.kind == Forest ? 1 : .5f) * look * look * magnified(d, float(.7 * width)), std::memory_order_relaxed);
}

// A tile gives way to four when its cells, or the Gaussians on them, would
// look too wide from here.
bool RayRenderer::LiveLand::splits(Node& n) const {
    const auto& t = n.tile;
    if (!t.level) return false;
    const float size = float(t.size());
    // Cells of high clouds are as wide as those of heaps one level up, and the
    // finest tiles have streaks that are too thin to show from further away.
    using parametric::HighClouds;
    if (n.kind == High) return t.level > HighClouds::closest && n.away < HighClouds::splitRange(t);
    if (n.kind == Sky) return t.level > Weather::cloudLevel && n.away < (t.level == Weather::firstDeck ? 3.25f : 5.f) * size;
    static const float fine = qEnvironmentVariableIsSet("RAY_GROUND_FINE") ? qEnvironmentVariable("RAY_GROUND_FINE").toFloat() : ground_split::fine;
    if (n.kind == Ground) return view().splits(t, n.coast, middle(n) - eye, n.radius(), n.away, n.split && n.split + 1 >= now, fine,
                                              planet ? planet->metresPerNominal() : 1.);
    const float range = forestRange(n, true);
    if (regions && planet->scatter()->bareStream) return ground_split::scatterReach(t.level, n.away, n.aside, range);
    return n.away < range;
}

float RayRenderer::LiveLand::forestRange(const Node& n, bool hold) const {
    const auto& t = n.tile;
    const float size = float(t.size());
    const float near = hold ? magnified(n) : magnified(middle(n) - eye, n.radius());
    // Whole trees, then crown sketches, then regional surveys and stands.
    if (regions) {
        const float scale = std::min(1.f, float(planet->metresPerNominal()));
        if (t.level == 1) {
            const bool overlap = blendCrowns() && n.sketched && !planet->scatter()->bareStream;
            return std::min(reach, overlap ? 300.f : 220.f) * scale * near;
        }
        const float base = t.level == 2 ? 600.f : (t.level == 3 ? 2.25f : 1.75f) * size;
        float range = base * scale * closer(n, hold) * near;
        // Use the same range for child requests and parent blending. Visit
        // keeps the resident parent until all visible children are ready.
        static const bool adaptive=qEnvironmentVariable("RAY_COVER_REFINE","1").toInt()==1;
        if (adaptive && n.coverContrast>0 && extra>0 && view().sees(middle(n)-eye,n.radius())) {
            const float pitch=float(t.size()*planet->metresPerNominal()/8.);
            range=canopy_survey::coverReach(range,pitch,n.coverContrast,view().pixel,extra,
                                            hold && n.split && n.split+1>=now,t.level);
        }
        // No need to open a whole page of individual crowns when even
        // its nearest point is in the surface band. Use vertical distance
        // to keep grazing silhouettes. Share this range with the fade.
        if (t.level == 3 && r.m_worldTree && r.m_worldTree->canopySurface && n.sketched) {
            const float down = std::sqrt(std::max(0.f, n.away*n.away-n.aside*n.aside));
            const float steep = down / std::max(1.f, n.away);
            const float vertical = .92f / std::max(1.e-7f,view().pixel);
            const float limit = std::max(900.f, vertical) * (hold && n.split && n.split+1 >= now ? 1.1f : 1.f);
            return std::min(range, limit / std::max(.01f, steep));
        }
        return range;
    }
    if (t.level == 1) return reach * near;
    return (t.level == 2 ? sketchReach : 3.25f * size) * closer(n, hold) * near;
}

// A tile that nobody asks for any more keeps its place until another needs it,
// so a glance back costs nothing.
ground_split::View RayRenderer::LiveLand::view() const {
    return {focus, soon, lens, extra, coasts, r.m_camera.filmScale / float(r.renderSize().height())};
}
float RayRenderer::LiveLand::magnified(const QVector3D& d, float radius) const { return view().magnified(d, radius); }
float RayRenderer::LiveLand::magnified(const Node& n) const {
    return lens <= 1 ? 1 : view().magnified(middle(n) - eye, n.radius(), n.split && n.split + 1 >= now);
}

// Forest in the middle of the picture shows single trees from further away. A
// tile that has them keeps them for a while, or a small turn would switch it
// back and forth.
float RayRenderer::LiveLand::closer(const Node& n, bool hold) const {
    if (focus.edge >= 1) return 1;
    const auto d = middle(n) - eye;
    const float share = (std::max(focus.at(d, n.radius()), soon.at(d, n.radius())) - focus.edge) / (1 - focus.edge);
    return (1 + extra * share) * (hold && n.split && n.split + 1 >= now ? 1.1f : 1.f);
}

// Tiles of ground that this frame asks for, and whether one is on its way.
std::pair<int, bool> RayRenderer::LiveLand::groundAsked() const {
    std::pair<int, bool> out{0, false};
    for (const auto* n : store->wanted())
        if (n->pool == TileStore::Ground) ++out.first, out.second |= !n->ready;
    return out;
}

bool RayRenderer::LiveLand::hidden(const Tile& tile, const Vec& from, Kind kind) const {
    if (kind == Forest && planet && planet->scatter() && !regions && !occupiedForest.count(keyOf(kind, tile))) return true;
    // Towers and their anvils show from much further away than mountains.
    return planet && ground_split::hidden(tile, from, kind == High ? Weather::highest : 9000,
                                          planet->referenceRadius(), planet->fromHeightMap() ? -9000 : -500);
}

void RayRenderer::LiveLand::visit(Node& n, float shadowShare) {
    n.fade = 0;
    n.sheetRange = n.crownRange = 0;
    const Vec& from = aloft(n.kind) ? eyeSky : eyeWorld;
    const auto d = narrow(Vec{from[0] - n.origin[0], from[1] - n.origin[1], from[2] - n.origin[2]});
    const auto outside = ground_split::outside(d, n.axis, n.lo, n.hi);
    n.away = outside.length();
    n.aside = std::hypot(outside[0], outside[2]);
    if (splits(n) || refineForFragments(n)) {
        Node* child[4]{};
        bool all = true;
        // Where the buffer has no room for one of the four, this one stays, and
        // the others do not take room for nothing.
        for (int i = 0; i < 4; ++i)
            if (const auto* found = store->find(keyOf(n.kind, n.tile.child(i))); found && store->barred(*found)) all &= hidden(n.tile.child(i), from, n.kind);
        for (int i = 0; i < 4 && all; ++i)
            if (!hidden(n.tile.child(i), from, n.kind)) child[i] = &want(n.kind, n.tile.child(i), &n);
        // A pending page beyond the horizon must not replace the
        // nearby landscape with a common, possibly empty ancestor.
        if (planet && !aloft(n.kind)) {
            for (auto*& c : child)
                if (c && !c->ready && ground_split::beyondHorizon(c->tile, [&](const Tile& t) {
                        return hidden(t, from, n.kind);
                    })) c = nullptr;
        }
        // The branch under a restored walker cannot split until every
        // requested sibling is ready. Prioritize that work on the CPU only.
        if (openingHome) {
            bool local;
            if (aloft(n.kind)) {
                // Follow the incident light in the cloud frame, including
                // across face boundaries. Clear tiles count as ready.
                const auto delta = middle(n) + r.cloudDrift() - eye;
                const float patch = float(openingHome->size() * planet->metresPerNominal());
                local = ground_split::castsOnLanding(delta, openingSun, n.radius(), patch);
                if (local && !all) openingSkyPending = true;
            } else local = n.tile.face == openingHome->face && n.tile.x == (openingHome->x >> n.tile.level) &&
                           n.tile.z == (openingHome->z >> n.tile.level);
            if (local) for (auto* c : child) if (c && !c->ready) {
                c->urgency.store(std::numeric_limits<float>::max(), std::memory_order_relaxed);
                if (aloft(n.kind)) openingSkyPending = true;
            }
        }
        for (auto* c : child) all &= !c || (c->ready && !(holdsTrees && n.kind == Forest && !c->tile.level));
        if (all) {
            n.split = now;
            if (n.kind == High) {
                // Both levels are resident. The camera still draws a single
                // cut. Only the maps of optical depth need the overlap.
                const float coarse = shadowShare * parametric::HighClouds::parentShadow(n.tile, n.away);
                if (coarse > 0) sheetShadows.emplace_back(&n, coarse);
                shadowShare -= coarse;
            }
            for (auto* c : child)
                if (c) visit(*c, shadowShare);
            // The closest corner selects a whole tile. Cross-fade by
            // distance to each sample instead of that corner, or a square
            // remains visible even at rest. Keep the children as the
            // only owners for shadows and picking. Mixed pages can
            // replace only the kinds actually present in the survey.
            if (n.kind == Forest && n.tile.level == 1 && regions && !n.pages.empty() &&
                !planet->scatter()->bareStream &&
                (n.sketched ? blendCrowns() : n.fieldPieces != 0)) {
                const float range = forestRange(n, false);
                if (range > 0) {
                    for (auto* c : child) if (c) {
                        if (n.fieldPieces) c->sheetRange = range;
                        if (n.sketched) c->crownRange = range;
                    }
                    n.sheetRange = range;
                    blending.push_back(&n);
                }
            }
            // Only overlap adjacent crown and stand pages. Keep one cut
            // for residency, identity and shadows. Hysteresis extends
            // residency but must never change the blend at a fixed pose.
            if (n.kind == Forest && n.tile.level == 3 && !n.pages.empty() &&
                !(regions && planet->scatter()->bareStream)) {
                // An empty survey cannot stand in for visible crowns or
                // supply a canopy where the finer survey found a gap.
                bool crowns = false;
                for (const auto* c : child) {
                    if (!c || c->split == now) return;
                    crowns |= !c->pages.empty();
                }
                if (!crowns) return;
                const auto coarse = stand_transition::coarse(n.away, forestRange(n, false));
                if (coarse) {
                    for (auto* c : child) c->fade = coarse;
                    n.fade = 255 - coarse;
                    blending.push_back(&n);
                }
            }
            return;
        }
    }
    if (n.kind == High && shadowShare > 0) sheetShadows.emplace_back(&n, shadowShare);
    shown[n.kind].push_back(&n);
    store->show(n);
}

// Keep a bounded history of footprints, not another instance cache. A
// visited L0 tile already contains its supported, budgeted and oriented
// meshes. Reuse them to make a small-only Gaussian page on a worker.
// The canopy of the visible ancestor continues to own the large meshes.
void RayRenderer::LiveLand::wantFields(std::vector<std::pair<Node*, Node*>>& fields) {
    constexpr size_t history = 128;
    // Face coordinates use at most 16 bits of each 27-bit key component.
    constexpr uint64_t fieldPage = (uint64_t(1) << 26) | (uint64_t(1) << 54); // distinct key, L1 residency class
    for (auto* n : shown[Forest]) {
        const auto& t = n->tile;
        if (t.level || n->plants.size() <= n->trees || planet->scatter()->tiles.count({t.face, t.x, t.z})) continue;
        recentFields[n->key] = {t, now};
    }
    while (recentFields.size() > history) {
        const auto oldest = std::min_element(recentFields.begin(), recentFields.end(),
            [](const auto& a, const auto& b) { return a.second.second < b.second.second; });
        recentFields.erase(oldest);
    }
    if (now == 1) return;
    // At a corner perspective can magnify projected area by sec(angle)^3.
    const float pixel = view().pixel, corner = std::hypot(1.f, focus.corner);
    const float pixelArea = pixel * pixel / (corner * corner * corner);
    int budget = 2;
    for (const auto& [key, record] : recentFields) {
        const auto& home = record.first;
        Node* parent = nullptr;
        for (int level = 0; level <= parametric::ScatterPatch::fieldLevel; ++level) {
            const Tile t{home.face, level, home.x >> level, home.z >> level};
            if (auto* found = store->find(keyOf(Forest, t)); found && store->showing(*found)) {
                parent = &node(*found);
                break;
            }
        }
        // A split leaf can also have a survey in the blending list.
        // Past the overlap it already supplies all the low cover.
        if (!parent || parent->fieldPieces ||
            (parent->sheetRange > 0 && parent->away >= parent->sheetRange)) continue;
        // Prepare before the handoff, without drawing both representations.
        const bool fine = !parent->tile.level;
        if (fine && parent->small >= 0 && parent->away < .5f * std::min(reach, 220.f) * std::min(1., planet->metresPerNominal())) continue;
        auto* page = store->find(key | fieldPage);
        if (!page) {
            auto* source = store->find(key);
            if (!budget || !source || !source->made || store->left(TileStore::Pages) < 16) continue;
            const auto& leaf = node(*source);
            if (leaf.plants.size() <= leaf.trees) continue;
            auto fresh = std::make_unique<Node>();
            fresh->kind = Forest;
            fresh->tile = {home.face, 1, home.x >> 1, home.z >> 1};
            fresh->fieldHome = home;
            fresh->height = (leaf.lo[1] + leaf.hi[1]) / 2;
            fresh->pool = TileStore::Pages;
            fresh->residency = fresh->stamp = ++stamps;
            fresh->plants.assign(leaf.plants.begin() + leaf.trees, leaf.plants.end());
            page = &store->add(key | fieldPage, std::move(fresh));
            --budget;
        }
        auto& field = node(*page);
        if (field.made) {
            const auto delta = middle(field) - eye;
            field.away = field.aside = std::max(0.f, delta.length() - field.radius());
            // Even facing the camera, the entire page contributes less
            // than a quarter pixel. Keep a little hysteresis on retreat.
            const float threshold = field.seen + 1 == now ? .18f : .25f;
            if (field.asset.fieldArea < threshold * pixelArea * field.away * field.away) continue;
        }
        store->want(field, parent);
        if (!field.ready) {
            rank(field);
            field.order = field.urgency.load(std::memory_order_relaxed);
        } else if (!field.pages.empty()) {
            // Without an instance slot this page substitutes only for
            // the fine share. Never retain a previous frame's range.
            field.sheetRange = fine ? parent->sheetRange : 0;
            fields.emplace_back(&field, fine ? parent : nullptr);
            store->show(field);
        }
    }
}

void RayRenderer::LiveLand::turnSun(const Frame& from, const Frame& to) {
    if (auto& extra = r.m_lights.directional) {
        const auto d = to.turned(extra->toward).normalized();
        extra->local.dirX = d.x(), extra->local.dirY = d.y(), extra->local.dirZ = d.z();
    }
    auto& sun = r.m_lights.sun;
    if (from.at == to.at) return;
    QVector3D toward;
    sun.getDirection(toward[0], toward[1], toward[2]);
    aimSun(sun, to.fromScene(from, toward));
}

// The scene file knows only the frame of the start.
void RayRenderer::LiveLand::cameraFromStart(const Frame::Vec* eye) {
    journey.reset();
    crossing.reset();
    cartesian = canonicalFrame;
    if (std::exchange(going, {})) emit static_cast<RayWindow*>(r.m_window)->arrived();
    if (planet) r.m_camera.onPlanet(start, frame, eye);
}
void RayRenderer::LiveLand::sunFromStart() {
    if (!planet) return;
    if (auto& sun = r.m_lights.sun; sun.ofPlanet) {
        aimSun(sun, start.turned({sun.toward[0], sun.toward[1], sun.toward[2]}));
    }
    turnSun(start, frame);
}

void RayRenderer::LiveLand::placeAuthored(const Frame& to) {
    // Always use the original local transforms, even after a long trip.
    for (size_t i = 0; i < authored.size(); ++i)
        r.m_meshInstances[i].xform = to.placed(placement, authored[i]);
}

// Everything goes to its place in the new frame, and the sun reads differently
// there. The camera knows its place on the planet. Nothing in the picture moves.
void RayRenderer::LiveLand::move(VkCommandBuffer cmd, const Frame& to) {
    const Frame from = frame;
    frame = to;
    QElapsedTimer timer;
    timer.start();
    eye = to.toScene(eyeWorld);
    r.m_camera.follow(to);
    if (r.m_walker) r.m_walker->shift({eye.x() - r.m_gaitAway.x(), eye.y() - r.m_gaitAway.y(), eye.z() - r.m_gaitAway.z()});
    r.walkFromHere();
    for (int k : {0, 1}) r.m_prevCam[k] = to.toScene(from.toWorld(r.m_prevCam[k]));
    r.m_prevCam[2] = to.fromScene(from, r.m_prevCam[2]);
    turnSun(from, to);
    mappedSun = to.fromScene(from, mappedSun);
    cloudSun = to.fromScene(from, cloudSun);
    r.uploadLights(cmd);
    if (store || gaussianAnchor) {
        // Things of the scene itself stay in the world.
        const auto at = to.toScene(start.at);
        const auto turn = turnTo(wide(to.fromScene(start, {1, 0, 0})), wide(to.fromScene(start, {0, 1, 0})), wide(to.fromScene(start, {0, 0, 1})));
        const uint32_t first = gaussianAnchor.value_or(0), count = gaussianAnchor ? 1 : firstGround;
        for (uint32_t i = std::max(first, others); i < first + count; ++i)
            r.m_meshInstances[i].xform = {at.x(), at.y(), at.z(), 1, turn};
        placeAuthored(to);
        r.moveInstances(cmd, first, count);
    }
    if (store) {
        for (auto* t : store->of(TileStore::Ground)) {
            if (!t) continue;
            const auto& n = node(*t);
            const auto transform = placed(n, frame);
            r.m_meshInstances[groundBase(n)].xform = transform;
            if (const auto* batch = fragmentsOn(n))
                for (const auto& group : batch->groups) r.m_meshInstances[group.instance].xform = transform;
        }
        r.moveInstances(cmd, firstGround, groundSlots + fragmentGroups);
        moveSky(cmd);
        for (auto* t : store->of(TileStore::Trees))
            if (t && t->used + 2 >= now) plantAll(cmd, node(*t));
            else if (t) node(*t).stale = true; // planted again when it shows
    }
    r.m_worldTree->sunStale = true;
    r.m_frameMoved = true;
    r.m_treeDirty = true;
    changed = true;
    if (qEnvironmentVariableIsSet("RAY_LOG_LAND")) printf("land frame moved in %.1f ms to %.0f %.0f %.0f\n", timer.nsecsElapsed() * 1e-6, to.at[0], to.at[1], to.at[2]);
}

bool RayRenderer::LiveLand::movable() const {
    return planet && others == authored.size() && !r.m_csgScene.rootCount() && !r.m_lights.pointLightCount() && !r.m_lights.spotLightCount() && !r.m_floor.enabled;
}

RayRenderer::LiveLand::Vec RayRenderer::LiveLand::camera() const {
    return planet ? r.m_camera.world() : frame.toWorld(r.m_camera.position());
}

std::optional<Place> RayRenderer::LiveLand::place() const {
    if (!planet) return {};
    return Place::of(body, camera(), r.m_camera.worldForward(), r.m_camera.worldUp(), frame.radius);
}

std::optional<Spot> RayRenderer::LiveLand::spot() const {
    const auto here = place();
    if (!here) return {};
    return Spot{here->latitude, here->longitude, here->height, here->height - planet->surface(unit(camera()), 2)};
}

float RayRenderer::LiveLand::lensContact() const {
    if (!planet || !store) return 0;
    const auto world = camera();
    const double radius = std::sqrt(dot(world, world)), height = radius - planet->referenceRadius();
    if (!(radius > 0)) return 0;
    if ((sea || !lakes.empty()) && lens_contact::immersed(*planet, packet, bool(sea), unit(world), height)) return 1;
    if (!weather || height < 0 || height > Weather::highest) return 0;

    // Use the resident weather geometry, before screen-dependent merging.
    // Undo the same bulk drift, sky rotation and instance transforms as
    // the display. Ignore individual shader puffs' rolling and breathing.
    const QVector3D here = r.m_camera.position() - r.cloudDrift();
    const auto local = [&](const parametric::Transform& transform) {
        float m[12];
        transform.localFromWorld(m);
        return placeIn(m, here);
    };
    const uint32_t drops = r.suspensionRow("drops");
    double beta = 0;
    // visit() computes distance to each padded box in the drifting sky.
    // Skip coarse coverage proxies. Only the nearby sheets and storms
    // (at most HighClouds::mostPuffs each) carry local weather detail.
    for (const auto* n : shown[High]) {
        if (n->away > 0 || n->tile.level > parametric::HighClouds::finest || n->splats.levels.empty()) continue;
        const auto at = local(placed(*n, sky));
        const auto& fine = n->splats.levels.front();
        for (uint32_t i = fine.first; i < fine.first + fine.count; ++i) {
            const auto& p = n->splats.splats[i];
            if (p.material != suspended + drops && p.material != suspended + heap + drops) continue;
            beta += lens_contact::extinction(at, p.at, p.shape, .5 * p.area); // undo pieceOf
        }
    }
    if (heaps == drops)
        for (const auto* n : shown[Sky]) {
            if (n->away > 0 || n->tile.level != Weather::cloudLevel) continue;
            for (const auto& c : n->plants) {
                if (!(c.scale > 0)) continue;
                const auto at = local(placed(*n, c, sky));
                const auto& model = Weather::models()[c.model];
                if (at.lengthSquared() > 4 * (model.wide * model.wide + model.tall * model.tall)) continue;
                // The instance multiplies optical area by scale^2 and volume by scale^3.
                for (const auto& p : model.puffs)
                    beta += lens_contact::extinction(at, p.at, p.shape, p.area) / c.scale;
            }
        }
    // Display gain: attenuation over a reference 100 m at the local
    // droplet concentration. The weather models supply no rain flux.
    return float(-std::expm1(-100 * beta));
}

bool RayRenderer::LiveLand::go(const Place& target, std::string* remark, bool ease, bool surface) {
    auto to = target;
    const auto no = [&](const char* reason) {
        if (remark) *remark = reason;
        return false;
    };
    if (!planet) return no("This scene has no planet.");
    if (canonicalFrame) return no("This frame has no geographic addresses. Use a Cartesian pose.");
    if (to.body != body) return no("This planet is not the one in the address.");
    if (surface) {
        if (!r.m_ground) return no("This view has no ground to land on.");
        const auto up = unit(to.world(frame.radius));
        const auto water = planet->water(up, 2, false);
        const bool frozen = planet->frozenSea() && water.level == planet->seaLevel();
        const double base = water.wet() ? water.level : planet->height(up, 2);
        const double top = current_packet::surface(conditions.get(), frame.radius, up, base);
        to.height = std::max(top + 2., base + (water.wet() && !frozen ? 30. : 2.));
    }
    const Vec at = to.world(frame.radius);
    if (!movable() && (!start.withinColumn(at) || (ease && !start.withinColumn(camera()))))
        return no("Fixed local geometry permits flight within 50 km sideways and up to one planet radius above the origin.");
    const double ground = planet->height(unit(at), 2), deep = std::max(ground, planet->seaLevel()) - to.height;
    if (remark && deep > .05 && ground < planet->seaLevel()) *remark = "This address is " + Spot::length(deep) + " below the surface of the sea, so the view is from under it.";
    else if (remark && deep > .05) *remark = "This address is " + Spot::length(deep) + " below the ground, so the view is from inside the hill.";
    if (crossing) r.cancelJourney();
    cartesian = false;
    if (ease) {
        if (std::exchange(going, {})) emit static_cast<RayWindow*>(r.m_window)->arrived();
        r.m_walkWaits.reset();
        r.m_waitToHover = false;
        journey.emplace(*place(), to, frame.radius, r.m_camera.filmScale);
        approachHome.reset();
        if (surface && regions) approachHome = Planet::under(at, 0);
    } else {
        journey.reset();
        going = to;
    }
    return true;
}

void RayRenderer::LiveLand::begin(CartesianFlight flight) {
    if (std::exchange(going, {})) emit static_cast<RayWindow*>(r.m_window)->arrived();
    cartesian = true;
    crossing = flight;
    if (!flight.seconds) fly(0);
}

void RayRenderer::LiveLand::fly(double seconds) {
    if (crossing) {
        const auto pose = crossing->advance(seconds);
        pose.apply(r.m_camera);
        r.m_render.focalLength = float(pose.focalMm);
        r.markCameraMotion();
        if (crossing->progress() >= 1) r.cancelJourney();
        else r.m_window->requestUpdate();
        return;
    }
    auto p = journey->advance(seconds);
    const bool landed = journey->progress() >= 1;
    if (!landed && r.m_ground && p.height < 15000) {
        const auto up = unit(p.world(frame.radius));
        const auto water = planet->water(up, 2, false);
        const double base = water.wet() ? water.level : planet->height(up, 2);
        p.height = std::max(p.height, current_packet::surface(conditions.get(), frame.radius, up, base) + 1.8);
    }
    // Normal movement keeps the tile cache alive. The jump path resets the
    // frame and its shadow maps and belongs only to an instant relocation.
    r.m_camera.stand(frame, p.world(frame.radius), p.forward(), p.right());
    r.markCameraMotion();
    if (landed) r.cancelJourney();
    else r.m_window->requestUpdate();
}

// The maps of light still show the old place, so they count for nothing until
// new ones arrive.
void RayRenderer::LiveLand::relocate(VkCommandBuffer cmd, const Vec& at) {
    const double shift = std::hypot(eyeWorld[0]-at[0],eyeWorld[1]-at[1],eyeWorld[2]-at[2]);
    eyeWorld = at;
    r.jumped();
    if (movable()) {
        // A local pose restore can reuse the visible shadow maps at the
        // new animation phase, just as a small move can. Clearing them
        // lets sunlight through dense cloud until the next upload.
        if (r.m_restore && weather && mappedAt && cloudMapAt && !dropMaps &&
            shift < .1 && r.cloudDrift().length() < 1500.f) {
            eye = frame.toScene(eyeWorld);
            return;
        }
        const auto destination = Frame::above(eyeWorld, planet->referenceRadius());
        // A snap invalidates the previous shadow maps. Anchor the drifting
        // sky before move() places clouds and update() ranks their tiles.
        // Otherwise the first map samples weather around the departure.
        if (weather) {
            skyTime = r.m_windTime;
            sky = destination.blown(windAxis, windTurn * skyTime);
        }
        move(cmd, destination);
        r.m_frameMoved = false;
        const float none = 0, far[4] = {1e9f, 1e9f, 1, 0};
        updateStorage(r.m_devFuncs, cmd, r.m_worldTree->shade, 4, &none, 12);
        updateStorage(r.m_devFuncs, cmd, r.m_worldTree->shade, 4, &none, 44);
        updateStorage(r.m_devFuncs, cmd, r.m_worldTree->canopy, 4, &none, r.m_worldTree->hillStart + 12);
        updateStorage(r.m_devFuncs, cmd, r.m_worldTree->canopy, 12, far, 0);
        updateStorage(r.m_devFuncs, cmd, r.m_worldTree->canopy, 12, far, 16);
        updateStorage(r.m_devFuncs, cmd, r.m_worldTree->canopy, 4, &none, r.m_worldTree->nearStart + 8);
        dropMaps = !maps.empty(), dropNear = !nearWork.empty();
        r.m_worldTree->reflectionReach = 0;
        mappedCover = mappedWide = 0;
        cloudReach = 0, mappedAt = cloudMapAt = 0; // which asks for maps at once
    }
}

void RayRenderer::LiveLand::arrive(VkCommandBuffer cmd) {
    const Place to = *std::exchange(going, {});
    const Vec destination = to.world(frame.radius);
    // A cut from night to day can carry many stops of dark adaptation
    // into the first daylight frames. Start from the requested compensation
    // only when the primary disc crosses the local horizon completely.
    // Eased flights, frame rebases and restored views do not pass through here.
    const auto& sun = r.m_lights.sun;
    if (r.m_eyeAdapts && sun.intensity >= .001f && r.m_worldTree) {
        QVector3D toward;
        sun.getDirection(toward[0], toward[1], toward[2]);
        const auto elevationSine = [&](const Vec& at) {
            return QVector3D::dotProduct(frame.turned(unit(at)), toward);
        };
        const float limb = std::sin(sun.angularRadius * float(M_PI / 180));
        if (elevationSine(camera()) < -limb && elevationSine(destination) > limb) {
            const float gain = std::exp2(r.m_exposure);
            updateStorage(r.m_devFuncs, cmd, r.m_worldTree->canopy, sizeof(gain), &gain, WorldTree::eyeGainOffset);
        }
    }
    relocate(cmd, destination);
    r.m_camera.stand(frame, eyeWorld, to.forward(), to.right());
    r.m_walkWaits.reset();
    r.m_waitToHover = false;
    r.walkFromHere();
    if (r.m_walking) r.startWalker();
    r.markCameraMotion();
    emit static_cast<RayWindow*>(r.m_window)->arrived();
}

// Clouds go to where the wind has taken them, and with them all else that has
// an anchor.
void RayRenderer::LiveLand::moveSky(VkCommandBuffer cmd) {
    for (auto* t : store->of(TileStore::Pages))
        if (t) {
            auto& n = node(*t);
            r.m_meshInstances[anchor(n)].xform = placed(n, frameOf(n));
            n.asset.center = frameOf(n).toScene(n.origin) + frameOf(n).turned(wide(n.own));
        }
    r.moveInstances(cmd, firstAnchor, anchors);
    for (auto* t : store->of(TileStore::Clouds))
        if (t) placeClouds(cmd, node(*t));
    if (!weather) return;
    r.m_windFrom = skyTime;
    const auto blow = frame.turned(cross(windAxis, frame.at)); // meters for each radian
    r.m_wind = {float(blow.x() * windTurn), float(blow.z() * windTurn)};
}

void RayRenderer::LiveLand::update(VkCommandBuffer cmd, QVector3D at, bool restoringWalk) {
    changed = replanted = late = false;
    r.m_frameLog.step("queue");
    if (going) {
        arrive(cmd);
        at = r.m_camera.position();
    }
    eye = at;
    focus = r.focus();
    // In a steady turn the trail is .15 seconds behind, and tiles need about
    // twice that to get ready.
    trail = sinceFrame.isValid() ? trail + std::min(1.f, sinceFrame.nsecsElapsed() * 1e-9f / .15f) * (focus.forward - trail) : focus.forward;
    sinceFrame.start();
    soon = focus.leading(trail, 2);
    // The distances here suit 1200 lines through a lens of 30 mm.
    lens = std::max(1.f, r.renderSize().height() / r.m_camera.filmScale / 1500);
    eyeWorld = camera();
    eyeSky = sky.toWorld(eye - r.cloudDrift());
    ++now;
    const bool first = now == 1;
    if (!store) {
        // Normally the move waits for the new maps. No maps are needed here.
        const Frame to = frameForEye(!first && r.m_bakeViews > 1);
        if (to.at != frame.at) move(cmd, to);
        changed |= first;
        replanted = changed;
        return;
    }
    // Rays meet the ground and whole trees, but no Gaussians.
    std::vector<uint64_t> before[kinds][2], after[2];
    const auto list = [&](int k, std::vector<uint64_t>* to) {
        for (auto* n : shown[k]) {
            to[k == Forest && n->tile.level].push_back(n->stamp);
            // Groups can cross a pixel threshold while terrain stays put.
            // Include active instances in the same change test as the tile.
            if (k == Ground && !fragmentTiles.empty())
                if (const auto* batch = fragmentsOn(*n))
                    for (const auto& group : batch->groups)
                        if (group.wanted) to[0].push_back((uint64_t(1) << 63) | group.instance);
        }
    };
    for (int k = 0; k < kinds; ++k) list(k, before[k]);
    if (!fragmentTiles.empty()) chooseFragments();
    // Qt has waited for the last frame that had the place of this one.
    store->begin(now, now - std::min<uint64_t>(now, uint64_t(r.m_window->concurrentFrameCount())));
    store->pin(!maps.empty() || !nearWork.empty()); // which read tiles
    if (regions) {
        const auto home = Planet::under(eyeWorld,0);
        if (restoringWalk) {
            openingHome = home;
            r.m_lights.sun.getDirection(openingSun[0], openingSun[1], openingSun[2]);
            openingSun.normalize();
        } else openingHome.reset();
        if (recoverRegion.valid() && recoverRegion.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
            recoverRegion = {};
        // A warm render leaf can outlive its inspection data. Restore one
        // page on demand, at most once per uninterrupted miss at this home.
        const int detail = planet->scatter()->detailSpan;
        const bool cached = regions->focus(home,eyeWorld,detail);
        if (recoveryHome && (!(*recoveryHome == home) || (cached && planet->surfaceRegion(home))))
            recoveryHome.reset();
        if (!cached && !recoveryHome && !recoverRegion.valid() && (!pending || now % 16 == 0) && planet->streamed(home)) {
            const auto* tile = store->find(keyOf(Forest,home));
            if (tile && tile->ready) {
                recoveryHome = home;
                recoverRegion = std::async(std::launch::async,[this,home]{ planet->surfaceRegion(home,true); });
            }
        }
        if (detail && !recoverRegion.valid())
            if (auto target=regions->nextDetail())
                recoverRegion=std::async(std::launch::async,[this,t=*target]{ regions->refine(*planet,t); });
        // A moving detail window changes the contents of an L0 leaf,
        // never its bed or slot sizes. Keep the current cut until the
        // replacement is complete. Retiring even one sibling here would
        // put the camera inside the entire parent's survey sheet.
        std::unique_ptr<Node> fresh;
        if (refreshedLeaf.valid() && refreshedLeaf.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
            fresh = refreshedLeaf.get();
        for (int k : {Ground, Forest})
            for (auto* n : shown[k]) {
                if (!n->missingLeaf && !(detail && k == Forest && !n->tile.level && !n->sourceDigest.empty())) continue;
                const auto page = planet->surfaceRegion(n->tile);
                if (!page || (!n->missingLeaf && n->sourceDigest == page->digest)) continue;
                if (k != Forest || n->tile.level || !detail) {
                    retiredRegions += store->retire(n->key, true);
                    continue;
                }
                // An intervening refinement or eviction can supersede this
                // result. Publish only the snapshot still requested here.
                if (fresh && fresh->residency == n->residency && !fresh->missingLeaf &&
                    fresh->sourceDigest == page->digest && store->reweigh(*n, fresh->bytes)) {
                    n->plants.swap(fresh->plants);
                    n->sourceDigest.swap(fresh->sourceDigest);
                    n->trees = fresh->trees;
                    n->missingLeaf = false;
                    n->stale = true; // plantAll after grass allocation, as for a rebase
                    r.m_frameLog.count("leaf-updated", 1);
                } else if (!refreshedLeaf.valid()) {
                    // Never capture a pointer into the store. A turn may
                    // release this leaf before the worker returns.
                    refreshedLeaf = std::async(std::launch::async, [this, t=n->tile, id=n->residency] {
                        auto next = std::make_unique<Node>();
                        next->kind = Forest;
                        next->pool = TileStore::Trees;
                        next->tile = t;
                        next->residency = id;
                        make(*next);
                        weigh(*next);
                        return next;
                    });
                }
            }
    }
    // Bound detailed surface retention even on a host with abundant RAM.
    // Allow turns and short backtracking to reuse fully built leaves.
    if (regions && now % 32 == 0) {
        std::vector<uint64_t> cold;
        store->each([&](TileStore::Tile& t) {
            const auto& n = node(t);
            if (n.kind != Forest || n.tile.level || !n.made || n.used + 120 > now) return;
            const double far = 12 * n.tile.size() * planet->metresPerNominal();
            const Vec d{eyeWorld[0]-n.origin[0], eyeWorld[1]-n.origin[1], eyeWorld[2]-n.origin[2]};
            if (dot(d,d) > far*far) cold.push_back(t.key);
        });
        for (auto key : cold) retiredRegions += store->retire(key);
    }
    QElapsedTimer begun;
    begun.start();
    const bool picture = first && r.m_capturePending;
    if (picture) coasts = 0;
    static const int early = qEnvironmentVariableIsSet("RAY_LAND_WAIT") ? qEnvironmentVariableIntValue("RAY_LAND_WAIT") : 600;
    std::vector<std::pair<Node*, Node*>> fields;
    int placedNow = 0;
    static const auto treesLate = uint64_t(std::max(0, qEnvironmentVariableIntValue("RAY_TREES_LATE")));
    if (pending || first) othersCame = now;
    holdsTrees = treesLate && (first || (holdsTrees && now < othersCame + treesLate));
    for (;;) {
        r.m_frameLog.step("place");
        // Bring what the threads made to the GPU, coarse tiles first.
        QElapsedTimer spent;
        spent.start();
        store->send([&](TileStore::Tile& t) { place(cmd, node(t)), ++placedNow; }, [&] { return !first && spent.nsecsElapsed() > (now < 300 ? 8000000 : 3000000); }); // more while the first view fills in
        r.m_frameLog.step("choose");
        store->walk();
        blending.clear();
        sheetShadows.clear();
        fragmentSplits = 0;
        openingSkyPending = false;
        for (int k = 0; k < (high ? kinds : weather ? High : Sky); ++k) {
            shown[k].clear();
            if (k == Forest && !vegetated()) continue;
            for (int face = 0; face < (planet ? 6 : 1); ++face) {
                const Tile whole{face, (planet ? Planet::levels : Land::levels) - 1, 0, 0};
                if (hidden(whole, aloft(Kind(k)) ? eyeSky : eyeWorld, Kind(k))) continue;
                Node& root = want(Kind(k), whole);
                if (root.ready) visit(root);
                else if (openingHome && aloft(Kind(k))) openingSkyPending = true;
            }
        }
        if (regions && !planet->scatter()->bareStream) wantFields(fields);
        // The last 6% of a flight settles the look direction in place.
        // Give the destination up to two seconds of CPU priority before
        // the stop. Visible tiles retain their ordinary upload order.
        if (!first && journey && approachHome && journey->progress() >= .82) {
            for (Kind kind : {Ground, Forest}) {
                if (kind == Forest && !vegetated()) continue;
                auto& root = want(kind, Tile{approachHome->face, Planet::levels - 1, 0, 0});
                ground_split::approach(root, *approachHome, [&](const Tile& t) {
                    const auto* found = store->find(keyOf(kind, t));
                    return found && store->barred(*found);
                }, [&](const Tile& t, const Node* parent) -> Node& {
                    auto& child = want(kind, t, parent);
                    if (!child.ready) child.urgency.store(std::numeric_limits<float>::max(), std::memory_order_relaxed);
                    return child;
                });
            }
        }
        store->ask();
        // Everything is there before the first picture.
        pending = 0;
        for (const auto* n : store->wanted()) pending += !n->ready && !store->barred(*n);
        static const bool report = qEnvironmentVariableIsSet("RAY_LOG_LAND");
        if (report) {
            int tiles[kinds][Planet::levels]{}, wait[kinds][Planet::levels]{}, given = 0;
            for (auto& s : shown) for (auto* n : s) ++tiles[n->kind][n->tile.level];
            store->each([&](TileStore::Tile& t) { wait[node(t).kind][node(t).tile.level] += !t.ready, given += store->barred(t); });
            printf("land frame %llu reach %.0f extra %.2f coasts %.2f left: ground %lld trees %lld clouds %lld pages %lld, %zu tiles hold %.2f of %.2f GB, %d refused\n", (unsigned long long)now, reach, extra, coasts,
                   (long long)store->left(TileStore::Ground), (long long)store->left(TileStore::Trees), (long long)store->left(TileStore::Clouds), (long long)store->left(TileStore::Pages),
                   store->count(), double(store->held()) * 1e-9, double(store->budget()) * 1e-9, given);
            for (int k = 0; k < kinds; ++k, printf("\n")) for (int l = 0; l < (planet ? Planet::levels : Land::levels); ++l) printf(" %d+%d", tiles[k][l], wait[k][l]);
        }
        // A picture first gets all of its ground, also when the buffer for
        // Gaussians is full. Neither a slot nor pages come free within a frame,
        // so a tile that finds none now will not find one later. Ground takes
        // no pages, and coasts depend on nothing else than ground.
        const auto [asked, waits] = groundAsked();
        if (picture && !waits) {
            const float more = ground_split::firstShare(coasts, asked);
            if (more > coasts) { coasts = more; continue; }
        }
        const bool bare = store->left(TileStore::Ground) < 0, tight = bare || lacking() || store->left(TileStore::Pages) < 0;
        if (!first || !pending || (tight && (!picture || !waits || bare))) break;
        // A window shows coarse land early and refines it. A picture for a
        // file waits for all of it.
        if (!r.m_capturePending && begun.elapsed() > early && !shown[Ground].empty()) break;
        r.m_frameLog.step("wait");
        store->wait();
    }
    if (first && qEnvironmentVariableIsSet("RAY_LOG_LAND")) printf("land first tiles %lld ms\n", begun.elapsed());
    r.m_frameLog.step("list"); // comes again below, and both count together
    if (vegetated()) {
        wantGrass();
        store->askGrass([&](TileStore::Tile& t) {
            if (t.small >= 0) plantSmall(cmd, node(t));
            node(t).stamp = ++stamps;
        });
        // A fine tile can also be waiting for a grass slot. Decide only
        // after those slots are assigned so we never draw both forms.
        for (const auto& [field, leaf] : fields)
            if (!leaf || leaf->small < 0) shown[Forest].push_back(field);
        for (auto* n : shown[Forest])
            if (n->stale) plantAll(cmd, *n);
    }
    // When there is too much of everything, the focus gives way first. If the
    // Gaussians still do not fit, some tiles stay coarse. If places for whole
    // trees run out, fewer of them show, though some always do. The way back is
    // slow, or tiles would come and go.
    // Coasts give way before all that, since they take the most slots of ground
    // and nothing else can.
    r.m_frameLog.step("room");
    const auto [asked, waits] = groundAsked();
    coasts = ground_split::coastShare(coasts, asked, waits);
    const bool full = lacking();
    const int way = std::min(store->balance(extra <= 0), full ? -1 : 1);
    extra = way > 0 ? std::min(1.f, extra + .002f) : way < 0 ? std::max(0.f, extra - .05f) : extra;
    if (vegetated()) {
        const bool fits = (!full || extra > 0) && store->left(TileStore::Trees) > treeSlots / 16;
        static const float most = qEnvironmentVariableIsSet("RAY_TREE_REACH") ? qEnvironmentVariable("RAY_TREE_REACH").toFloat() : treeReach;
        reach = fits ? std::min(most, reach * 1.02f) : std::max(200.f, reach * .97f);
    }
    if (planet) {
        list(Ground,after);
        if (first || after[0] != before[Ground][0]) stitch(cmd);
    }
    const auto grounds = rebuilt.size();
    rebuild(cmd);
    r.m_frameLog.step("list");
    changed |= first, replanted |= first;
    // Rays find the shadows up to 280 m away. Whatever turns up closer than
    // that did not come from walking there.
    for (int k : {Ground, Forest})
        for (auto* n : shown[k]) {
            late |= !first && !n->tile.level && n->away < 250 && n->seen + 1 < now;
            n->seen = now;
        }
    if (late && qEnvironmentVariableIsSet("RAY_LOG_LAND")) printf("land tiles came late\n");
    for (int k = 0; k < kinds; ++k) {
        for (auto& a : after) a.clear();
        list(k, after);
        replanted |= after[0] != before[k][0];
        changed |= replanted || after[1] != before[k][1];
    }
    r.m_frameLog.step("maps");
    refreshMaps(cmd, first);
    refreshNear(cmd);
    if (r.m_frameLog) {
        if (regions && !planet->scatter()->bareStream) {
            size_t cells=0, sheets=0;
            for (const auto* page : shown[Forest]) if (page->fieldPieces && !page->fieldHome) {
                ++sheets;
                cells+=page->fieldPieces;
            }
            r.m_frameLog.count("cover-pages", sheets);
            r.m_frameLog.count("cover-pieces", cells);
        }
        r.m_frameLog.count("placed", placedNow);
        r.m_frameLog.count("grounds", (long long)grounds);
        r.m_frameLog.count("waits", pending);
        r.m_frameLog.count("busy", store->working());
        r.m_frameLog.count("drawing", !maps.empty() || !nearWork.empty()); // maps, on threads of their own
        r.m_frameLog.count("mapped", mapsPublished());
        if (shadeTrace) {
            const auto* page = tracedPage();
            r.m_frameLog.count("shade-visible", page ? page->tile.level : -1);
        }
        if (shadeTrace && mapsPublished()) {
            // Report the inputs of the installed map, even if the source
            // page has since split, merged or left the visible hierarchy.
            r.m_frameLog.count("shade-lag", now - shadeTrace->submitted);
            r.m_frameLog.count("shade-level", shadeTrace->level);
            r.m_frameLog.count("shade-local", shadeTrace->local);
            r.m_frameLog.count("shade-wide", shadeTrace->wide);
        }
        if (openingHome && weather) r.m_frameLog.count("walk-sky", openingSkyReady ? 2 : openingSkyPending ? 0 : 1);
        r.m_frameLog.count("replanted", replanted);
        r.m_frameLog.count("moved", r.m_frameMoved);
    }
    if (first && qEnvironmentVariableIsSet("RAY_LOG_LAND")) printf("land first frame %lld ms\n", begun.elapsed());
}

// ---- The GPU

// Whether a kind of tile has more in view than it has slots.
bool RayRenderer::LiveLand::lacking() const { return store->left(TileStore::Ground) < 0 || store->left(TileStore::Trees) < 0 || store->left(TileStore::Clouds) < 0; }

const RayRenderer::LiveLand::Node* RayRenderer::LiveLand::tracedPage() const {
    const auto tile = shadeTrace->home;
    for (int level = 0; level < Planet::levels; ++level) {
        const Tile parent{tile.face, level, tile.x >> level, tile.z >> level};
        if (auto* found = store->find(keyOf(Forest, parent)); found && store->showing(*found)) return &node(*found);
    }
    return nullptr;
}

// A page can be resident before the siblings needed to replace its
// coarse parent are ready. Test the actual draw set, including empty pages.
bool RayRenderer::LiveLand::showingHome() const {
    if (weather && !openingSkyReady) return false;
    const auto home = keyOf(Forest, Planet::under(eyeWorld, 0));
    for (const auto* n : shown[Forest])
        if (n->key == home)
            return !n->missingLeaf && (n->plants.size() <= n->trees || n->small >= 0);
    return false;
}

// Grass and ferns only show close by.
void RayRenderer::LiveLand::wantGrass() {
    if (regions) {
        // Request only the winners. By default residency keeps every
        // requested slot, even when a closer leaf has just become ready.
        const auto home = keyOf(Forest, Planet::under(eyeWorld, 0));
        const float margin = float(.08 * Tile{}.size() * planet->metresPerNominal());
        std::vector<std::pair<float, Node*>> candidates;
        for (auto* n : shown[Forest]) {
            if (n->tile.level || n->plants.size() <= n->trees) continue;
            const float distance = n->away - (n->small >= 0 ? margin : 0.f);
            candidates.emplace_back(n->key == home ? -2 * margin : distance, n);
        }
        std::sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) {
            return a.first == b.first ? a.second->key < b.second->key : a.first < b.first;
        });
        const size_t slotCount = smallCapacity / smallEach;
        for (size_t i = 0; i < candidates.size(); ++i) {
            auto& n = *candidates[i].second;
            if (i < slotCount) store->wantGrass(n, float(slotCount - i));
            else if (n.small >= 0) store->mow(n), n.stamp = ++stamps;
        }
        return;
    }
    float turn = 1e6f; // they get their slots in the order of the walk, so the same view has the same ones
    for (auto* n : shown[Forest]) {
        --turn;
        if (n->tile.level || n->plants.size() <= n->trees) continue;
        // Layered scatter also has filtered cover in the parent forest
        // tile. Keep its fine placements until that tile takes over.
        if (smallEach > Land::mostSmall || n->away < smallReach * magnified(*n) + (n->small < 0 ? 0 : 60)) store->wantGrass(*n, trade > 0 ? 1 / (1 + n->away) : turn);
        else if (n->small >= 0) store->mow(*n), n->stamp = ++stamps;
    }
}

// Deform the shared local meshes once, before building either acceleration
// structures or Gaussian levels. Both representations then share the same
// root, normals, silhouette and shadow geometry, including after a rebase.
void RayRenderer::LiveLand::prepareBlades() {
    const double speed = std::hypot(seaWind[0], seaWind[1]);
    if (!(speed > 0)) return;
    Vec x = start.axis[0], z = start.axis[2];
    if (anchoredWaves()) {
        const place_math::Axes axes(shoreline->anchor);
        x = axes.east;
        for (int j = 0; j < 3; ++j) z[j] = -axes.north[j];
    }
    for (int j = 0; j < 3; ++j) standWind[j] = (x[j] * seaWind[0] + z[j] * seaWind[1]) / speed;
    // Illustrative steady deflection, limited to half the blade height.
    tipLean = float(.5 * speed * speed / (36. + speed * speed));
    for (size_t i = 0; i < models.size(); ++i) {
        if (!flexible[i]) continue;
        auto& bounds = r.m_meshBounds[models[i]];
        const auto& range = r.m_meshRanges[models[i]];
        if (bounds.maxY <= 0) continue;
        const float bend = tipLean / bounds.maxY;
        for (uint32_t k = 0; k < range.vertCount; ++k) {
            auto& v = r.m_meshVertices[range.vertBase + k];
            if (v.py <= 0) continue;
            v.px += bend * v.py * v.py;
            bounds.maxX = std::max(bounds.maxX, v.px);
            const auto normal = QVector3D(v.nx, v.ny - 2 * bend * v.py * v.nx, v.nz).normalized();
            v.nx = normal.x(), v.ny = normal.y(), v.nz = normal.z();
        }
    }
}

void RayRenderer::LiveLand::plantSmall(VkCommandBuffer cmd, Node& n) { plant(cmd, smallBase(n), n, n.trees, std::min(uint32_t(n.plants.size()) - n.trees, smallEach)); }
void RayRenderer::LiveLand::plantAll(VkCommandBuffer cmd, Node& n) {
    plant(cmd, treeBase(n), n, 0, n.trees);
    if (n.small >= 0) plantSmall(cmd, n);
    n.stamp = ++stamps, n.stale = false;
}

// The tile has got its slot or its pages.
void RayRenderer::LiveLand::place(VkCommandBuffer cmd, Node& n) {
    if (!n.needs) return;
    n.stamp = ++stamps; // also a tile that was here before may stand elsewhere in the scene now
    if (n.pool == TileStore::Clouds) return placeClouds(cmd, n);
    if (n.pool == TileStore::Trees) return plantAll(cmd, n);
    if (n.pool == TileStore::Pages) {
        fill(n);
        n.asset.center = frameOf(n).toScene(n.origin) + frameOf(n).turned(wide(n.own));
        r.m_meshInstances[anchor(n)].xform = placed(n, frameOf(n));
        r.m_meshInstances[anchor(n)].tile = n.bits();
        return r.moveInstances(cmd, anchor(n), 1);
    }
    const auto& range = r.m_meshRanges[firstMesh + n.slot];
    n.rim.reset();
    for (int i = 0; i < int(n.vertices.size()); ++i)
        vertexMap[range.vertBase + ground_seam::packed(i)] = n.vertices[i];
    auto* index = indexMap + size_t(n.slot) * trisEach * 3;
    for (uint32_t i = 0; i < trisEach; ++i) {
        auto t = r.m_meshTriangles[range.triBase + i];
        if (i / 2 < n.turned.size() && n.turned[i / 2]) {
            const uint32_t a = t.v0;
            if (i & 1) t.v0 = a + 1, t.v1 = a + side + 1, t.v2 = a + side;
            else t.v2 = a + side;
        }
        for (auto* v : {&t.v0, &t.v1, &t.v2}) {
            const auto local = uint32_t(ground_seam::packed(*v - range.vertBase));
            *index++ = local;
            *v = range.vertBase + local;
        }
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
    rec.xform = placed(n, frame);
    rec.tile = n.bits();
    r.moveInstances(cmd, groundBase(n), 1);
    if (const auto* batch = fragmentsOn(n)) {
        for (const auto& group : batch->groups) r.m_meshInstances[group.instance].xform = rec.xform;
        r.moveInstances(cmd, batch->groups.front().instance, uint32_t(batch->groups.size()));
    }
    rebuilt.push_back(&n);
}

void RayRenderer::LiveLand::placeClouds(VkCommandBuffer cmd, Node& n) {
    n.middles.clear();
    for (size_t i = 0; i < n.plants.size(); ++i) {
        const auto at = placed(n, n.plants[i], sky);
        r.m_meshInstances[skyBase(n) + i].xform = at;
        float m[12];
        at.worldFromLocal(m);
        const auto c = cloudMiddles[n.plants[i].model];
        QVector3D middle;
        for (int k = 0; k < 3; ++k) middle[k] = m[4 * k] * c.x() + m[4 * k + 1] * c.y() + m[4 * k + 2] * c.z() + m[4 * k + 3];
        n.middles.push_back(middle);
    }
    r.moveInstances(cmd, skyBase(n), uint32_t(n.plants.size()));
}

void RayRenderer::LiveLand::plant(VkCommandBuffer cmd, uint32_t base, const Node& n, uint32_t from, uint32_t count) {
    for (uint32_t i = 0; i < count; ++i) {
        auto& rec = r.m_meshInstances[base + i];
        const auto& p = n.plants[from + i];
        rec.meshId = models[p.model];
        // A slot can change models on reuse. Rigid, trunkless scatter
        // keeps its mesh material even in a field with rooted instances.
        rec.plant = !isSmall[p.model] || flexible[p.model];
        rec.xform = placed(n, p, frame);
        rec.tile = n.bits();
    }
    if (count) r.moveInstances(cmd, base, count);
}

// Revisit seams only when the displayed set changes. A newly placed slot
// has no in-flight readers. A reused tile may still be read by the last
// frame, so queue its rim update between the old reads and the new build.
void RayRenderer::LiveLand::stitch(VkCommandBuffer cmd) {
    std::array<bool,groundSlots> fresh{};
    for (auto* n : rebuilt) fresh[n->slot] = true;
    std::array<std::vector<Node*>,Planet::levels> levels;
    for (auto* n : shown[Ground]) levels[n->tile.level].push_back(n);
    constexpr auto readers = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
    constexpr auto transfer = VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT};
    bool queued = false;
    for (auto level = levels.rbegin(); level != levels.rend(); ++level) {
        for (auto* n : *level) {
            ground_seam::Rim rim;
            bool joined = false;
            for (int edge = 0; edge < 4; ++edge) {
                const Tile across = n->tile.neighbor(edge);
                if (auto* same = store->find(keyOf(Ground,across)); same && store->showing(*same)) continue;
                Tile coarse = across;
                // During loading, a visible neighbour may still be several
                // levels coarser. Beyond that the skirts cover the gap.
                while (coarse.level < Planet::levels-1 && (1 << (coarse.level - across.level)) < Planet::cells) {
                    coarse = {coarse.face, coarse.level+1, coarse.x/2, coarse.z/2};
                    auto* found = store->find(keyOf(Ground,coarse));
                    if (!found || !store->showing(*found)) continue;
                    const auto& other = node(*found);
                    if (!joined) ground_seam::original(rim,n->vertices.data());
                    const Vec delta{other.origin[0]-n->origin[0], other.origin[1]-n->origin[1], other.origin[2]-n->origin[2]};
                    ground_seam::join(rim,n->tile,edge,across,coarse,delta,other.vertices.data(),other.rim.get());
                    joined = true;
                    break;
                }
            }
            if (!joined && !n->rim) continue;
            if (!joined) ground_seam::original(rim,n->vertices.data());
            if (joined && n->rim && std::memcmp(n->rim.get(),&rim,sizeof rim) == 0) continue;
            const auto base = r.m_meshRanges[firstMesh+n->slot].vertBase;
            if (fresh[n->slot]) {
                std::memcpy(vertexMap+base,rim.data(),sizeof rim);
            } else {
                if (!queued) r.m_devFuncs->vkCmdPipelineBarrier(cmd,readers,transfer,0,1,&barrier,0,nullptr,0,nullptr);
                queued = true;
                r.m_devFuncs->vkCmdUpdateBuffer(cmd,r.m_meshVertexBuffer,base*sizeof(rim[0]),sizeof rim,rim.data());
                rebuilt.push_back(n);
            }
            if (joined) n->rim = std::make_unique<ground_seam::Rim>(rim);
            else n->rim.reset();
        }
    }
    if (queued) {
        std::swap(barrier.srcAccessMask,barrier.dstAccessMask);
        r.m_devFuncs->vkCmdPipelineBarrier(cmd,transfer,readers,0,1,&barrier,0,nullptr,0,nullptr);
    }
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
            ranges.push_back({trisEach, uint32_t(rebuilt[i]->slot) * trisEach * 12, r.m_meshRanges[mesh].vertBase, 0});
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
    splatMap = to, firstPage = first;
    if (!to) return;
    waitForMaps();
    // Nearly all of it fits, unless the scene brings a great many Gaussians of its own.
    const auto pages = std::min(tilePages, count / PageLayout::size);
    if (pages != store->units(TileStore::Pages)) {
        if (regions) regions->cancel();
        if (recoverRegion.valid()) recoverRegion.wait();
        if (refreshedLeaf.valid()) refreshedLeaf = {};
        store->resize(TileStore::Pages,pages);
        recentFields.clear();
        recoveryHome.reset();
        if (regions) regions->resume();
        for (auto& s : shown) s.clear();
        blending.clear();
        sheetShadows.clear();
    }
    store->each([this](TileStore::Tile& t) { if (!t.pages.empty()) fill(node(t)); });
}

// Writes the Gaussians of a tile into its pages.
void RayRenderer::LiveLand::fill(Node& n) {
    if (!splatMap) return; // traced only
    std::vector<uint32_t> at;
    for (const uint32_t page : n.pages) at.push_back(firstPage + page * PageLayout::size);
    n.asset.parts = n.layout.place(n.splats, at, splatMap);
}

// ---- Light

uint32_t RayRenderer::LiveLand::standingCount(const Node& n) const {
    const bool layered = planet && planet->scatter() && planet->scatter()->layered;
    return scatter_shadow::standingCount(n.trees, uint32_t(n.plants.size()), smallEach, layered, n.small);
}

std::vector<RayRenderer::WorldTree::Placed> RayRenderer::LiveLand::standing(const Frame& in) const {
    std::vector<WorldTree::Placed> all;
    for (const auto* n : shown[Forest]) {
        if (n->tile.level) continue;
        const auto count = standingCount(*n);
        for (size_t i = 0; i < count; ++i)
            all.push_back({models[n->plants[i].model], placed(*n, n->plants[i], in), i >= n->trees});
    }
    return all;
}

// The height that the shadow of the hills reaches at each place. Seen from a
// place, the hills toward the sun shade it up to their own height less what
// the light falls on the way. One sweep that starts on the side of the sun
// carries that along, and coarser grids tell what lies beyond the edge.
// Heights are those of the tiles in view.
void RayRenderer::LiveLand::fillHills(const std::vector<const Node*>& ground, const Frame& in, QVector3D around, QVector3D sun, float* to) const {
    constexpr int n = WorldTree::hillSide, grids = WorldTree::hillGrids;
    constexpr double finest = 12;
    const float sx = sun.x(), sy = sun.y(), sz = sun.z();
    // A sun straight above casts next to no shadow, to any side.
    const double flat_ = std::hypot(double(sx), double(sz)), level = std::max(1e-3, flat_), dx = flat_ < 1e-3 ? 1 : sx / level, dz = flat_ < 1e-3 ? 0 : sz / level, fall = sy / level;
    const double x = std::floor(around.x() / 768) * 768, z = std::floor(around.z() / 768) * 768; // whole cells of the widest grid
    to[0] = float(x), to[1] = float(z), to[2] = float(finest);
    float highest = 1; // more than 0 says that there is such a map
    std::vector<std::vector<float>> height(grids, std::vector<float>(size_t(n) * n, -1e6f)), shadow(grids);
    std::vector<std::future<void>> work;
    for (int grid = 0; grid < grids; ++grid)
        work.push_back(std::async(std::launch::async, [&, grid] {
            nameThread("ray hills");
            const double cell = finest * (1 << 2 * grid), west = x - n / 2 * cell, north = z - n / 2 * cell;
            auto& h = height[grid];
            for (const auto* tile : ground) {
                const auto at = placed(*tile, in);
                const double reach = tile->radius() + 2 * cell;
                if (at.px + reach < west || at.pz + reach < north || at.px - reach > west + n * cell || at.pz - reach > north + n * cell) continue;
                float m[12];
                at.worldFromLocal(m);
                // Small cells are taken together, up to half of one here.
                int step = 1;
                while (step < Land::cells && 4 * step * tile->tile.cell() * (planet ? planet->metresPerNominal() : 1.) < cell) step *= 2;
                const int across = Land::cells / step + 1;
                std::vector<QVector3D> p(size_t(across) * across); // column, row and height
                for (int j = 0; j < across; ++j)
                    for (int i = 0; i < across; ++i) {
                        const auto& v = tile->vertices[size_t(j * step) * side + i * step];
                        auto row = [&](int k) { return m[k] * v.px + m[k + 1] * v.py + m[k + 2] * v.pz + m[k + 3]; };
                        p[size_t(j) * across + i] = QVector3D(float((row(0) - west) / cell), float((row(8) - north) / cell), row(4));
                    }
                auto draw = [&](const QVector3D& a, const QVector3D& b, const QVector3D& c) {
                    const int left = std::max(0, int(std::ceil(std::min({a.x(), b.x(), c.x()})))), right = std::min(n - 1, int(std::floor(std::max({a.x(), b.x(), c.x()}))));
                    const int top = std::max(0, int(std::ceil(std::min({a.y(), b.y(), c.y()})))), bottom = std::min(n - 1, int(std::floor(std::max({a.y(), b.y(), c.y()}))));
                    if (left > right || top > bottom) return;
                    const float det = (b.x() - a.x()) * (c.y() - a.y()) - (c.x() - a.x()) * (b.y() - a.y());
                    if (det == 0) return;
                    for (int j = top; j <= bottom; ++j)
                        for (int i = left; i <= right; ++i) {
                            const float u = ((i - a.x()) * (c.y() - a.y()) - (c.x() - a.x()) * (j - a.y())) / det;
                            const float v = ((b.x() - a.x()) * (j - a.y()) - (i - a.x()) * (b.y() - a.y())) / det;
                            if (u < -1e-4f || v < -1e-4f || u + v > 1.0001f) continue;
                            h[size_t(j) * n + i] = a.z() + u * (b.z() - a.z()) + v * (c.z() - a.z());
                        }
                };
                for (int j = 0; j + 1 < across; ++j)
                    for (int i = 0; i + 1 < across; ++i) {
                        const auto* a = &p[size_t(j) * across + i];
                        draw(a[0], a[1], a[across + 1]), draw(a[0], a[across + 1], a[across]);
                    }
            }
        }));
    for (auto& w : work) w.get();
    for (int grid = grids - 1; grid >= 0; --grid) {
        const double cell = finest * (1 << 2 * grid), west = x - n / 2 * cell, north = z - n / 2 * cell;
        auto& s = shadow[grid];
        s.assign(size_t(n) * n, -1e6f);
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
        for (size_t k = 0; k < s.size(); ++k) to[4 + 4 * (size_t(grid) * n * n + k)] = s[k], highest = std::max(highest, s[k]);
    }
    to[3] = highest;
}

// All clouds in view, as few Gaussians each, or as some more for a close look.
std::vector<RayRenderer::LiveLand::Cast> RayRenderer::LiveLand::casting(const Frame& in) const { return casting(in, false, nullptr, nullptr); }
std::vector<RayRenderer::LiveLand::Cast> RayRenderer::LiveLand::casting(const Frame& in, bool close, const QVector3D* sun, const cloud_map::Grid* grid) const {
    std::vector<Cast> out;
    const auto beside = [&](const Node& n) {
        if (!grid) return false;
        const cloud_map::Light light(*sun);
        const float half = .5f * WorldTree::nearSide * grid->cell, reach = half + n.radius();
        const auto at = in.toScene(n.origin) + in.turned(wide(n.middle()));
        return std::abs(QVector3D::dotProduct(at, light.u) - grid->u - half) > reach || std::abs(QVector3D::dotProduct(at, light.v) - grid->v - half) > reach;
    };
    // Few of them tell the shade of streaks and veils.
    for (const auto& [n, share] : sheetShadows) {
        if (beside(*n)) continue;
        const auto& levels = n->splats.levels;
        size_t k = 0;
        while (k + 1 < levels.size() && levels[k].count > 1200) ++k;
        if (!levels.empty()) out.push_back({n->splats.splats.data() + levels[k].first, levels[k].count, placed(*n, in), share});
    }
    for (const auto* n : shown[Sky]) {
        if (beside(*n)) continue;
        if (n->tile.level > Weather::cloudLevel) {
            if (!n->splats.levels.empty()) out.push_back({n->splats.splats.data() + n->splats.levels[0].first, n->splats.levels[0].count, placed(*n, in)});
            continue;
        }
        for (const auto& c : n->plants) {
            const auto& sketch = cloudSketches[close][c.model];
            out.push_back({sketch.data(), uint32_t(sketch.size()), placed(*n, c, in)});
        }
    }
    return out;
}

// Every so many of the clouds, as Gaussians on a map across the light. reach is
// half its width.
std::vector<cloud_map::Drop> RayRenderer::LiveLand::dropsOf(const std::vector<Cast>& clouds, size_t first, size_t step, const cloud_map::Light& light, const cloud_map::Grid& grid, float reach) {
    const auto& [sun, u, v, radius] = light;
    std::vector<cloud_map::Drop> out;
    for (size_t c = first; c < clouds.size(); c += step) {
        const auto& cloud = clouds[c];
        float m[12];
        cloud.at.worldFromLocal(m);
        const auto turned = [&](const QVector3D& d) {
            return QVector3D(m[0] * d.x() + m[4] * d.y() + m[8] * d.z(), m[1] * d.x() + m[5] * d.y() + m[9] * d.z(), m[2] * d.x() + m[6] * d.y() + m[10] * d.z());
        };
        const auto lu = turned(u), lv = turned(v), ls = turned(sun);
        const QVector3D base(m[3], m[7], m[11]);
        const float bu = QVector3D::dotProduct(base, u) - grid.u, bv = QVector3D::dotProduct(base, v) - grid.v, bs = QVector3D::dotProduct(base, sun);
        if (cloud.at.scale < 1e-6f) continue;
        // Tiles of clouds are up to some 40 km wide.
        const float beside = std::max(2 * reach, 50000.f);
        if (bu < reach - beside || bv < reach - beside || bu > reach + beside || bv > reach + beside) continue;
        for (uint32_t i = 0; i < cloud.count; ++i) {
            const auto& g = cloud.first[i];
            const QVector3D at(g.at[0], g.at[1], g.at[2]);
            const auto along = [&](const QVector3D& d) {
                return d.x() * d.x() * g.shape[0] + d.y() * d.y() * g.shape[3] + d.z() * d.z() * g.shape[5] +
                       2 * (d.x() * d.y() * g.shape[1] + d.x() * d.z() * g.shape[2] + d.y() * d.z() * g.shape[4]);
            };
            // A cloud in the shadow of the planet gets no direct light and
            // keeps none from others. In a cell with clouds on the near side
            // it would stretch their spread over thousands of kilometers.
            if (behindPlanet(placeIn(m, at), sun, radius)) continue;
            const bool sheet = (g.material & ~15u) == suspended;
            // Cells of a sheet lie side by side, so the wider way counts,
            // or their grid would show.
            const float wide = std::max(std::sqrt(sheet ? std::max(along(lu), along(lv)) : (along(lu) + along(lv)) / 2), .5f * grid.cell);
            out.push_back({(bu + QVector3D::dotProduct(at, lu)) / grid.cell - .5f, (bv + QVector3D::dotProduct(at, lv)) / grid.cell - .5f, wide / grid.cell,
                           cloud.share * .5f * g.area * cloud.at.scale * cloud.at.scale / (6.2831853f * wide * wide), bs + QVector3D::dotProduct(at, ls), along(ls), sheet});
        }
    }
    return out;
}

// What lies in the light of the sun, in a map seen from the sun: how much
// cloud each ray crosses, and the mean and spread of its place along it.
void RayRenderer::LiveLand::fillClouds(const std::vector<Cast>& clouds, QVector3D around, QVector3D sun, float reach, char* to) {
    const cloud_map::Light light(sun, planet->referenceRadius());
    constexpr int side = cloudSide;
    // The light that reaches the ground in view comes past these places.
    const auto middle = around - QVector3D(0, around.y(), 0) + sun * (1500 / std::max(.2f, sun.y()));
    const cloud_map::Grid grid{QVector3D::dotProduct(middle, light.u) - reach, QVector3D::dotProduct(middle, light.v) - reach, 2 * reach / side};
    // Keep the detailed cells unchanged. A second, coarse grid reaches
    // beyond the horizon of the ground, where long shadows show in haze.
    const float far = cloud_map::farReach(around.y(), reach, light.radius);
    const cloud_map::Grid distant{grid.u + reach - far, grid.v + reach - far, 2 * far / WorldTree::farSide};
    auto outer = std::async(std::launch::async, [&] {
        fillPatch(clouds, sun, distant, to + cloudBytes - WorldTree::farBytes, WorldTree::farSide);
    });
    const int strips = std::clamp(int(std::thread::hardware_concurrency()) / 2, 1, 16);
    std::vector<std::vector<cloud_map::Drop>> drops(strips);
    std::vector<std::future<void>> work;
    for (int strip = 0; strip < strips; ++strip) work.push_back(std::async(std::launch::async, [&, strip] { drops[strip] = dropsOf(clouds, strip, strips, light, grid, reach); }));
    for (auto& w : work) w.get();
    work.clear();
    const float head[4]{grid.u, grid.v, grid.cell, 1500};
    memcpy(to, head, 16);
    // Beyond the map there is as much light as on it, on average.
    std::vector<std::array<double, 3>> sums(strips);
    // A coarse level of the heaps, for light that has wandered about inside them.
    // Its fourth number is the share of the sky that heaps and sheets hide, for
    // rough mirrors. Taken from the mean depth it would be too much.
    constexpr int coarse = side / softSide;
    std::vector<std::vector<std::array<double, 4>>> parts(strips);
    for (int strip = 0; strip < strips; ++strip)
        work.push_back(std::async(std::launch::async, [&, strip] {
            nameThread("ray clouds");
            const int first = side * strip / strips, last = side * (strip + 1) / strips;
            std::vector<cloud_map::Cell> cells(size_t(last - first) * side), above; // heaps, and the sheets over them
            for (const auto& list : drops) cloud_map::draw(list, side, first, last, cells, above);
            auto& soft = parts[strip];
            soft.resize(size_t(softSide) * softSide);
            for (int j = first; j < last; ++j)
                for (int i = 0; i < side; ++i) {
                    const auto& c = cells[size_t(j - first) * side + i];
                    if (c.amount <= 1e-4f) continue;
                    auto& s = soft[size_t(j / coarse) * softSide + i / coarse];
                    s[0] += c.amount, s[1] += c.place, s[2] += c.square;
                }
            auto& sum = sums[strip];
            std::vector<std::array<float, 4>> row(side);
            for (int j = first; j < last; ++j) {
                for (int i = 0; i < side; ++i) {
                    const auto& c = cells[size_t(j - first) * side + i];
                    const cloud_map::Cell none, &h = above.empty() ? none : above[size_t(j - first) * side + i];
                    const float all = c.amount + h.amount;
                    // All depths of a cloud together get 1 - exp(-amount).
                    const float hides = 1 - std::exp(-all);
                    sum[0] += all, sum[1] += hides, sum[2] += std::exp(-.7f * all);
                    soft[size_t(j / coarse) * softSide + i / coarse][3] += hides;
                    row[i] = cloud_map::packed(c, h, light, grid, i, j);
                }
                memcpy(to + 16 + size_t(j) * side * 16, row.data(), size_t(side) * 16);
            }
        }));
    for (auto& w : work) w.get();
    double sum[3]{};
    for (const auto& part : sums)
        for (int k = 0; k < 3; ++k) sum[k] += part[k];
    std::vector<std::array<double, 4>> soft(size_t(softSide) * softSide), wide(soft.size());
    for (const auto& part : parts)
        for (size_t c = 0; c < soft.size(); ++c)
            for (int k = 0; k < 4; ++k) soft[c][k] += part[c][k] / (coarse * coarse);
    // Spread by one of its cells, along both sides.
    for (const int step : {1, softSide}) {
        constexpr double share[5] = {1 / 16., 4 / 16., 6 / 16., 4 / 16., 1 / 16.};
        for (int c = 0; c < softSide * softSide; ++c) {
            const int at = step == 1 ? c % softSide : c / softSide;
            wide[c] = {};
            for (int d = -2; d <= 2; ++d)
                if (at + d >= 0 && at + d < softSide)
                    for (int k = 0; k < 4; ++k) wide[c][k] += share[d + 2] * soft[c + d * step][k];
        }
        soft.swap(wide);
    }
    std::vector<std::array<float, 4>> level(soft.size());
    for (size_t c = 0; c < soft.size(); ++c) {
        const auto& [amount, place, square, hides] = soft[c];
        if (amount > 1e-4) level[c] = {float(amount), float(place / amount), float(std::sqrt(std::max(2500., square / amount - std::pow(place / amount, 2)))), 0};
        level[c][3] = float(hides);
    }
    memcpy(to + 16 + size_t(side) * side * 16, level.data(), level.size() * 16);
    const float means[2] = {sum[0] > 0 ? float(-std::log(sum[1] / sum[0])) : 0, float(sum[2] / (double(side) * side))};
    for (int k = 0; k < 2; ++k) memcpy(to + 16 + 16 * k + 12, &means[k], 4);
    outer.get();
}

const std::vector<float>& RayRenderer::LiveLand::lakeWords(QVector3D eye) {
    // The origin of the waves follows the camera in steps, or their phases
    // would outgrow a float. Each wave keeps its phase at every place.
    if (const auto away = eye - frame.toScene(wavesFrom); !(std::hypot(away.x(), away.z()) < 2000)) {
        for (auto* waves : {&this->waves, &seaWaves}) {
            if (waves == &seaWaves && anchoredWaves()) continue;
            for (auto& w : waves->list)
                w.phase = std::remainder(w.phase + w.kx * away.x() + w.kz * away.z(), 2 * M_PI);
        }
        wavesFrom = frame.toWorld({eye.x(), 0, eye.z()});
    }
    auto& out = packet.words;
    out.assign(SeaPacket::wordCount,0.f);
    const uint32_t counts[] = {uint32_t(lakes.size()), uint32_t(waves.list.size())};
    std::memcpy(out.data(), counts, 8);
    out[2] = float(waves.x), out[3] = float(waves.z), out[4] = float(waves.alongRest), out[5] = float(waves.acrossRest);
    const auto from = frame.toScene(wavesFrom);
    out[6] = from.x(), out[7] = from.z();
    // Reconstruct anchored waves from their original phase on the sea.
    // Integrating camera travel across rotating tangent frames drifts.
    const auto turn = anchoredWaves() && !conditions ? shoreline->turn(frame, from) : SeaWindSample::Turn{};
    if (conditions && sea) {
        regionalSea.resolve(*conditions, seaFetchM, gravity, sea->liquid, frame, unit(frame.toWorld(eye)), from, seaWaves);
        seaStats = seaWaves.statistics();
    }
    for (size_t i = 0; i < lakes.size(); ++i) {
        const auto& lake = lakes[i];
        const auto at = frame.toScene(lake.middle);
        const auto deep = lake.liquid.endless();
        const float words[] = {at.x(), at.y(), at.z(), lake.reach, lake.liquid.loss(0), lake.liquid.loss(1), lake.liquid.loss(2), lake.ior,
                               deep[0], deep[1], deep[2], lake.level};
        std::copy(std::begin(words), std::end(words), out.begin() + 8 + 12 * i);
    }
    float* to = out.data() + SeaPacket::seaAt;
    if (sea) {
        const auto deep = sea->liquid.endless();
        const float words[] = {0, 0, 0, 0, sea->liquid.loss(0), sea->liquid.loss(1), sea->liquid.loss(2), sea->ior, deep[0], deep[1], deep[2], sea->level};
        std::copy(std::begin(words), std::end(words), to);
        double along = seaWaves.alongRest, across = seaWaves.acrossRest;
        for (const auto& w : seaWaves.list) {
            const double part = std::pow(w.kx * seaWaves.x + w.kz * seaWaves.z, 2) / (w.kx * w.kx + w.kz * w.kz);
            along += .5 * w.slope * w.slope * part, across += .5 * w.slope * w.slope * (1 - part);
        }
        const auto direction = turn.apply(seaWaves.x, seaWaves.z);
        const float wind[] = {float(direction[0]), float(direction[1]), float(along), float(across)};
        std::copy(std::begin(wind), std::end(wind), to + 12);
        const float rest[] = {float(seaWaves.alongRest), float(seaWaves.acrossRest), float(seaWaves.list.size()), 0};
        std::copy(std::begin(rest), std::end(rest), to + 16);
    } else if (solidFacets) {
        // The same facet pass can reflect a solid interface. No waves or
        // liquid properties. The unresolved slope variance is constant at
        // all distances, in both the near and far slots of sea.glsl.
        to[7] = solidFacets->ior;
        to[11] = float(planet->seaLevel());
        to[12] = 1; // unit tangent, arbitrary for an isotropic distribution
        const float variance = solidFacets->rmsSlope * solidFacets->rmsSlope;
        to[14] = to[15] = to[16] = to[17] = variance;
    }
    // The last word of seaRest carries the datum for both the primary
    // trace and the mirror pass, including lake-only scenes.
    to[19] = float(frame.radius);
    packet.frame = frame;
    packet.lakeClock = {WaveClock::Wind, r.m_windTime};
    packet.clock = seaClock();
    to = out.data() + SeaPacket::modesAt;
    for (const auto* list : {&waves.list, &seaWaves.list}) {
        float* next = to;
        const bool ocean = list == &seaWaves.list;
        const auto clock = ocean ? packet.clock : packet.lakeClock;
        for (const auto& w : *list) {
            const auto k = ocean ? turn.apply(w.kx, w.kz) : std::array<double, 2>{w.kx, w.kz};
            *next++ = float(k[0]), *next++ = float(k[1]), *next++ = float(w.slope);
            const double phase = ocean ? turn.phaseAtOrigin(k, w.phase) : w.phase;
            *next++ = clock.phase(phase, w.speed);
        }
        to += mostWaves * 4;
    }
    current_packet::append(out,frame,conditions.get(),packet.lakeClock.seconds);
    return out;
}

// The near map for an eye in a frame of the scene, on cells that keep their
// place among the clouds.
cloud_map::Grid RayRenderer::LiveLand::nearGrid(const Frame& in, QVector3D around, QVector3D sun) {
    // Higher up a pixel shows more, and there the large map is as fine.
    const float over = std::max(0.f, eye.y() - height(eye.x(), eye.z()));
    nearReach = nearLeast;
    while (nearReach < 2 * over) nearReach *= std::sqrt(2.f);
    nearCell = 2 * nearReach / WorldTree::nearSide;
    nearMapped = eyeSky;
    if (nearCell > .75f * 2 * cloudReach / cloudSide) nearCell = 0;
    if (!nearCell) return {};
    const Vec off{nearAnchor[0] - eyeSky[0], nearAnchor[1] - eyeSky[1], nearAnchor[2] - eyeSky[2]};
    if (dot(off, off) > 20000. * 20000) nearAnchor = eyeSky;
    const cloud_map::Light light(sun, planet->referenceRadius());
    // The ground below the eye, not the eye, since the light comes in aslant.
    const auto ground = around - QVector3D(0, over, 0), anchor = in.toScene(nearAnchor);
    return {cloud_map::cornerOn(QVector3D::dotProduct(ground, light.u), QVector3D::dotProduct(anchor, light.u), nearCell, WorldTree::nearSide),
            cloud_map::cornerOn(QVector3D::dotProduct(ground, light.v), QVector3D::dotProduct(anchor, light.v), nearCell, WorldTree::nearSide), nearCell};
}

void RayRenderer::LiveLand::fillPatch(const std::vector<Cast>& clouds, QVector3D sun, const cloud_map::Grid& grid, char* to, int side) {
    const float head[4]{grid.u, grid.v, grid.cell, 0};
    memcpy(to, head, 16);
    if (!grid.cell) return;
    const cloud_map::Light light(sun, planet->referenceRadius());
    std::vector<cloud_map::Cell> heaps(size_t(side) * side), sheets;
    auto drops = dropsOf(clouds, 0, 1, light, grid, .5f * side * grid.cell);
    // Far from the eye, keep the distance along the sun ray for ice
    // as well. At grazing angles height alone cannot tell which side
    // of a distant cloud a receiver lies on.
    if (side == WorldTree::farSide)
        for (auto& drop : drops) drop.sheet = false;
    cloud_map::draw(drops, side, 0, side, heaps, sheets);
    const cloud_map::Cell none;
    std::vector<std::array<float, 4>> row(side);
    for (int j = 0; j < side; ++j) {
        for (int i = 0; i < side; ++i) row[i] = cloud_map::packed(heaps[size_t(j) * side + i], sheets.empty() ? none : sheets[size_t(j) * side + i], light, grid, i, j);
        memcpy(to + 16 + size_t(j) * side * 16, row.data(), size_t(side) * 16);
    }
}

// New maps go from the buffer that threads draw them into to the one that the
// shaders read.
void RayRenderer::LiveLand::copyMaps(VkCommandBuffer cmd, VkBuffer to, const std::vector<VkBufferCopy>& parts) {
    VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT};
    r.m_devFuncs->vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &b, 0, nullptr, 0, nullptr);
    r.m_devFuncs->vkCmdCopyBuffer(cmd, spare, to, uint32_t(parts.size()), parts.data());
    b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    r.m_devFuncs->vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &b, 0, nullptr, 0, nullptr);
}

// The near map on its own, while the large one still holds.
void RayRenderer::LiveLand::refreshNear(VkCommandBuffer cmd) {
    if (!nearWork.empty()) {
        if (nearWork[0].wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        nearWork[0].get();
        nearWork.clear();
        if (!std::exchange(dropNear, false)) copyMaps(cmd, r.m_worldTree->canopy, {{nearSpare, r.m_worldTree->nearStart, WorldTree::nearBytes}}), nearAt = now;
        return;
    }
    if (!weather || !cloudReach || (!maps.empty() && nextClouds)) return; // new clouds bring a near map along
    if (now <= std::max(mappedAt, nearAt) + 8) return; // the GPU may still copy the last one
    const Vec off{eyeSky[0] - nearMapped[0], eyeSky[1] - nearMapped[1], eyeSky[2] - nearMapped[2]};
    if (std::sqrt(dot(off, off)) < .15 * nearReach) {
        if (now % 8) return; // the height of the ground takes some time
        const float over = eye.y() - height(eye.x(), eye.z());
        if (2 * over < 1.1f * nearReach && (nearReach == nearLeast || 2 * over > .6f * nearReach)) return;
    }
    const bool had = nearCell > 0;
    const auto grid = nearGrid(sky, sky.toScene(eyeSky), cloudSun);
    if (!grid.cell) {
        if (had) updateStorage(r.m_devFuncs, cmd, r.m_worldTree->canopy, 4, &grid.cell, r.m_worldTree->nearStart + 8);
        return;
    }
    nearClose = !nearSince.isValid() || cloud_map::closeLook(nearClose, nearSince.elapsed(), nearTook);
    nearSince.start();
    auto clouds = casting(sky, nearClose, &cloudSun, &grid);
    const float collected = float(nearSince.nsecsElapsed() * 1e-6);
    nearWork.push_back(std::async(std::launch::async, [this, clouds = std::move(clouds), grid, sun = cloudSun, close = nearClose, collected] {
        nameThread("ray clouds");
        QElapsedTimer timer;
        timer.start();
        fillPatch(clouds, sun, grid, spareMap + nearSpare, WorldTree::nearSide);
        const float took = float(timer.nsecsElapsed() * 1e-6);
        // Sketches are quick, so they say nothing on the finer level.
        if (close) nearTook = took;
        if (qEnvironmentVariableIsSet("RAY_LOG_LAND")) printf("near clouds %.1f ms, cells of %.1f m, %zu clouds collected in %.3f ms%s\n", took, grid.cell, clouds.size(), collected, close ? "" : ", sketches for speed");
    }));
}

LandFrame RayRenderer::LiveLand::frameForEye(bool held) const {
    static const bool fixed = qEnvironmentVariableIsSet("RAY_FIXED_FRAME");
    // A named viewpoint can be beyond the walker threshold but inside
    // the usual high-altitude reach. Every waiting walker needs a rebase.
    const bool handoff = r.m_walkWaits && *r.m_walkWaits == frame.at;
    const float reach = std::max(std::min(20000.f, float(frame.radius * .01)), eye.y() / 4);
    if (movable() && !fixed && !held && (handoff || std::hypot(eye.x(), eye.z()) > reach))
        return Frame::above(eyeWorld, frame.radius);
    return frame;
}

// Reserve the expanded display and staging buffers together, before any
// descriptor references the display. If either fails, release both before
// retrying the original sizes. The mandatory maps have first claim.
bool RayRenderer::LiveLand::tryWideMaps(WorldTree& tree, void*& data) {
    const auto extra = (tree.reflectedCover ? reflected_cover::bytes : 0) +
                       (tree.canopySurface ? canopy_surface::bytes : 0);
    const auto display = tree.shadeBytes + tree.wideShadeBytes + extra;
    const auto staging = stagingBytes() + tree.wideShadeBytes + extra;
    if (r.m_window->physicalDeviceProperties()->limits.maxStorageBufferRange < display) return false;
    stats::Figures memory;
    r.readMemory(memory);
    auto budget = memory.vramBudget.value_or(0);
    const auto used = memory.vram.value_or(0);
    const int cap = qEnvironmentVariableIntValue("RAY_SHADE_BUDGET_MIB");
    if (cap > 0) budget = std::min<uint64_t>(budget, uint64_t(cap) << 20);
    const auto reserve = ShaderBudget::reserveBytes(budget);
    const bool room = scatter_shadow::fits(budget, used, reserve, display, staging);
    if (qEnvironmentVariableIsSet("RAY_LOG_LAND"))
        printf("land shadow budget %llu MiB, used %llu, reserve %llu, maps %llu, %s\n",
               (unsigned long long)(budget >> 20), (unsigned long long)(used >> 20),
               (unsigned long long)(reserve >> 20), (unsigned long long)((display+staging) >> 20),
               room ? "attempt wide" : "local only");
    if (!room) return false;

    constexpr auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    const auto dev = r.m_window->device();
    auto* vk = r.m_devFuncs;
    if (!r.createDirectBuffer(display, usage, tree.shade, tree.shadeMemory)) return false;
    if (vk->vkMapMemory(dev, tree.shadeMemory, 0, VK_WHOLE_SIZE, 0, &data) == VK_SUCCESS) {
        if (r.createDirectBuffer(staging, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, spare, spareMemory)) {
            void* mapped = nullptr;
            // Exercise rollback with both real buffers bound and the display already mapped.
            const auto refuse = qEnvironmentVariable("RAY_TEST_REFUSE_WIDE_MAP");
            if (!refuse.isEmpty() && QFile::exists(refuse))
                printf("land shadow simulated staging map refusal\n");
            else if (vk->vkMapMemory(dev, spareMemory, 0, VK_WHOLE_SIZE, 0, &mapped) == VK_SUCCESS) {
                spareMap = static_cast<char*>(mapped);
                return true;
            }
            vk->vkDestroyBuffer(dev, spare, nullptr);
            vk->vkFreeMemory(dev, spareMemory, nullptr);
        }
        vk->vkUnmapMemory(dev, tree.shadeMemory);
    }
    spare = {}, spareMemory = {};
    vk->vkDestroyBuffer(dev, tree.shade, nullptr);
    vk->vkFreeMemory(dev, tree.shadeMemory, nullptr);
    tree.shade = {}, tree.shadeMemory = {};
    data = nullptr;
    return false;
}

// Threads draw new maps into a second buffer, and the GPU copies them over.
void RayRenderer::LiveLand::refreshMaps(VkCommandBuffer cmd, bool first) {
    auto& tree = *r.m_worldTree;
    constexpr VkDeviceSize cells = VkDeviceSize(WorldTree::canopySide) * WorldTree::canopySide * 16;
    const VkDeviceSize wideStart = stagingBytes();
    if (!spare) {
        constexpr auto properties = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                    VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        r.createBuffer(wideStart,VK_BUFFER_USAGE_TRANSFER_SRC_BIT,properties,spare,spareMemory);
        void* p = nullptr;
        if (r.m_devFuncs->vkMapMemory(r.m_window->device(), spareMemory, 0, VK_WHOLE_SIZE, 0, &p) != VK_SUCCESS) qFatal("Cannot map the maps");
        spareMap = static_cast<char*>(p);
    }
    QVector3D sun;
    r.m_lights.sun.getDirection(sun[0], sun[1], sun[2]);
    const auto off = frame.toScene(mapped) - eye;
    // An export of several views keeps the frame of the first one, for its
    // cameras and for all it writes.
    const bool held = !first && r.m_bakeViews > 1;
    const bool handoff = r.m_walkWaits && *r.m_walkWaits == frame.at;
    // Use the visible hierarchy in light space too. Thick stands merge
    // beyond individual crowns. Stop before very broad regional averages.
    const bool lowOnly = regions && planet->scatter()->bareStream;
    ground_split::ShadowCoverage coverage{lowOnly, sketchReach};
    scatter_shadow::Coverage horizon;
    if (maps.empty() && nearWork.empty())
        for (const auto* n : shown[Forest]) {
            coverage.page(n->tile.level, n->away, n->aside, n->tile.level ? !n->splats.levels.empty() : standingCount(*n) != 0);
            if (tree.wideShade && !lowOnly)
                horizon.page(n->tile.level,n->away,n->aside,!n->splats.levels.empty());
        }
    const float ready = coverage.ready(), outer = horizon.ready(ready);
    const float drift = mappedCover > 0 ? std::clamp(.4f * mappedCover, 25.f, 250.f) : 250.f;
    const bool needSky = openingHome && weather && !openingSkyPending && !openingSkyReady;
    // A coarse parent may be ready with no pending work. As the last
    // siblings arrive, light coverage can stay unchanged even though the
    // trees directly under the observer have become individual instances.
    // Retire that one coarse map once, after the ground has settled.
    const auto showingLeaf = [&](uint64_t key) {
        auto* page = store->find(key);
        return page && store->showing(*page) && !node(*page).missingLeaf;
    };
    const bool resolved = coarseHome && !pending && maps.empty() && nearWork.empty() &&
                          showingLeaf(*coarseHome) && *coarseHome == keyOf(Forest, Planet::under(eyeWorld, 0));
    const float want = std::max(50000.f, 2 * eye.y());
    const bool resizeClouds = weather && cloud_map::resize(cloudReach, want);
    const bool stale = needSky || handoff || again || ground_split::moreCover(mappedCover, ready) ||
                       (!lowOnly && mappedCover > 1.25f * coverage.reach()) ||
                       ground_split::moreCover(mappedWide,outer) || mappedWide > 1.25f*outer ||
                       QVector2D(off.x(), off.z()).length() > drift || (mappedEarly && (!pending || now < 300)) || resizeClouds ||
                       QVector3D::dotProduct(sun, mappedSun) < .99998f; // a third of a degree
    if (maps.empty() && nearWork.empty() && (first || ((stale || resolved) && now > std::max(mappedAt, nearAt) + 8))) {
        if (resolved && !stale && !first) r.m_frameLog.count("shade-arrived", 1);
        // The scene moves together with its maps, unless it has things that
        // cannot turn with it.
        next = frameForEye(held);
        again = false;
        const auto around = next.toScene(eyeWorld);
        sun = next.fromScene(frame, sun);
        // Clouds reach further, so their map lasts for longer. From high up it
        // takes in more of them.
        const Vec blown = eyeSky;
        const double gone = std::sqrt(dot({blown[0] - cloudsMapped[0], blown[1] - cloudsMapped[1], blown[2] - cloudsMapped[2]}, {blown[0] - cloudsMapped[0], blown[1] - cloudsMapped[1], blown[2] - cloudsMapped[2]}));
        nextSkyReady = needSky;
        nextClouds = weather && (needSky || next.at != frame.at || gone > .15 * cloudReach || resizeClouds || mappedEarly ||
                                 r.cloudDrift().length() > 1500 || QVector3D::dotProduct(sun, next.fromScene(frame, cloudSun)) < .99998f);
        if (nextClouds) {
            nextSkyTime = r.m_windTime;
            nextSky = next.blown(windAxis, windTurn * nextSkyTime);
            cloudsMapped = eyeSky, cloudReach = want;
            cloudSun = frame.fromScene(next, sun);
        }
        mapped = eyeWorld;
        mappedSun = frame.fromScene(next, sun);
        mappedEarly = pending;
        coarseHome.reset();
        if (planet && vegetated()) {
            const auto home = keyOf(Forest, Planet::under(eyeWorld, 0));
            if (!showingLeaf(home)) coarseHome = home;
        }
        mappedCover = ready;
        // Trees of a tile are in use now, so the tile stays for long enough.
        mappedWide = outer;
        WorldTree::Sketched sketched, casters, distant, reflected;
        const auto* traced = shadeTrace ? tracedPage() : nullptr;
        if (shadeTrace) {
            *shadeTrace = ShadeTrace{shadeTrace->home, now, traced ? traced->tile.level : -1};
            // Level zero contributes through standing(next) to both grids.
            if (traced && !traced->tile.level && standingCount(*traced)) {
                shadeTrace->local = true;
                shadeTrace->wide = outer > 0;
            }
        }
        for (const auto* n : shown[Forest]) {
            const auto level = n->tile.level;
            if (n->splats.levels.empty()) continue;
            // Enough for the corners of the 12 m grid. Larger regional
            // averages do not resolve a stand on the local terrain.
            if (tree.reflectedCover && level > 0 && level <= 5 && n->aside < 9000)
                reflected.push_back({&n->splats, placed(*n, next)});
            if (outer && scatter_shadow::Coverage::includes(level,n->aside)) {
                distant.push_back({&n->splats, placed(*n, next)});
                if (n == traced) shadeTrace->wide = true;
            }
            if (!coverage.includes(level, n->away, n->aside)) continue;
            if (n == traced) shadeTrace->local = true;
            casters.push_back({&n->splats, placed(*n, next)});
            // Keep the ambient and litter grid at its original local resolution.
            if (!lowOnly && level == 1 && n->away < sketchReach + 300)
                sketched.push_back({&n->splats, placed(*n, next)});
        }
        const std::vector<const Node*> ground(shown[Ground].begin(), shown[Ground].end());
        const auto clouds = nextClouds ? casting(nextSky) : std::vector<Cast>();
        const auto near = nextClouds ? nearGrid(nextSky, around, sun) : cloud_map::Grid();
        const auto closer = near.cell ? casting(nextSky, true, &sun, &near) : std::vector<Cast>();
        const float valid = std::max(2.f, lowOnly ? ready : ready - 100);
        const float lowRange = lowOnly ? ground_split::lowMapReach : 0.f;
        maps.push_back(std::async(std::launch::async, [this, &tree, all = standing(next), sketched = std::move(sketched), reflected = std::move(reflected), casters = std::move(casters), distant = std::move(distant), outer, wideStart, ground, valid, lowRange, clouds, cloudedBy = weather ? next.fromScene(frame, cloudSun) : sun, reach = cloudReach, withClouds = nextClouds, near, closer, in = next, around, sun] {
            nameThread("ray maps");
            QElapsedTimer timer;
            timer.start();
            fillHills(ground, in, around, sun, reinterpret_cast<float*>(spareMap + WorldTree::shadeBytes + 12 + cells));
            const auto hills = timer.elapsed();
            if (withClouds) fillClouds(clouds, around, sun, reach, spareMap + cloudStart), fillPatch(closer, sun, near, spareMap + nearSpare, WorldTree::nearSide);
            const auto sky = timer.elapsed() - hills;
            tree.fillShade(all, casters, sun, valid, around, cloudedBy, spareMap, lowRange, outer);
            const auto trees = timer.elapsed() - sky - hills;
            if (outer) tree.fillShade(all, distant, sun, outer, around, cloudedBy, spareMap+wideStart, 0, outer, true);
            if (tree.canopySurface && outer) {
                const auto start = timer.elapsed();
                tree.fillSurface(all, distant, around, spareMap+wideStart+WorldTree::wideShadeBytes+
                                 (tree.reflectedCover ? reflected_cover::bytes : 0));
                if (qEnvironmentVariableIsSet("RAY_LOG_LAND")) printf("land canopy surface %lld ms\n", timer.elapsed()-start);
            }
            const auto reflectionStart = timer.elapsed();
            if (tree.reflectedCover)
                tree.fillReflection(all, reflected, around, spareMap+wideStart+WorldTree::wideShadeBytes);
            const auto wideTime = timer.elapsed() - sky - hills - trees;
            if (tree.reflectedCover && qEnvironmentVariableIsSet("RAY_LOG_LAND")) printf("land mirror cover %lld ms, %zu pages\n", timer.elapsed()-reflectionStart, reflected.size());
            std::vector<std::array<float, 4>> canopy;
            // A page consisting entirely of low cover casts shadows but
            // contributes no tall canopy above the observer.
            const auto place = tree.fillCanopy(all, sketched, canopy);
            memcpy(spareMap + WorldTree::shadeBytes, place.data(), 12);
            memcpy(spareMap + WorldTree::shadeBytes + 12, canopy.data(), cells);
            if (qEnvironmentVariableIsSet("RAY_LOG_LAND")) printf("land maps %lld ms, hills %lld, clouds %lld, trees %lld, shadow radius %.0f m, %zu pages, horizon %lld ms, %.0f m, %zu pages\n", timer.elapsed(), hills, sky, trees, valid, casters.size(), wideTime, outer, distant.size());
        }));
    }
    if (maps.empty()) return;
    if (!first && maps[0].wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    maps[0].get();
    maps.clear();
    if (std::exchange(dropMaps, false)) return;
    if (held && next.at != frame.at) { // asked for before the export began
        again = true, cloudReach = 0;
        return;
    }
    if (next.at != frame.at) {
        if (nextClouds) sky = nextSky, skyTime = nextSkyTime;
        move(cmd, next);
    } else if (nextClouds) {
        sky = nextSky, skyTime = nextSkyTime;
        moveSky(cmd);
    }
    mappedAt = now;
    if (nextClouds) cloudMapAt = now;
    // Maps and cloud anchors are outside the ray tree. A change of
    // local frame above already dirties its instances in move().
    changed = true;
    constexpr VkDeviceSize head = WorldTree::canopyHead;
    std::vector<VkBufferCopy> shadows{{0, 0, WorldTree::shadeBytes}};
    if (mappedWide) shadows.push_back({wideStart, WorldTree::shadeBytes, WorldTree::wideShadeBytes});
    if (tree.reflectedCover)
        shadows.push_back({wideStart+WorldTree::wideShadeBytes, WorldTree::shadeBytes+WorldTree::wideShadeBytes, reflected_cover::bytes});
    if (tree.canopySurface && mappedWide) {
        const auto offset = WorldTree::wideShadeBytes + (tree.reflectedCover ? reflected_cover::bytes : 0);
        shadows.push_back({wideStart+offset, WorldTree::shadeBytes+offset, canopy_surface::bytes});
    }
    copyMaps(cmd, tree.shade, shadows);
    // Keep geometry in the feathered edge. The local map can move
    // 250 m between updates and reserves a 100 m margin of its own.
    if (tree.reflectedCover) tree.reflectionReach = std::clamp(mappedCover - 350.f, 0.f, 4400.f);
    std::vector<VkBufferCopy> parts{{WorldTree::shadeBytes, 0, 12}, {WorldTree::shadeBytes + 12, head, cells}, {WorldTree::shadeBytes + 12 + cells, tree.hillStart, WorldTree::hillBytes}};
    if (nextClouds) parts.insert(parts.end(), {{cloudStart, 16, 16}, {cloudStart + 16, head + cells, cloudBytes - 16}, {nearSpare, tree.nearStart, nearCell ? WorldTree::nearBytes : 16}});
    copyMaps(cmd, tree.canopy, parts);
    if (nextSkyReady) openingSkyReady = true;
}

float RayRenderer::sheetsAbove() const {
    if (!m_land || !m_land->high) return 0.f;
    const auto& grid = m_land->skyField;
    const unsigned sheet = grid && grid->layered ? grid->substances[1] : m_land->heaps == m_land->rows[0] ? 1 : 2;
    return float(1 + m_land->rows[sheet] + 16 * m_land->heaps);
}
