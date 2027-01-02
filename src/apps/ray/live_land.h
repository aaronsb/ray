#pragma once
#include "air_tables.h"
#include "cartesian_flight.h"
#include "cloud_map.h"
#include "ground_split.h"
#include "ground_seam.h"
#include "fragments.h"
#include "../../parametric/land/scatter.h"
#include "land_frame.h"
#include "current_packet.h"
#include "regional_sea.h"
#include "journey.h"
#include "world_tree.h"
#include "splat_levels.h"
#include "tile_pages.h"
#include "tile_store.h"
#include "region_cache.h"
#include "../../parametric/land/high_clouds.h"
#include <QTimer>
#include <future>
#include <map>
#include <optional>
#include <unordered_map>
#include <unordered_set>

// A landscape that grows around the camera. Tiles of ground, whole plants
// close by and merged Gaussians further away come from a seed. Threads make
// them, a few reach the GPU in each frame, and a tile stays in place until all
// four that replace it are there.
//
// The land is a flat square or a whole planet. Either way a tile keeps all it
// has relative to its own middle, in the axes of the world, and one transform
// puts it into the scene. World coordinates are doubles.
struct RayRenderer::LiveLand {
    using Land = parametric::Land;
    using Planet = parametric::Planet;
    using Tile = Planet::Tile; // a flat land has face 0 alone
    using Vec = Planet::Vec;
    using Weather = parametric::Weather;
    // Sky holds the heaps, and High all clouds above them.
    enum Kind { Ground, Forest, Sky, High, kinds };
    static bool aloft(Kind k) { return k == Sky || k == High; }
    using Frame = LandFrame;
    struct Plant {
        uint32_t model;
        QVector3D at;
        parametric::Quat turn;
        float scale;
    };
    struct Node : TileStore::Tile {
        Kind kind;
        Planet::Tile tile;
        std::optional<Planet::Tile> fieldHome; // L1 page representing the small meshes of one L0 tile
        bool coast = false;               // of ground: a part lies under the sea and a part does not
        bool missingLeaf = false;         // built without a required placement page
        Vec origin{};
        QVector3D axis[3], lo, hi;        // a box around it, with the second axis up
        std::vector<parametric::GPUVertex> vertices;
        std::unique_ptr<ground_seam::Rim> rim; // displayed boundary, frame thread only
        std::vector<uint32_t> materials;  // of each cell
        std::vector<char> turned;         // cells cut along the other diagonal, which is flatter
        std::vector<Plant> plants;        // trees first, on a tile of level 0
        std::string finishDigest;
        std::string sourceDigest;         // L0 refinement and selection diagnostics
        uint32_t trees = 0, sketched = 0, fieldPieces = 0;
        std::vector<QVector3D> middles;   // of single clouds, in the scene
        SplatLevels splats;
        LevelAsset asset;                 // its center is in the scene
        QVector3D own;                    // the same center from the origin
        PageLayout layout;                // of its Gaussians
        bool stale = false;               // its trees stand where they were before the scene moved
        uint64_t residency = 0; // immutable for the life of the tile
        uint64_t stamp = 0;
        uint64_t seen = 0;                // the last frame that showed it
        float height = 0;                 // about that of its ground, from the tile around it
        float coverContrast = 0; // adjacent changes in the provider's coarse optical area
        float sheetRange = 0; // survey range, inherited by small instances only with a cover layer
        float crownRange = 0; // inherited by trees only with a matching sketch
        uint8_t fade = 0;                 // projected area withheld from the visible pass only
        uint64_t split = 0;               // the frame in which it last gave way to four
        float away = 0, aside = 0;        // from the camera, and measured along the ground
        uint32_t bits() const { return uint32_t(tile.level) | ((tile.x + tile.z) & 1u) << 5; } // for a view of the tiles, see show.h
        QVector3D middle() const { const auto m = (lo + hi) / 2; return m.x() * axis[0] + m.y() * axis[1] + m.z() * axis[2]; }
        float radius() const { return (hi - lo).length() / 2; }
    };

    static constexpr uint32_t groundSlots = ground_split::room, treeSlots = 320, smallSlots = 64, treesEach = Land::mostTrees, anchors = 4096, skySlots = 384, skyEach = Weather::mostClouds;
    // Repartition the same instance buffer for compact, dense patches.
    uint32_t smallEach = Land::mostSmall;
    static constexpr uint32_t smallCapacity = smallSlots * Land::mostSmall;
    static constexpr uint32_t tileSplats = 24000000, tilePages = tileSplats / PageLayout::size; // the Gaussians of all tiles
    static constexpr int side = Land::cells + 1;
    static constexpr uint32_t vertsEach = side * side + 4 * side, trisEach = 2 * Land::cells * Land::cells + 8 * Land::cells;
    static constexpr float treeReach = 700, sketchReach = 1800, smallReach = 230; // whole trees, their models as 10 Gaussians, grass

    // Lays out the slots as meshes and instances. Before the buffers are made.
    // `ball` describes the planet, and without it the land is flat.
    LiveLand(RayRenderer& renderer, int64_t seed, const std::optional<parametric::PlanetSpec>& ball, const std::vector<parametric::Clearing::Box>& clearing, bool zeroCover, const std::string& substance, const std::map<std::string, parametric::Liquid>& liquids, bool windSpeedSet, const std::vector<uint32_t>& models, uint32_t covers);
    // A body of liquid that rays meet: a level surface around the ball, up to
    // `reach` from its middle, or all around for 0. Its shore is where the
    // ground rises above the level. A sea is not among them, because it is
    // colored ground of the tiles, and a pass of its own adds what it mirrors.
    struct Lake { Vec middle; float level, reach; parametric::Liquid liquid; float ior; std::string name; };
    std::vector<Lake> lakes;
    std::optional<parametric::PlanetSpec::SolidFacets> solidFacets;
    bool flowing = false;
    bool hasSeaOptics() const { return sea || solidFacets; }
    std::shared_ptr<const parametric::SurfaceMix> surfaceMix;
    const parametric::FragmentPatch* surfaceFragments() const { return fragmentPatch.get(); }
    std::optional<Lake> sea;  // drawn by a pass of its own, see field/sea.glsl
    const double gravity; // surface acceleration shared by liquid waves and solid objects
    double widest = 0;
    // Cloud drift is reprojected as the eye moves. Keep the wind driving the
    // sea spectrum in the original scene frame across material changes.
    double seaFetchM = 500000;
    std::array<double, 2> seaWind;
    bool defaultSeaWind;
    std::optional<SeaWindSample> shoreline;
    std::shared_ptr<const parametric::WeatherGrid> conditions;
    std::shared_ptr<const parametric::WeatherGrid> skyField;
    RegionalSea regionalSea;
    double seaRms = 0, swellRms = 0;
    std::array<double,2> current{}, flux{};
    bool anchoredWaves() const { return shoreline && shoreline->fetch.valid; }
    WaveClock seaClock() const;
    parametric::Waves::Statistics seaStats, lakeStats;
    void makeWaves();
    QJsonObject terrainSettings(const Vec* radial = nullptr, bool inspect = false, const CameraSample* sample = nullptr) const;
    Vec primaryToward() const;
    parametric::Waves seaWaves;
    parametric::Waves waves; // on all lakes
    Vec wavesFrom{};         // their phases count from here, near the camera
    SeaPacket packet;
    static constexpr uint32_t mostWaves = SeaPacket::mostWaves;
    static constexpr VkDeviceSize lakeBytes = (SeaPacket::wordCount + current_packet::maxWords) * sizeof(float);
    const std::vector<float>& lakeWords(QVector3D eye); // as in field/lakes.glsl
    ~LiveLand();
    void createBuffers();
    void releaseBuffers(); // tiles go too, and come back with the next frame
    // Choose tiles for this view, and bring new ones to the GPU.
    // On a planet the scene moves along with the camera, so that numbers stay
    // small and up is up.
    void update(VkCommandBuffer cmd, QVector3D eye, bool restoringWalk);
    void relocate(VkCommandBuffer cmd, const Vec& at);
    // The camera or the sun of the renderer was just set from the scene file.
    void cameraFromStart(const Frame::Vec* eye = nullptr); // eye: its place in the scene file
    // Where the camera is on a planet, and a jump to another place with the next
    // frame. False when the scene has to stay where it is. The remark says why, or
    // what to know about the place.
    bool movingToPlace() const { return going.has_value(); }
    static bool coverWavelets();
    bool movable() const; // the origin can follow the camera
    std::optional<Place> place() const;
    std::optional<Spot> spot() const;
    bool showingHome() const;
    Vec camera() const; // on the planet, and it may have moved since the last frame
    float lensContact() const; // local liquid exposure, 0 (dry) to 1 (immersed)
    bool go(const Place& to, std::string* remark, bool ease = false, bool surface = false);
    std::optional<Journey> journey;
    std::optional<CartesianFlight> crossing;
    bool canonicalFrame = false; // the scene has no geographic datum
    bool cartesian = false; // also true for an explicit Cartesian flight
    void begin(CartesianFlight flight);
    void fly(double seconds);
    void sunFromStart();
    float height(float x, float z) const;
    float floorAt(float x, float y, float z) const;
    bool busy() const { return pending || !maps.empty() || !nearWork.empty() || recoverRegion.valid() || refreshedLeaf.valid(); }
    // For a display: tiles that are not there yet, and what they all take.
    int waiting() const { return pending; }
    const TileStore* tiles() const { return store.get(); } // absent in a frame without ground
    bool vegetated() const { return !models.empty(); }
    QVector3D heading() const { return soon.forward; } // where the view is turning to
    uint32_t treeBase(const Node& n) const { return firstTree + uint32_t(n.slot) * treesEach; }
    bool smallInstance(uint32_t i) const { return i >= firstSmall && i - firstSmall < smallCapacity; }
    uint32_t smallBase(const Node& n) const { return firstSmall + uint32_t(n.small) * smallEach; }
    // Gaussians of a tile move with an instance that no ray meets.
    uint32_t anchor(const Node& n) const { return firstAnchor + uint32_t(n.slot); }
    QVector3D middle(const Node& n) const { return frameOf(n).toScene(n.origin) + frameOf(n).turned(wide(n.middle())); }
    uint32_t skyBase(const Node& n) const { return firstSky + uint32_t(n.slot) * skyEach; }
    const Frame& frameOf(const Node& n) const { return aloft(n.kind) ? sky : frame; }
    uint32_t groundBase(const Node& n) const { return firstGround + uint32_t(n.slot); }
    struct FragmentGroup {
        fragments::Projection projection;
        uint32_t instance, count;
        bool wanted = false;
    };
    struct FragmentTile {
        uint64_t bit;
        std::vector<FragmentGroup> groups;
    };
    const FragmentTile* fragmentsOn(const Node& n) const {
        if (fragmentTiles.empty() || n.tile.level) return nullptr;
        const auto it = fragmentTiles.find(keyOf(Ground, n.tile));
        return it == fragmentTiles.end() ? nullptr : &it->second;
    }
    // The part of a buffer that holds the Gaussians of tiles.
    void lend(SplatLevels::Splat* to, uint32_t first, uint32_t count);

    RayRenderer& r;
    Land land;
    std::optional<parametric::PlanetSpec::Thermal> thermal;
    bool radiusExplicit = false;
    std::optional<AirTables> gas; // retained to inspect the actual uploaded transmittance
    std::shared_ptr<RegionCache> regions;
    struct Selection : RegionCache::Selection {
        Vec eye{}, forward{}, up{};
        float film=0;
        QSize pixels;
    };
    std::unique_ptr<Selection> selection;
    std::future<void> recoverRegion;
    std::future<std::unique_ptr<Node>> refreshedLeaf;
    std::optional<Planet::Tile> openingHome, recoveryHome, approachHome;
    // A restored walker may be under a cloud whose shadow has not
    // reached the GPU yet. Follow the local light path through map handoff.
    QVector3D openingSun;
    bool openingSkyPending = false, nextSkyReady = false, openingSkyReady = false;
    uint64_t retiredRegions = 0;
    std::optional<Planet> planet; // instead of the flat land
    bool cloudless = false; // explicit zero cover excludes file clouds as well
    std::optional<Weather> weather;
    std::optional<parametric::HighClouds> high; // where the weather has all kinds
    std::array<uint32_t, Weather::substances> rows{}; // of its substances in the table of suspensions
    uint32_t heaps = 0; // the row of the low clouds
    Frame frame, start, placement;
    std::vector<parametric::Transform> authored;
    void placeAuthored(const Frame& to);
    Frame sky;           // of the clouds, as they were at skyTime
    double skyTime = 0;  // since then the shader moves them
    std::vector<Node*> shown[kinds];
    std::vector<std::pair<const Node*, float>> sheetShadows;
    std::vector<Node*> blending; // resident parents used only by the visible pass
    std::optional<uint32_t> gaussianAnchor; // for an authored cloud file without a ground cover instance
    uint32_t others = 0; // instances of the scene itself, which come first
    bool tryWideMaps(WorldTree& tree, void*& data);
    bool mapsPublished() const { return mappedAt && mappedAt == now; }
    bool changed = false; // other tiles or maps than in the last frame
    bool replanted = false; // among them some that rays meet
    bool late = false; // and some close by that should have been there before

  private:
    std::shared_ptr<const parametric::FragmentPatch> fragmentPatch;
    std::map<uint64_t, FragmentTile> fragmentTiles;
    // Each occupied L0 tile owns one bit. Ancestors know all their
    // descendants, so visiting a node never scans individual fragments.
    std::unordered_map<uint64_t, uint64_t> fragmentDescendants;
    uint64_t wantedTiles = 0;
    uint32_t fragmentsAccepted = 0, fragmentsWanted = 0, fragmentGroups = 0;
    int fragmentSplits = 0;
    void chooseFragments();
    bool refineForFragments(const Node& n);
    void buildFragments();
    std::vector<uint32_t> models, coverMaterial;
    std::vector<bool> isSmall, flexible;
    Vec standWind{};
    float tipLean = 0;
    void prepareBlades();
    std::unordered_set<uint64_t> occupiedForest; // explicit patch leaves and ancestors
    static Vec wide(QVector3D v) { return {v.x(), v.y(), v.z()}; }
    uint32_t firstAnchor = 0, firstSky = 0;
    uint32_t firstMesh = 0, firstGround = 0, firstTree = 0, firstSmall = 0;
    // RAY_TREES_LATE is for tests: whole trees show only after so many frames in
    // which nothing else came, so that a view rests on bare ground.
    bool holdsTrees = false;
    uint64_t othersCame = 0;
    uint64_t now = 0, stamps = 0; // frames so far
    int pending = 0;
    Focus focus, soon;         // the view, and where it is turning to
    QVector3D trail;           // the direction of view, following with a delay
    QElapsedTimer sinceFrame;
    float reach = treeReach; // of whole trees, less when there are too many
    float extra = 1;         // of what the focus and the lens add, less when there is no room
    float coasts = 1;        // of what the lines of coasts ask for, less when ground has no slots left
    float lens = 1;          // how much closer the picture brings things than an ordinary one

    void make(Node& n) const;
    void weigh(Node& n) const;

    static uint64_t keyOf(Kind kind, const Tile& t) { return uint64_t(kind) << 62 | uint64_t(t.face) << 59 | uint64_t(t.level) << 54 | uint64_t(t.x) << 27 | uint64_t(t.z); }
    static Node& node(TileStore::Tile& t) { return static_cast<Node&>(t); }
    Node& want(Kind kind, const Tile& tile, const Node* parent = nullptr);
    void rank(Node& n) const;
    bool splits(Node& n) const;
    ground_split::View view() const;
    std::pair<int, bool> groundAsked() const;
    float closer(const Node& n, bool hold) const;
    float forestRange(const Node& n, bool hold) const;
    float magnified(const QVector3D& d, float radius) const;
    float magnified(const Node& n) const;
    bool hidden(const Tile& tile, const Vec& from, Kind kind) const; // below the horizon
    void makeSky(Node& n) const;
    void pack(Node& n, std::map<uint32_t, std::vector<SplatLevels::Piece>>& pieces, const std::vector<QVector3D>& ground = {}) const; // ground: the points of a tile of forest
    void placeClouds(VkCommandBuffer cmd, Node& n);
    void visit(Node& n, float shadowShare = 1);
    void stitch(VkCommandBuffer cmd);
    void place(VkCommandBuffer cmd, Node& n);
    void plantSmall(VkCommandBuffer cmd, Node& n);
    void plantAll(VkCommandBuffer cmd, Node& n);
    void wantGrass();
    void wantFields(std::vector<std::pair<Node*, Node*>>& fields);
    std::map<uint64_t, std::pair<Tile, uint64_t>> recentFields; // visited homes and their last close frame
    bool lacking() const;
    void plant(VkCommandBuffer cmd, uint32_t base, const Node& n, uint32_t from, uint32_t count);
    parametric::Transform placed(const Node& n, const Plant& p, const Frame& in) const;
    parametric::Transform placed(const Node& n, const Frame& in) const;

    // Ground is built into the hierarchies that the slots had from the start.
    parametric::GPUVertex* vertexMap = nullptr;
    parametric::GPUTriangle* triangleMap = nullptr;
    uint32_t* indexMap = nullptr;
    VkBuffer index{}, scratch{};
    VkDeviceMemory indexMemory{}, scratchMemory{};
    VkDeviceAddress vertexAddress = 0, indexAddress = 0, scratchAddress = 0;
    VkDeviceSize scratchEach = 0;
    std::vector<Node*> rebuilt;
    void rebuild(VkCommandBuffer cmd);

    SplatLevels::Splat* splatMap = nullptr;
    uint32_t firstPage = 0; // where their part of that buffer begins
    void fill(Node& n);

    // The maps of canopy and shadow follow the camera.
    std::vector<std::future<void>> maps;
    QVector3D eye;
    Vec mapped{}, eyeWorld{}, eyeSky{};
    Vec windAxis{};
    double windTurn = 0;       // radians per second
    Frame nextSky;
    double nextSkyTime = 0;
    bool nextClouds = false;   // the maps in work have new clouds
    Vec cloudsMapped{};
    float cloudReach = 0;
    // Each model in at most 200 Gaussians, and in at most 2,000 for the near map,
    // whose cells show more.
    std::vector<std::vector<SplatLevels::Splat>> cloudSketches[2];
    std::vector<QVector3D> cloudMiddles;
    struct Cast { const SplatLevels::Splat* first; uint32_t count; parametric::Transform at; float share = 1; };
    std::vector<Cast> casting(const Frame& in) const;
    // Those whose shade may fall on the near map, or on all of it if it is not given.
    std::vector<Cast> casting(const Frame& in, bool close, const QVector3D* sun, const cloud_map::Grid* grid) const;
    static constexpr int cloudSide = 2048, softSide = 256; // cloudCells and softCells of field/clouds.glsl
    static constexpr float nearLeast = 6144;               // meters to each side, for cells of 12 m
    // How the maps lie in the buffer that threads draw them into.
    static constexpr VkDeviceSize cloudStart = WorldTree::shadeBytes + 16 + VkDeviceSize(WorldTree::canopySide) * WorldTree::canopySide * 16 + WorldTree::hillBytes;
    static constexpr VkDeviceSize cloudBytes = 16 + (VkDeviceSize(cloudSide) * cloudSide + softSide * softSide) * 16 + WorldTree::farBytes, nearSpare = cloudStart + cloudBytes;
    VkDeviceSize stagingBytes() const { return cloudStart + (weather ? cloudBytes + WorldTree::nearBytes : 0); }
    static std::vector<cloud_map::Drop> dropsOf(const std::vector<Cast>& clouds, size_t first, size_t step, const cloud_map::Light& light, const cloud_map::Grid& grid, float reach);
    void fillClouds(const std::vector<Cast>& clouds, QVector3D around, QVector3D sun, float reach, char* to);
    // A finer map around the eye, for the shade on land and water. It comes with
    // each new map of clouds, and between two of them it moves with the eye, by
    // whole cells. So a place on both keeps its light.
    void fillPatch(const std::vector<Cast>& clouds, QVector3D sun, const cloud_map::Grid& grid, char* to, int side);
    cloud_map::Grid nearGrid(const Frame& in, QVector3D around, QVector3D sun);
    void refreshNear(VkCommandBuffer cmd);
    Vec nearAnchor{};          // where its cells count from, a place among the clouds
    Vec nearMapped{};          // where the eye was among them
    float nearCell = 0, nearReach = 0; // none from high up
    std::vector<std::future<void>> nearWork; // one at most
    bool dropNear = false;     // that one is for another place
    uint64_t nearAt = 0;       // the frame it was copied in
    QElapsedTimer nearSince;   // when the last one was asked for
    std::atomic<float> nearTook{0}; // milliseconds on its thread, with the finer level
    bool nearClose = true;     // it has that level
    uint64_t mappedAt = 0, cloudMapAt = 0; // frames when the respective maps were published
    // One source tile per diagnostic run. Only one map job can be in flight.
    struct ShadeTrace {
        Tile home;
        uint64_t submitted = 0;
        int level = -1;
        bool local = false, wide = false;
    };
    std::optional<ShadeTrace> shadeTrace;
    const Node* tracedPage() const;
    bool dropMaps = false;     // those in work are for another place
    bool again = false;        // new maps are due, whatever the camera does
    std::optional<Place> going;
    std::string body;          // its name in an address
    void arrive(VkCommandBuffer cmd);
    float mappedWide = 0;
    float mappedCover = 0; // supported radius of the last directional shadow map
    std::optional<uint64_t> coarseHome; // one missing leaf at the shadow map centre
    bool mappedEarly = false; // tiles were still missing
    QVector3D mappedSun, cloudSun;
    VkBuffer spare{};
    VkDeviceMemory spareMemory{};
    char* spareMap = nullptr;
    Frame next; // that the maps in work are for
    void waitForMaps();
    Frame frameForEye(bool held) const;
    void refreshMaps(VkCommandBuffer cmd, bool first);
    void copyMaps(VkCommandBuffer cmd, VkBuffer to, const std::vector<VkBufferCopy>& parts);
    void move(VkCommandBuffer cmd, const Frame& to);
    void turnSun(const Frame& from, const Frame& to);
    void moveSky(VkCommandBuffer cmd);
    uint32_t standingCount(const Node& n) const;
    std::vector<WorldTree::Placed> standing(const Frame& in) const;
    void fillHills(const std::vector<const Node*>& ground, const Frame& in, QVector3D around, QVector3D sun, float* to) const;
    float trade = 0; // whether a tile in view gives way to one that looks so many times as large
    std::unique_ptr<QTimer> idle; // looks at the memory while no frame is drawn
    uint64_t idleSince = 0;       // the frame that was the last when it looked before
    std::unique_ptr<TileStore> store; // last, since its threads read what stands above
};
