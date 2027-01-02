// The figures of --stats in the corner of the picture. They go onto the window
// alone, in the pass that presents the picture. Files are saved from the
// picture itself, so nothing of this gets into them.
#include "live_land.h"
#include "world_tree.h"
#include "live_fall.h"
#include "distant_report.h"
#include "hud.h"
#include "standpoint.h"
#include "show.h"
#include "sonus/sonus.h"
#include <QCoreApplication>
#include <QTimer>
#include <QJsonDocument>
#include <QVulkanFunctions>

struct RayRenderer::StatsPlate {
    QTimer refresh;
    stats::Process process;
    std::vector<std::string> passes; // that have a row
    stats::Plate now;
    uint32_t version = 0; // of the page
    bool rested = false; // it says that the picture is at rest
    std::optional<stats::Frames::Clock::time_point> newest; // frame that it tells of

    // A page for each frame that can be on its way.
    static constexpr VkDeviceSize pageBytes = stats::Plate::width * stats::Plate::highest;
    static constexpr VkDeviceSize regionOffset = (pageBytes + 15) & ~VkDeviceSize(15);
    static constexpr VkDeviceSize stride = regionOffset + guides::Standpoint::bytes + guides::limit*sizeof(guides::Item);
    std::weak_ptr<const guides::Standpoint> uploaded[QVulkanWindow::MAX_CONCURRENT_FRAME_COUNT];
    // Match the fragment map at offset 16 and its std430 matrix at 32.
    struct GuidePush {
        VkDeviceAddress source;
        float w, h;
        VkDeviceAddress regions;
        alignas(16) float right[4], down[4], forward[4];
    };
    static constexpr VkShaderStageFlags guideStages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    guides::Canvas canvas;
    VkPipeline guidesPipeline = VK_NULL_HANDLE;
    VkPipelineLayout guidesLayout = VK_NULL_HANDLE;
    struct Push {
        VkDeviceAddress page;
        int32_t corner[2], size[2], scale;
    };
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    uint8_t* map = nullptr;
    VkDeviceAddress address = 0;
    uint32_t written[QVulkanWindow::MAX_CONCURRENT_FRAME_COUNT]{};
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
};

void RayRenderer::setMappingRequest(const SpectralRequest& request) {
    if (m_requestedMapping == request) return;
    m_requestedMapping = request;
    expectChange();
    markCameraMotion();
}

// Evaluate against the current scene and camera before each dispatch.
// An ordinary request never opts into a scientific measurement by name.
SpectralView RayRenderer::spectralView() const {
    SpectralView view{m_requestedMapping, {}};
    if (m_requestedMapping.invalid) view.fallback = QStringLiteral("Need three bands from 300 to 2500 nm");
    else if (!view.emission()) {
        if (!view.request.name.isEmpty() && view.request.name != "eye") view.fallback = QStringLiteral("No emission bands supplied");
    } else if (!m_land || !m_land->thermal || !m_ground || !m_bareGround || m_air != 0 || m_land->weather)
        view.fallback = QStringLiteral("Needs bare thermal ground in vacuum");
    else if (m_lights.directional)
        view.fallback = QStringLiteral("Only one light supported");
    else if (!m_land->movable() || !m_lights.lamps.empty() || (m_falls && (m_falls->count() || m_falls->waits())) ||
             !m_gaussianFile.empty() || m_splatPass || m_physics)
        view.fallback = QStringLiteral("Remove local objects");
    else if (m_eyeAdapts)
        view.fallback = QStringLiteral("Set fixed exposure");
    else if (m_render.aperture != 0)
        view.fallback = QStringLiteral("Set aperture to zero");
    else if (!m_levelPass || !m_worldTree || showing() != Show::Picture || m_field.bounce || m_field.coverage || exporting() || m_bakeView)
        view.fallback = QStringLiteral("Needs the terrain picture");
    return view;
}

bool RayRenderer::windscreenSupported() const {
    return m_land && m_camera.frame() && sonus::Observer::supported();
}

RayRenderer::CameraSample RayRenderer::view() const {
    return {m_camera, renderSize(), m_totalFrames, m_trackTime,
            m_render.aperture, m_render.focusDistance, m_exposure, !trackClockRuns(), m_eyeAdapts, m_centered,
            m_walking, m_flying, travelling(), m_land && m_land->cartesian, static_cast<RayWindow*>(m_window)->looking(), m_spectrum,
            {m_opticsProfile, m_wetLens}, opticsSupported(),
            {m_windscreen, windscreenSupported(), m_liquidContact, m_airSpeed},
            static_cast<RayWindow*>(m_window)->pointerEaseMs(),
            m_levelPass ? m_opticalPieces : 0, m_levelPass ? m_groupedTriangles : 0,
            m_land && (windy() || m_land->flowing) && m_land->movable() ? std::optional<double>(m_windTime) : std::nullopt};
}

namespace {
using std::exp;
using std::sqrt;
#include "../../../shaders/includes/ground_thermal.glsl"
QJsonArray bands(const AirTables::Vec& v) { return {v[0],v[1],v[2]}; }
QJsonArray thermalBands(float kelvin, std::array<float,3> nm = {thermalRed,thermalGreen,thermalBlue}) {
    return {thermalRadiance(kelvin,nm[0]), thermalRadiance(kelvin,nm[1]), thermalRadiance(kelvin,nm[2])};
}
void emissionReport(QJsonObject& terrain, const SpectralView& view) {
    if (!view.emission()) return;
    auto thermal = terrain["thermal"].toObject();
    thermal["emissionWavelengthNm"] = view.channels();
    thermal["emissionNormalRadianceWm2SrNm"] = thermalBands(float(thermal["normalTemperatureK"].toDouble()),view.request.nm);
    terrain["thermal"] = thermal;
}
LandFrame::Vec worldDirection(const LandFrame& frame, const parametric::Light& light) {
    LandFrame::Vec world{};
    const float direction[3]{light.dirX,light.dirY,light.dirZ};
    for (int k = 0; k < 3; ++k)
        for (int j = 0; j < 3; ++j) world[j] += frame.axis[k][j] * direction[k];
    return land_math::unit(world);
}
}

// Transform the actual light back from the current rendering frame, including
// any change of origin or operator rotation. A disabled primary adds no heat.
RayRenderer::LiveLand::Vec RayRenderer::LiveLand::primaryToward() const {
    const auto& sun = r.m_lights.sun;
    return sun.intensity < .001f ? Vec{} : worldDirection(frame,sun.toLight());
}

// Read settings from the materialized terrain. This path also runs while
// recording, so point queries and graph resolution stay outside it.
QJsonObject RayRenderer::LiveLand::terrainSettings(const Vec* radial, bool inspect, const CameraSample* sample) const {
    QJsonObject out{{"gravityMps2",gravity}};
    if (r.m_epochSeconds) out["epochSeconds"] = *r.m_epochSeconds;
    if (r.m_sceneEpochSeconds) {
        out["sceneEpochSeconds"] = *r.m_sceneEpochSeconds;
        out["epochScope"] = r.m_lights.directional ? "directional-light-preview" : "primary-light-preview";
    }
    if (planet) {
        out["referenceRadiusM"] = planet->referenceRadius();
        out["radiusExplicit"] = radiusExplicit;
        out["seaFraction"] = planet->seaFraction();
        if (!planet->heightRevision().empty()) {
            out["heightSource"] = QString::fromStdString(planet->heightRevision());
            if (inspect && store) {
                // Resident ancestors under the observer, including the selected LOD.
                // A ready page need not have been selected by the last frame.
                QJsonArray pages;
                for (int level = 0; level < Planet::levels; ++level) {
                    const auto t = Planet::under(radial ? *radial : camera(), level);
                    const auto* resident = store->find(keyOf(Ground,t));
                    if (!resident || !resident->ready) continue;
                    const auto& n = static_cast<const Node&>(*resident);
                    QJsonObject row{{"face",t.face},{"level",level},{"x",int(t.x)},{"z",int(t.z)},
                                    {"generation",qint64(n.residency)},{"selected",now > 0 && n.seen == now}};
                    if (!n.finishDigest.empty()) row["finishSha256"] = QString::fromStdString(n.finishDigest);
                    if (!n.sourceDigest.empty()) row["surfaceSha256"] = QString::fromStdString(n.sourceDigest);
                    pages.append(row);
                }
                out["heightPages"] = pages;
            }
        }
        out["fullSea"] = planet->fullSea();
        out["frozenSea"] = planet->frozenSea();
        if (regions) {
            const auto home=Planet::under(radial ? *radial : camera(),0);
            const auto* source=planet->scatter();
            // A live command can move the camera before the next recorded frame.
            const bool matched=selection && sample && sample->frame==selection->frame &&
                sample->pixels==selection->pixels && sample->camera.filmScale==selection->film &&
                sample->camera.frame() && sample->camera.world()==selection->eye &&
                sample->camera.worldForward()==selection->forward && sample->camera.worldUp()==selection->up &&
                camera()==selection->eye;
            auto info=regions->status(home,Planet::within(radial ? *radial : camera(),home),source->bareStream,inspect,
                                      matched ? selection.get() : nullptr);
            info["support"]=source->frozenStream ? "frozen-sea" : source->bareStream ? "ground" : "rooted";
            if (store) {
                auto* resident=store->find(keyOf(Forest,home));
                info["renderRetired"]=qint64(retiredRegions);
                if (resident) info["renderGeneration"]=qint64(node(*resident).residency);
                info["renderResident"]=resident && resident->ready;
                info["smallResident"]=resident && resident->ready && resident->small>=0;
            }
            out["surfaceStream"]=info;
        }
        if (surfaceMix) {
            out["surfaceMix"] = QJsonObject{{"id", QString::fromStdString(surfaceMix->id)},
                                            {"side", int(surfaceMix->side)}, {"widthM", surfaceMix->widthM},
                                            {"latitudeDeg", surfaceMix->latitudeDeg}, {"longitudeDeg", surfaceMix->longitudeDeg}};
        }
        if (fragmentPatch) {
            int submitted = 0;
            for (const auto* n : shown[Ground])
                if (const auto* batch = fragmentsOn(*n))
                    for (const auto& group : batch->groups)
                        if (group.wanted) submitted += int(group.count);
            out["fragments"] = QJsonObject{{"id", QString::fromStdString(fragmentPatch->id)},
                                            {"support", fragmentPatch->frozen ? "frozen-sea" : "ground"},
                                            {"supplied", int(fragmentPatch->supplied)}, {"accepted", int(fragmentsAccepted)},
                                            {"submitted", submitted}, {"resolved", submitted}, {"proxy", 0},
                                            {"subpixel", int(fragmentsAccepted - fragmentsWanted)},
                                            {"unavailable", int(fragmentsWanted) - submitted},
                                            {"tiles", int(fragmentTiles.size())}, {"groups", int(fragmentGroups)},
                                            {"extraSplits", fragmentSplits}, {"distant", false}, {"collision", false}};
            if (const auto& f = fragmentPatch->fines) {
                auto info = out.value("fragments").toObject();
                info["fines"] = QJsonObject{{"latitudeDeg", f->latitudeDeg}, {"longitudeDeg", f->longitudeDeg},
                                            {"widthM", f->widthM}, {"diameterM", f->diameterM}, {"share", f->share}};
                out["fragments"] = info;
            }
        }
        if (const auto* patch = planet->scatter()) {
            // Active placements before visibility tests, without a GPU readback.
            int trees = 0, small = 0, sketched = 0, fields = 0;
            for (const auto* n : shown[Forest]) {
                trees += n->trees;
                if (n->small >= 0) small += int(n->plants.size() - n->trees);
                if (!n->splats.levels.empty()) sketched += n->sketched, fields += n->fieldPieces;
            }
            auto detail = QJsonObject{{"prototypeCount", int(patch->prototypeCount)}, {"fieldGaussians", fields}, {"steadyTipLean", tipLean}, {"secondarySupplied", int(patch->secondarySupplied)},
                                         {"secondaryAccepted", int(patch->secondaryAccepted)}, {"id", QString::fromStdString(patch->id)}, {"supplied", int(patch->supplied)},
                                         {"accepted", int(patch->accepted)}, {"capacityDropped", int(patch->capacityDropped)},
                                         {"submitted", trees + small + sketched},
                                         {"trees", trees}, {"small", small}, {"sketched", sketched}, {"distant", patch->meadow}};
            if (regions) {
                for (const auto* key:{"accepted","supplied","secondarySupplied","secondaryAccepted","capacityDropped"})
                    detail.remove(key);
            }
            out["scatter"]=detail;
        }
        if (solidFacets)
            out["solidFacets"] = QJsonObject{{"refractiveIndex", solidFacets->ior}, {"rmsSlope", solidFacets->rmsSlope}};
        if (planet->fullSea()) out["assumedDepthM"] = Planet::assumedDepth;
    }
    out["cloudSource"] = conditions ? "weather-grid" : skyField ? "cloud-field" : r.m_air <= 0 ? "vacuum" : "clear";
    out["cloudsActive"] = bool(weather);
    if (skyField && !conditions) {
        const auto a = skyField->at(radial ? *radial : land_math::unit(camera()));
        out["cloudField"] = QJsonObject{
            {"source",QString::fromStdString(skyField->revision)}, {"sha256",QString::fromStdString(skyField->digest)},
            {"tick",qint64(skyField->tick)}, {"seed",qint64(*skyField->seed)},
            {"stormCount",qint64(skyField->storms.size())},
            {"cloudCover",a[0]}, {"baseM",a[1]}, {"depthM",a[2]}, {"veil",a[3]},
            {"lowerTau",a[parametric::WeatherGrid::Tau]}, {"upperTau",a[parametric::WeatherGrid::UpperTau]}};
    }
    const auto toward = primaryToward();
    const QJsonArray direction{toward[0],toward[1],toward[2]};
    const bool enabled = r.m_lights.sun.intensity >= .001f;
    out["primaryTowardWorld"] = direction;
    out["primaryEnabled"] = enabled;
    const auto& sun = r.m_lights.sun;
    out["primaryColor"] = QJsonArray{sun.r, sun.g, sun.b};
    out["primaryIntensity"] = sun.intensity;
    out["primaryAmbient"] = sun.ambient;
    out["primaryRadiusDeg"] = sun.angularRadius;
    if (r.m_ground && r.m_worldTree && r.m_worldTree->zenith) {
        const auto& sample = *r.m_worldTree->zenith;
        out["zenith"] = QJsonObject{{"wavelengthNm",QJsonArray{640,550,440}},
            {"transmission",bands(sample.transmission)},{"diffuse",bands(sample.diffuse)}};
    }
    if (const auto& extra = r.m_lights.directional) {
        // The logical slots stay fixed if the scene also contains point lights.
        const auto entry = [&](int slot, const parametric::Light& light, bool on, const char* shadow) {
            const auto d = worldDirection(frame,light);
            QJsonObject item{{"slot",slot},{"towardWorld",QJsonArray{d[0],d[1],d[2]}},
                             {"color",QJsonArray{light.r,light.g,light.b}},{"intensity",light.intensity},
                             {"enabled",on},{"shadow",shadow}};
            if (radial) item["incidence"] = on ? std::clamp(land_math::dot(*radial,d),0.,1.) : 0.;
            return item;
        };
        out["directionalLights"] = QJsonArray{entry(0,r.m_lights.sun.toLight(),enabled,"primary"),
                                              entry(1,extra->local,extra->enabled(),extra->shadow ? "local-hard" : "off")};
    }
    if (gas) {
        const auto& column = *gas->gas;
        out["gas"] = QJsonObject{{"heightM",column.height},{"scatter",bands(column.scatter)},{"absorb",bands(column.absorb)},
            {"wavelengthNm",QJsonArray{640,550,440}},{"topM",AirTables::top},{"referenceRadiusM",gas->radius},
            {"columnFraction",-std::expm1(-AirTables::top / column.height)},
            {"zenithTransmission",bands(gas->sunlight(1,0))}};
    }
    if (thermal) {
        const float normalK = thermalKelvin(thermal->base + thermal->normal);
        out["thermal"] = QJsonObject{{"baseWm2",thermal->base},{"normalWm2",thermal->normal},
            {"primaryEnabled",enabled},{"towardWorld",direction},{"primaryOnly",true},
            {"wavelengthNm",QJsonArray{thermalRed,thermalGreen,thermalBlue}},{"radiancePerSceneUnit",thermalRadiancePerUnit},
            {"normalTemperatureK",normalK},{"normalRadianceWm2SrNm",thermalBands(normalK)}};
    }
    if (conditions) {
        const place_math::Axes anchor(shoreline->anchor);
        const auto a = conditions->at(radial ? *radial : anchor.up);
        out["weatherGrid"] = QJsonObject{
            {"source",QString::fromStdString(conditions->revision)},{"sha256",QString::fromStdString(conditions->digest)},
            {"tick",qint64(conditions->tick)},{"cloudCover",a[0]},{"baseM",a[1]},{"depthM",a[2]},{"veil",a[3]},
            {"cloudsActive",bool(weather)},{"anchorLatitudeDeg",conditions->latitude},{"anchorLongitudeDeg",conditions->longitude},
            {"currentEastSouthMps",QJsonArray{current[0],current[1]}},{"fluxEastSouthWm",QJsonArray{flux[0],flux[1]}},
            {"windSeaRmsM",seaRms},{"swellRmsM",swellRms},{"significantHeightM",4*std::hypot(seaRms,swellRms)}};
        if (conditions->layered) {
            using Grid = parametric::WeatherGrid;
            auto grid = out["weatherGrid"].toObject();
            if (!conditions->currents.empty()) {
                int spans = 0;
                for (const auto& flow : conditions->currents) spans += int(flow.knots.size())-1;
                grid["currentSpans"] = spans;
                grid["currentHeight"] = QString::fromStdString(conditions->currentHeight);
                grid["currentMotion"] = flowing;
            }
            if (conditions->seed) grid["seed"] = qint64(*conditions->seed);
            // Keep local forcing separate from the survey anchor and from the
            // actual packed spectrum, which is centred under the camera.
            const auto up = radial ? *radial : land_math::unit(
                sample && sample->camera.frame() ? sample->camera.world() : camera());
            const auto local = conditions->at(up);
            const float wet = local[15];
            QJsonObject surface{{"wetFraction",wet}};
            if (wet > 0 && !conditions->seaIce.empty()) surface["iceFraction"] = conditions->iceFraction(up);
            if (wet >= .5f) {
                surface["windSeaJm2"] = local[13];
                surface["swellJm2"] = local[14];
                surface["significantHeightM"] = conditions->heightPerSqrtEnergy*std::sqrt(local[13]+local[14]);
            }
            out["seaSurface"] = surface;
            grid["lowerTau"] = a[Grid::Tau];
            grid["extinctionCenter"] = a[Grid::Center];
            grid["freeRise"] = a[Grid::Free];
            grid["outflowSpread"] = a[Grid::Spread];
            grid["upperBaseM"] = a[Grid::UpperBase];
            grid["upperDepthM"] = a[Grid::UpperDepth];
            grid["upperTau"] = a[Grid::UpperTau];
            grid["upperActive"] = bool(high);
            // Keep view-dependent selection and shadow publication out
            // of weather identity. Selected tiles may still be empty.
            const auto byLevel = [&](Kind kind) {
                std::array<int, Planet::levels> counts{};
                for (const auto* node : shown[kind]) ++counts[node->tile.level];
                QJsonObject tiles;
                for (int level = 0; level < Planet::levels; ++level)
                    if (counts[level]) tiles[QString::number(level)] = counts[level];
                return tiles;
            };
            out["sheetTilesByLevel"] = byLevel(High);
            out["bankTilesByLevel"] = byLevel(Sky);
            out["cloudShadowFrames"] = QJsonObject{{"frame",qint64(now)},
                {"global",qint64(cloudMapAt)},{"requestedReachM",cloudReach},{"nearPatch",qint64(nearAt)}};
            grid["lowerMaterial"] = conditions->substances[0] ? "ice" : "drops";
            grid["upperMaterial"] = conditions->substances[1] ? "ice" : "drops";
            out["weatherGrid"] = grid;
        }
    } else if (shoreline) {
        using Grid = SeaWindSample::Grid;
        const auto& q = shoreline->request;
        QJsonObject sample{{"latitudeDeg",q.latitude},{"longitudeDeg",q.longitude},{"eastM",q.east},{"northM",q.north},
                           {"towardDeg",q.toward},{"speedMps",q.speed},{"cellM",Grid::step},{"side",Grid::side},
                           {"maxM",Grid::side * Grid::step * std::sqrt(2.)},{"status",shoreline->status}};
        if (anchoredWaves()) {
            const auto& f = shoreline->fetch;
            sample["anchorLatitudeDeg"] = shoreline->anchor.latitude;
            sample["anchorLongitudeDeg"] = shoreline->anchor.longitude;
            sample["edge"] = f.edge;
            sample["directEdge"] = f.directEdge;
            sample["directFetchM"] = f.directFetchM;
        }
        out["seaWind"] = sample;
    }
    if (sea) {
        out["densityKgM3"] = sea->liquid.density;
        out["tensionNPerM"] = sea->liquid.tension;
        out["refractiveIndex"] = sea->ior;
        out["fetchM"] = seaFetchM;
        out["fetchSource"] = conditions ? "weather-grid" : !anchoredWaves() ? "open-sea-default" :
                             shoreline->fetch.edge ? "shoreline-clipped" : "shoreline";
        const auto clock = seaClock();
        out["waveClock"] = clock.name();
        out["waveTimeSeconds"] = clock.seconds;
        out["totalSlopeVariance"] = seaStats.totalSlopeVariance;
        out["longWaveSlopeVariance"] = seaStats.longWaveSlopeVariance;
        out["heightRmsM"] = seaStats.heightRmsM;
        out["windFrame"] = anchoredWaves() ? "anchor-east-south" : "scene-xz";
        out["windXMps"] = seaWind[0];
        out["windZMps"] = seaWind[1];
        out["windSpeedMps"] = std::hypot(seaWind[0], seaWind[1]);
        out["windDefaulted"] = defaultSeaWind;
    }
    return out;
}

QJsonObject RayRenderer::cameraReport() const { return describeView(view(), false); }

// One observation of the lens. The legacy address omits roll and
// cannot by itself distinguish two scaled scenes using the same carrier.
QJsonObject RayRenderer::describeView(const CameraSample& v, bool rendered, bool inspect) const {
    using namespace land_math;
    const auto size = v.pixels;
    const auto xyz = [](const QVector3D& a) { return Vec{a.x(),a.y(),a.z()}; };
    const auto array = [](const Vec& a) { return QJsonArray{a[0],a[1],a[2]}; };
    const bool world = v.camera.frame() != nullptr;
    const auto eye = world ? v.camera.world() : xyz(v.camera.position());
    const auto forward = world ? v.camera.worldForward() : xyz(v.camera.forward());
    const auto up = world ? v.camera.worldUp() : xyz(v.camera.up());
    const double film = v.camera.filmScale;
    const auto fov = [](double span) { return 2*std::atan(.5*span)/place_math::degree; };
    QJsonObject result{{"sample",rendered ? "rendered" : "live"}, {"lastRecordedFrame",qint64(v.frame)}, {"scene",m_scenePath}, {"pointer",v.looking ? "look" : "picker"}, {"frame",world ? "world" : "scene"}, {"position",array(eye)},
        {"forward",array(forward)}, {"up",array(up)}, {"target",array(world ? v.camera.worldTarget() : xyz(v.camera.target()))},
        {"pixels",QJsonArray{size.width(),size.height()}}, {"verticalFovDeg",fov(film)},
        {"horizontalFovDeg",fov(film*size.width()/std::max(1,size.height()))}, {"focalLengthMm",24./film},
        {"aperture",v.aperture}, {"focusDistance",v.focus}, {"exposureStops",v.exposure},
        {"navigation",v.journey ? "journey" : v.walking ? (v.flying ? "flight" : "walk") : "camera"}};
    result["displayPixels"] = QJsonArray{m_window->swapChainImageSize().width(), m_window->swapChainImageSize().height()};
    result["scale"] = displayScale();
    result["rayVersion"] = QCoreApplication::applicationVersion();
    result["sceneSerial"] = m_sceneSerial;
    if (v.windTime) result["windTimeSeconds"] = *v.windTime;
    if (v.opticalPieces)
        result["opticalPieces"] = QJsonObject{{"groups", qint64(v.opticalPieces)}, {"triangles", qint64(v.groupedTriangles)}};
    if (m_epochSeconds) result["epochSeconds"] = *m_epochSeconds;
    if (m_sceneEpochSeconds) {
        result["sceneEpochSeconds"] = *m_sceneEpochSeconds;
        result["epochScope"] = !m_ground ? "focus-rotation-preview" : m_lights.directional ? "directional-light-preview" : "primary-light-preview";
    }
    if (rendered) {
        result["timeSeconds"] = v.seconds;
        result["paused"] = v.paused;
        result["distance"] = v.camera.distance();
        result["filmScale"] = film;
        if (world) result["rolled"] = v.camera.rolled();
        else {
            result["azimuth"] = v.camera.azimuth();
            result["elevation"] = v.camera.elevation();
        }
    }
    if (m_land && m_land->planet && (m_ground || m_land->shoreline)) {
        auto terrain = m_land->terrainSettings(nullptr,inspect,&v);
        emissionReport(terrain,v.spectrum);
        result["terrain"] = terrain;
    }
    result["optics"] = v.optics.report(v.opticsSupported);
    result["windscreen"] = v.windscreen.report();
    result["pointerEaseMs"] = v.pointerEaseMs;
    result["spectralMapping"] = v.spectrum.name();
    const auto& requested = rendered ? v.spectrum.request : m_requestedMapping;
    if (!requested.name.isEmpty()) result["requestedSpectralMapping"] = requested.name;
    if (v.spectrum.emission()) {
        result["spectralScope"] = "thermal-emission-only";
        result["emissionWavelengthNm"] = v.spectrum.channels();
    }
    if (!v.spectrum.fallback.isEmpty()) result["spectralFallback"] = v.spectrum.fallback;
    if (!exposureWords().isEmpty())
        result["exposureMode"] = !v.adapts ? "fixed" : v.centered ? "camera" : "eye";
    if (v.cartesian) {
        result["cartesian"] = true;
        // The film scale is a float. Keep both end stops valid when replayed.
        for (const double stop : {5., 500.})
            if (film == float(24./stop)) result["focalLengthMm"] = stop;
        if (!rendered && m_land->crossing) result["progress"] = m_land->crossing->progress();
    } else if (const auto at = rendered ? m_recordedPlace : place()) {
        result["address"] = QString::fromStdString(at->text());
        result["latitudeDeg"] = at->latitude;
        result["longitudeDeg"] = at->longitude;
        result["heightM"] = at->height;
        result["headingDeg"] = at->heading;
        result["pitchDeg"] = at->pitch;
        const auto level = at->right();
        result["rollDeg"] = std::atan2(dot(up,level),dot(up,cross(level,forward)))/place_math::degree;
    }
    if (!rendered && m_picked && *m_picked < guideBodies().size())
        result["picked"] = QString::fromStdString(guideBodies()[*m_picked].name);
    if (const auto* focus = guides::reference(guideBodies())) distant::describeFocus(result,*focus);
    return result;
}

void RayRenderer::navigationOverlay(bool on) {
    if (on) m_navigationClock.start();
    else m_navigationClock.invalidate();
    if (on && !m_hudMode) setHud("minimal");
    m_window->requestUpdate();
}

// Keep timed observer updates and explicit command barriers on the same contract.
QByteArray RayRenderer::observerReport() const {
    const auto live = cameraReport();
    if (live["scene"].toString().isEmpty()) return {};
    QJsonObject pose;
    for (auto k : {"sample","scene","sceneSerial","frame","epochSeconds","sceneEpochSeconds","epochScope",
                   "position","forward","up","focalLengthMm","address","navigation",
                   "optics","windscreen","pointerEaseMs","spectralMapping","requestedSpectralMapping","spectralScope","emissionWavelengthNm","spectralFallback",
                   "cartesian","body","bodyCenter","bodyRadius","metresPerUnit",
                   "latitudeDeg","longitudeDeg","heightM","headingDeg","pitchDeg","rollDeg","terrain"})
        if (live.contains(k)) pose[k] = live[k];
    return QJsonDocument(pose).toJson(QJsonDocument::Compact);
}

// Both the live overlay and the movie use the same lens report as whereami.
static void drawNavigation(guides::Canvas& canvas, const QJsonObject& pose, qint64 ms, int width, int height) {
    const auto n = [](double value,int places){ return QString::number(value,'f',places); };
    const auto pad = [](qint64 value, int places){ return QString::number(value).rightJustified(places,'0'); };
    const auto time = pad(ms/3600000,2)+":"+pad(ms/60000%60,2)+":"+pad(ms/1000%60,2)+"."+pad(ms%1000,3);
    auto code = pose["address"].toString();
    // Abbreviate only the on-screen map revision. The camera log retains its full address.
    const auto map = code.indexOf("-map-");
    const auto at = code.indexOf('@');
    if (map >= 0 && at > map+30)
        code = code.left(map+21) + "..." + code.mid(at);
    if (code.isEmpty()) {
        QStringList xyz;
        for (const auto& p : pose["position"].toArray()) xyz << QString::number(p.toDouble(),'g',7);
        code = "XYZ " + xyz.join(" ");
    }
    const auto label = time + "  " + pose["navigation"].toString() + "  FOV " + n(pose["horizontalFovDeg"].toDouble(),1)
        + (pose.contains("rollDeg") ? "  ROLL " + n(pose["rollDeg"].toDouble(),1) : QString());
    // Stable type size through changes of sign, altitude and focal length.
    const int s = canvas.scale = std::clamp((width-24)/(6*50),1,3);
    const int columns = std::clamp((width-24)/(6*s),1,50);
    QStringList rows;
    for (QString line : {label,code}) {
        while (line.size()>columns) {
            const auto comma = line.lastIndexOf(',',columns-1);
            const auto cut = comma>columns/3 ? comma+1 : columns;
            rows << line.left(cut);
            line.remove(0,cut);
        }
        rows << line;
    }
    double y = height-12.-11*s*rows.size();
    for (int i=0; i<rows.size(); ++i,y+=11*s)
        canvas.text({12.,y},rows[i].toStdString(),i ? guides::White : guides::Accent);
}

// Sample the same deterministic source as the walker's floor. Use a local
// tangent basis so a footprint crosses poles and the date line naturally.
QString RayRenderer::siteSample() const {
    using parametric::Planet;
    QJsonObject terrain;
    if (const auto here = place(); m_ground && m_land && m_land->planet && here) {
        const place_math::Axes axes(*here);
        const auto& planet = *m_land->planet;
        constexpr double radius = 100., cell = 2.;
        const auto toward = m_land->primaryToward();
        const auto sample = [&](double east, double north) {
            const auto point = axes.displaced(east, north, planet.referenceRadius());
            const auto water = planet.water(point,cell,false);
            QJsonObject value{{"groundM",planet.height(point,cell)},{"depthM",water.wet() ? water.depth : 0.}};
            if (east == 0 && north == 0) {
                const int lake = water.wet() ? planet.lakeAt(axes.up, water.level) : -1;
                value["waves"] = m_land->packet.sample(axes,planet.seaLevel(),water,planet.frozenSea(),bool(m_land->sea),lake);
            }
            if (const auto& t = m_land->thermal) {
                const float incidence = std::clamp(float(land_math::dot(land_math::unit(point),toward)),0.f,1.f);
                const float flux = t->base + t->normal * incidence, kelvin = thermalKelvin(flux);
                QJsonObject thermal{{"incidence",incidence},{"fluxWm2",flux},{"temperatureK",kelvin},
                                    {"radianceWm2SrNm",thermalBands(kelvin)}};
                if (m_spectrum.emission()) thermal["emissionRadianceWm2SrNm"] = thermalBands(kelvin,m_spectrum.request.nm);
                value["thermal"] = thermal;
            }
            return value;
        };
        terrain = m_land->terrainSettings(&axes.up,true);
        emissionReport(terrain,m_spectrum);
        if (m_falls) terrain["dynamics"] = m_falls->observations();
        terrain["radiusM"] = radius;
        terrain["cellM"] = cell;
        const auto center = sample(0,0);
        terrain["center"] = center;
        if (m_walking && !m_flying && m_walker && !m_walkWaits) {
            const auto hit = m_walker->support();
            const char* source = hit.source == Walker::Support::Mesh ? "mesh" :
                hit.source == Walker::Support::Safety ? "safety" : hit.source == Walker::Support::Object ? "object" : "none";
            QJsonObject support{{"grounded", m_walker->grounded()}, {"source", source}};
            if (hit.source != Walker::Support::None) support["clearanceM"] = hit.clearance;
            terrain["walkSupport"] = support;
        }
        if (m_land->gas && terrain["primaryEnabled"].toBool()) {
            auto profile = terrain["gas"].toObject();
            const double h = std::max(0.,center["groundM"].toDouble() + center["depthM"].toDouble());
            const double mu = std::clamp(land_math::dot(axes.up,toward),-1.,1.);
            profile["surfaceHeightM"] = h;
            profile["primaryCosine"] = mu;
            profile["primaryTransmission"] = bands(m_land->gas->sunlight(mu,h));
            terrain["gas"] = profile;
        }
        terrain["east"] = sample(radius,0);
        terrain["west"] = sample(-radius,0);
        terrain["north"] = sample(0,radius);
        terrain["south"] = sample(0,-radius);
        if (const auto raw = planet.mapSample(axes.up))
            terrain["heightMap"] = QJsonObject{{"id",QString::fromStdString(raw->revision)},
                                               {"heightM",raw->heightM},{"renderScale",raw->scale}};
    } else {
        if (m_land && m_land->shoreline) terrain = m_land->terrainSettings();
        terrain["none"] = "No spherical terrain in this view.";
        terrain["center"] = QJsonObject{{"waves",SeaPacket::unavailable("unsupported","No spherical terrain.")}};
    }
    return QString::fromUtf8(QJsonDocument(QJsonObject{{"camera",cameraReport()},{"terrain",terrain}})
                             .toJson(QJsonDocument::Compact));
}

QString RayRenderer::whereAmI() const {
    auto sample = describeView(view(),false,true);
    reportDistant(sample);
    return QString::fromUtf8(QJsonDocument(sample).toJson(QJsonDocument::Compact));
}

bool RayRenderer::standpoint(bool on) {
    if (on) {
        auto next = std::make_shared<guides::Standpoint>();
        if (!m_ground || !m_camera.frame() || !next->read(m_scenePath + ".standpoint.json")) return false;
        m_standpoint = std::move(next);
        if (!m_hudMode) return setHud("minimal");
    } else m_standpoint.reset();
    m_window->requestUpdate();
    return true;
}

void RayRenderer::highlight(const QString& name) {
    const auto& bodies = guideBodies();
    m_picked.reset();
    if (!name.isEmpty())
        for (size_t i = 0; i < bodies.size(); ++i)
            if (bodies[i].name == name.toStdString()) { m_picked = i; break; }
    if (m_statsPlate) refreshStats();
    m_window->requestUpdate();
}

QString RayRenderer::guideAt(QPointF at) const {
    if (!m_window->width() || !m_window->height()) return {};
    const auto& bodies = guideBodies();
    const auto size = m_window->swapChainImageSize();
    std::optional<size_t> hit;
    if (m_statsPlate && m_hudMode >= hud::Full)
        hit = m_statsPlate->canvas.hit({at.x()*size.width()/m_window->width(),at.y()*size.height()/m_window->height()});
    if (!hit && !bodies.empty()) {
        const auto forward = m_camera.worldForward(), up = m_camera.worldUp();
        auto ray = forward;
        const auto right = land_math::cross(forward,up);
        for (int i = 0; i < 3; ++i)
            ray[i] += m_camera.filmScale/m_window->height() *
                ((at.x()-m_window->width()*.5)*right[i] + (m_window->height()*.5-at.y())*up[i]);
        const double length = std::sqrt(land_math::dot(ray,ray));
        for (auto& x : ray) x /= length;
        hit = guides::pick(m_camera.world(),ray,bodies,m_visibleGuides,m_ground ? m_camera.frame()->radius : 0.);
    }
    return hit && *hit < bodies.size() ? QString::fromStdString(bodies[*hit].name) : QString();
}

bool RayRenderer::pickGuide(QPointF at, bool select) {
    const auto id = guideAt(at);
    if (select && !id.isEmpty()) selectGuide(id);
    return !id.isEmpty();
}

void RayRenderer::selectGuide(const QString& id) {
    highlight(id);
    qInfo("Ray pick %s", QJsonDocument(QJsonArray{id}).toJson(QJsonDocument::Compact).constData());
}

bool RayRenderer::setHud(const QString& mode) {
    if (mode.isEmpty()) m_hudMode = (m_hudMode + 1) % 4;
    else if (mode == "solid" || mode == "translucent") m_hudSolid = mode == "solid";
    else if (mode == "off") m_hudMode = hud::Off;
    else if (mode == "minimal") m_hudMode = hud::Minimal;
    else if (mode == "full") m_hudMode = hud::Full;
    else if (mode == "maximum") m_hudMode = hud::Maximum;
    else return false;
    updatePlate();
    return true;
}

bool RayRenderer::showStats(bool on) {
    if (on != statsShown()) {
        m_showFigures = on;
        if (on) {
            if (!m_stats) m_stats = std::make_shared<stats::Frames>();
            if (!m_statsForTerminal)
                for (auto& marks : m_marks) marks.clear();
            if (m_timestampPools[0]) createMarkPools();
        } else if (!m_statsForTerminal) m_stats.reset();
        updatePlate();
    }
    emit static_cast<RayWindow*>(m_window)->statsChanged(on);
    return true;
}

void RayRenderer::updatePlate() {
    if (m_hudMode || m_showFigures) {
        if (!m_statsPlate) {
            m_statsPlate = std::make_shared<StatsPlate>();
            m_statsPlate->refresh.callOnTimeout([this] { refreshStats(); });
        }
        m_statsPlate->refresh.start(m_hudMode ? 100 : 250);
        m_statsPlate->rested = false;
        refreshStats();
    } else if (m_statsPlate) {
        if (m_statsPlate->pipeline) m_devFuncs->vkDeviceWaitIdle(m_window->device());
        releaseStatsPlate();
        m_statsPlate.reset();
    }
    if (m_devFuncs) m_window->requestUpdate();
}

void RayRenderer::refreshStats() {
    if (!m_devFuncs || !m_window->isValid() || !m_totalFrames) return;
    auto& p = *m_statsPlate;
    const bool rests = !m_lastFrameTime;
    const auto eye = m_camera.position();
    std::vector<stats::Row> location;
    if (m_hudMode && !m_ground) {
        if (const auto* focus = guides::reference(guideBodies())) {
            const double distance = distant::away(focus->at,m_camera.world()).far;
            location = {{"Focus",focus->name.substr(0,16)},
                {"Diameter",guides::distance(2*focus->radius*focus->focus)},
                {"Altitude",guides::distance((distance-focus->radius)*focus->focus)}};
        }
    }
    const auto position = m_land && m_land->cartesian ? m_camera.world() : RayCamera::Vec{eye.x(), eye.y(), eye.z()};
    auto rows = hud::rows(hud::Mode(m_hudMode), m_ground ? place() : std::nullopt, position,
                          m_land && m_land->journey ? &*m_land->journey : nullptr, m_walking, m_field.room, location,
                          m_land && m_land->crossing ? std::optional(m_land->crossing->progress()) : std::nullopt);
    if (m_hudMode) {
        const auto active = m_spectrum.name();
        rows.push_back({"Spectrum",active.left(20).toStdString()});
        if (m_spectrum.emission()) rows.push_back({"Source","Thermal emission only"});
        if (!m_requestedMapping.name.isEmpty() && m_requestedMapping.name != active)
            rows.push_back({"Requested",m_requestedMapping.name.left(16).toStdString(),true});
        if (!m_spectrum.fallback.isEmpty()) rows.push_back({"Reason",m_spectrum.fallback.toStdString(),true});
    }
    if (m_hudMode == hud::Maximum && m_walking && m_ground && m_land && m_land->regions) {
        // Only inspect an already resolved page. Do not initiate provider
        // work or imply that the item is under the pointer.
        const auto page = m_land->terrainSettings()["surfaceStream"].toObject();
        const auto item = page["nearest"].toObject();
        const auto id = item["id"].toString();
        if (!id.isEmpty()) {
            rows.push_back({"Region nearest",id.right(11).toStdString(),false,true});
            const auto props = item["properties"].toObject();
            const auto form = props["form"].toString().left(15);
            if (!form.isEmpty()) rows.push_back({"Form",form.toStdString()});
            if (props["heightM"].isDouble())
                rows.push_back({"Item height",hud::number(props["heightM"].toDouble(),3) + " m"});
        }
    }
    if (m_hudMode && m_walking) {
        const auto* window = static_cast<RayWindow*>(m_window);
        const auto& gesture = window->gesture();
        const auto look = window->looking();
        rows.push_back({"Mode",look ? "Mouse look" : "Free pointer"});
        if (gesture.timer.isActive())
            rows.push_back({look ? "Release pointer" : "Resume look", gesture.progress(), true});
        else if (m_hudMode >= hud::Full && !travelling()) {
            if (look) {
                rows.push_back({"Free pointer","Esc"});
                if (gesture.controls.button != Qt::RightButton && orbitPivot())
                    rows.push_back({"Orbit target","Right drag"});
            } else {
                if (!guideBodies().empty()) rows.push_back({"Pick object",gesture.controls.name()+" click"});
                rows.push_back({"Resume look",gesture.controls.name()+" click empty"});
            }
        }
        if (m_picked && *m_picked < guideBodies().size()) {
            const auto& body = guideBodies()[*m_picked];
            rows.push_back({"Selected",body.name.substr(0,18),false,true});
            const auto* focus = guides::reference(guideBodies());
            const double metres = focus ? focus->focus : 1.;
            rows.push_back({"Diameter",guides::distance(2*body.radius*metres)});
            rows.push_back({"Range",guides::distance(distant::away(body.at,m_camera.world()).far*metres)});
        }
    }
    if (m_showFigures) {
        const auto newest = m_stats->newest();
        if (!m_hudMode && rests && p.rested && p.newest == newest) return;
        p.rested = rests, p.newest = newest;
        stats::Figures f;
        m_stats->recent(f, rests);
        describe(f);
        p.process.read(f);
        auto extra = stats::rows(f, p.passes);
        if (!rows.empty() && !extra.empty()) extra.front().first = true;
        rows.insert(rows.end(), extra.begin(), extra.end());
    }
    const auto size = m_window->swapChainImageSize();
    auto next = stats::plate(std::move(rows), size.width(), size.height(), m_window->devicePixelRatio());
    auto& pixels = next.page.pixels;
    if (m_hudMode && m_hudSolid) std::replace(pixels.begin(), pixels.end(), stats::Plate::Empty, stats::Plate::Solid);
    if (next.scale == p.now.scale && pixels == p.now.page.pixels) return;
    p.now = std::move(next);
    ++p.version;
    if (rests) m_window->requestUpdate();
}

void RayRenderer::drawStats(VkCommandBuffer cmd, uint32_t width, uint32_t height) {
    auto& p = *m_statsPlate;
    p.canvas.targets.clear();
    const auto& page = p.now.page;
    const int scale = p.now.scale, margin = stats::Plate::margin * scale;
    if (page.pixels.empty() || page.width * scale + 2 * margin > int(width) || page.height * scale + 2 * margin > int(height)) return; // the window has just changed
    const VkDevice dev = m_window->device();
    if (!p.pipeline) {
        createBuffer(StatsPlate::stride * QVulkanWindow::MAX_CONCURRENT_FRAME_COUNT, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, p.buffer, p.memory);
        m_devFuncs->vkMapMemory(dev, p.memory, 0, VK_WHOLE_SIZE, 0, reinterpret_cast<void**>(&p.map));
        const VkBufferDeviceAddressInfo where{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, nullptr, p.buffer};
        p.address = m_vkGetBufferDeviceAddressKHR(dev, &where);
        const VkPushConstantRange range{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(StatsPlate::Push)};
        VkPipelineLayoutCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        info.pushConstantRangeCount = 1, info.pPushConstantRanges = &range;
        if (m_devFuncs->vkCreatePipelineLayout(dev, &info, nullptr, &p.layout) != VK_SUCCESS) qFatal("Failed to create the pipeline layout of the figures");
        p.pipeline = graphicsPipeline(m_window->defaultRenderPass(), p.layout, "present_vertex", "plate_color", Draws::OverWindow);
    }
    const int slot = m_window->currentFrame();
    if ((m_hudMode >= hud::Full || (m_hudMode && (m_standpoint || m_navigationClock.isValid()))) && width >= 320 && height >= 240) {
        if (!p.guidesPipeline) {
            const VkPushConstantRange range{StatsPlate::guideStages, 0, sizeof(StatsPlate::GuidePush)};
            VkPipelineLayoutCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
            info.pushConstantRangeCount = 1, info.pPushConstantRanges = &range;
            if (m_devFuncs->vkCreatePipelineLayout(dev,&info,nullptr,&p.guidesLayout) != VK_SUCCESS) qFatal("Cannot create guide layout");
            p.guidesPipeline = graphicsPipeline(m_window->defaultRenderPass(),p.guidesLayout,"guide_vertex","guide_color",Draws::OverWindow);
        }
        const auto xyz = [](const QVector3D& a) { return guides::Vec{a.x(),a.y(),a.z()}; };
        const bool world = m_camera.frame() != nullptr;
        const guides::View view{world ? m_camera.world() : xyz(m_camera.position()),
                                world ? m_camera.worldForward() : xyz(m_camera.forward()),
                                world ? m_camera.worldUp() : xyz(m_camera.up()),
                                double(width),double(height),double(height)/m_camera.filmScale,
                                m_camera.distance(),world && m_ground,
                                double(page.width*scale + 2*margin),double(page.height*scale + 2*margin),
                                world ? m_camera.frame()->radius : 0.};
        auto& canvas = p.canvas;
        canvas.items.clear();
        canvas.selected = m_picked;
        canvas.scale = std::clamp(scale,1,2);
        if (m_standpoint && view.surface) {
            const bool preview = m_sceneEpochSeconds && m_land;
            const auto toward = preview ? m_land->primaryToward() : guides::Vec{};
            const auto& extra = m_lights.directional;
            const auto second = preview && extra && extra->enabled()
                ? worldDirection(m_land->frame,extra->local) : guides::Vec{};
            m_standpoint->draw(canvas,view,std::clamp(int(std::round(7*m_window->devicePixelRatio())),4,64),
                               preview ? &toward : nullptr, preview && extra ? &second : nullptr);
        }
        if (m_hudMode >= hud::Full) guides::draw(canvas,view,guideBodies(),m_visibleGuides,m_hudMode == hud::Maximum);
        if (m_hudMode && m_navigationClock.isValid()) {
            const auto stamp = movieTime ? movieTime() : -1;
            drawNavigation(canvas,cameraReport(),stamp < 0 ? m_navigationClock.elapsed() : stamp,int(width),int(height));
        }
        const auto offset = (slot+1)*StatsPlate::stride - guides::limit*sizeof(guides::Item);
        if (!canvas.items.empty()) {
            std::memcpy(p.map+offset,canvas.items.data(),canvas.items.size()*sizeof(guides::Item));
            StatsPlate::GuidePush pc{};
            pc.source = p.address+offset;
            pc.w = float(width);
            pc.h = float(height);
            if (m_standpoint && view.surface && !m_standpoint->regions.isEmpty()) {
                const auto at = slot*StatsPlate::stride + StatsPlate::regionOffset;
                if (p.uploaded[slot].lock() != m_standpoint) {
                    std::memcpy(p.map+at,m_standpoint->regions.constData(),guides::Standpoint::bytes);
                    p.uploaded[slot] = m_standpoint;
                }
                pc.regions = p.address+at;
                const auto right = view.right();
                for (int i=0;i<3;++i) {
                    pc.right[i] = float(right[i]);
                    pc.down[i] = float(-view.top[i]);
                    pc.forward[i] = float(view.forward[i]);
                }
            }
            m_devFuncs->vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,p.guidesPipeline);
            m_devFuncs->vkCmdPushConstants(cmd,p.guidesLayout,StatsPlate::guideStages,0,sizeof(pc),&pc);
            m_devFuncs->vkCmdDraw(cmd,6,uint32_t(canvas.items.size()),0,0);
        }
    }
    if (p.written[slot] != p.version) {
        std::copy(page.pixels.begin(), page.pixels.end(), p.map + slot * StatsPlate::stride);
        p.written[slot] = p.version;
    }
    const VkRect2D plate{{int32_t(width) - margin - page.width * scale, margin}, {uint32_t(page.width * scale), uint32_t(page.height * scale)}};
    const StatsPlate::Push push{p.address + slot * StatsPlate::stride, {plate.offset.x, plate.offset.y}, {page.width, page.height}, scale};
    m_devFuncs->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p.pipeline);
    m_devFuncs->vkCmdSetScissor(cmd, 0, 1, &plate);
    m_devFuncs->vkCmdPushConstants(cmd, p.layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
    m_devFuncs->vkCmdDraw(cmd, 3, 1, 0, 0);
}

// What it has on the device. It comes back with the next frame.
void RayRenderer::releaseStatsPlate() {
    if (!m_statsPlate || !m_statsPlate->pipeline) return;
    auto& p = *m_statsPlate;
    const VkDevice dev = m_window->device();
    if (p.guidesPipeline) {
        m_devFuncs->vkDestroyPipeline(dev,p.guidesPipeline,nullptr);
        m_devFuncs->vkDestroyPipelineLayout(dev,p.guidesLayout,nullptr);
        p.guidesPipeline = VK_NULL_HANDLE;
    }
    m_devFuncs->vkDestroyPipeline(dev, p.pipeline, nullptr);
    m_devFuncs->vkDestroyPipelineLayout(dev, p.layout, nullptr);
    m_devFuncs->vkDestroyBuffer(dev, p.buffer, nullptr);
    m_devFuncs->vkFreeMemory(dev, p.memory, nullptr);
    p.pipeline = VK_NULL_HANDLE, p.map = nullptr;
    std::fill(std::begin(p.written), std::end(p.written), 0);
    for (auto& slot : p.uploaded) slot.reset();
}
