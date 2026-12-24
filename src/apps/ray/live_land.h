#pragma once
#include "ground_split.h"
#include "land_frame.h"
#include "place.h"
#include "world_tree.h"
#include "splat_levels.h"
#include "tile_pages.h"
#include "../../parametric/land/high_clouds.h"
#include <atomic>
#include <condition_variable>
#include <future>
#include <map>
#include <mutex>
#include <optional>
#include <thread>
#include <unordered_map>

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
    struct Node : TilePages::Guest {
        Kind kind;
        Tile tile;
        std::atomic<bool> made{false};
        std::atomic<float> urgency{0};    // how large it looks from here, roughly
        bool coast = false;               // of ground: a part lies under the sea and a part does not
        Vec origin{};
        QVector3D axis[3], lo, hi;        // a box around it, with the second axis up
        std::vector<parametric::GPUVertex> vertices;
        std::vector<uint32_t> materials;  // of each cell
        std::vector<char> turned;         // cells cut along the other diagonal, which is flatter
        std::vector<Plant> plants;        // trees first, on a tile of level 0
        uint32_t trees = 0;
        std::vector<QVector3D> middles;   // of single clouds, in the scene
        int slot = -1, small = -1;        // of ground, trees or an anchor, and of small plants
        SplatLevels splats;
        LevelAsset asset;                 // its center is in the scene
        QVector3D own;                    // the same center from the origin
        PageLayout layout;                // of its Gaussians
        uint64_t stamp = 0;
        uint64_t seen = 0;                // the last frame that showed it
        float height = 0;                 // about that of its ground, from the tile around it
        uint64_t split = 0;               // the frame in which it last gave way to four
        float away = 0, aside = 0;        // from the camera, and measured along the ground
        uint32_t bits() const { return uint32_t(tile.level) | ((tile.x + tile.z) & 1u) << 5; } // for a view of the tiles, see show.h
        QVector3D middle() const { const auto m = (lo + hi) / 2; return m.x() * axis[0] + m.y() * axis[1] + m.z() * axis[2]; }
        float radius() const { return (hi - lo).length() / 2; }
    };

    static constexpr uint32_t groundSlots = ground_split::room, treeSlots = 320, smallSlots = 64, treesEach = Land::mostTrees, smallEach = 1640, anchors = 4096, skySlots = 384, skyEach = Weather::mostClouds;
    static constexpr int side = Land::cells + 1;
    static constexpr uint32_t vertsEach = side * side + 4 * side, trisEach = 2 * Land::cells * Land::cells + 8 * Land::cells;
    static constexpr float treeReach = 700, sketchReach = 1800, smallReach = 230; // whole trees, their models as 10 Gaussians, grass

    // Lays out the slots as meshes and instances. Before the buffers are made.
    // `ball` describes the planet, and without it the land is flat.
    LiveLand(RayRenderer& renderer, int64_t seed, const std::optional<parametric::PlanetSpec>& ball, const std::vector<parametric::Clearing::Box>& clearing, const Weather::Look& look, const std::map<std::string, parametric::Liquid>& liquids, const std::vector<uint32_t>& models, uint32_t covers);
    // A body of liquid that rays meet: a level surface around the ball, up to
    // `reach` from its middle, or all around for 0. Its shore is where the
    // ground rises above the level. A sea is not among them, because it is
    // colored ground of the tiles, and a pass of its own adds what it mirrors.
    struct Lake { Vec middle; float level, reach; parametric::Liquid liquid; float ior; };
    std::vector<Lake> lakes;
    std::optional<Lake> sea;  // drawn by a pass of its own, see field/sea.glsl
    parametric::Waves seaWaves;
    parametric::Waves waves; // on all lakes
    Vec wavesFrom{};         // their phases count from here, near the camera
    static constexpr uint32_t mostWaves = 48;
    static constexpr VkDeviceSize lakeBytes = 32 + 9 * 48 + 32 + 2 * mostWaves * 16;
    std::vector<float> lakeWords(QVector3D eye); // as in field/lakes.glsl
    ~LiveLand();
    void createBuffers();
    void releaseBuffers(); // tiles go too, and come back with the next frame
    // Choose tiles for this view, and bring new ones to the GPU.
    // On a planet the scene moves along with the camera, so that numbers stay
    // small and up is up.
    void update(VkCommandBuffer cmd, QVector3D eye);
    // The camera or the sun of the renderer was just set from the scene file.
    void cameraFromStart();
    // Where the camera is on a planet, and a jump to another place with the next
    // frame. False when the scene has to stay where it is. The remark says why, or
    // what to know about the place.
    std::optional<Place> place() const;
    std::optional<Spot> spot() const;
    bool go(const Place& to, std::string* remark);
    void sunFromStart();
    float height(float x, float z) const;
    bool busy() const { return pending || !maps.empty(); }
    // For a display, without the lock: tiles that are not there yet, and threads.
    int waiting() const { return pending; }
    int working() const { return making.load(std::memory_order_relaxed); }
    size_t workers() const { return threads.size(); }
    QVector3D heading() const { return soon.forward; } // where the view is turning to
    uint32_t treeBase(const Node& n) const { return firstTree + uint32_t(n.slot) * treesEach; }
    uint32_t smallBase(const Node& n) const { return firstSmall + uint32_t(n.small) * smallEach; }
    // Gaussians of a tile move with an instance that no ray meets.
    uint32_t anchor(const Node& n) const { return firstAnchor + uint32_t(n.slot); }
    QVector3D middle(const Node& n) const { return frameOf(n).toScene(n.origin) + frameOf(n).turned(wide(n.middle())); }
    uint32_t skyBase(const Node& n) const { return firstSky + uint32_t(n.slot) * skyEach; }
    const Frame& frameOf(const Node& n) const { return aloft(n.kind) ? sky : frame; }
    uint32_t groundBase(const Node& n) const { return firstGround + uint32_t(n.slot); }
    // The part of a buffer that holds the Gaussians of tiles.
    void lend(SplatLevels::Splat* to, uint32_t first, uint32_t count);

    RayRenderer& r;
    Land land;
    std::optional<Planet> planet; // instead of the flat land
    std::optional<Weather> weather;
    std::optional<parametric::HighClouds> high; // where the weather has all kinds
    std::array<uint32_t, Weather::substances> rows{}; // of its substances in the table of suspensions
    uint32_t heaps = 0; // the row of the low clouds
    Frame frame, start;
    Frame sky;           // of the clouds, as they were at skyTime
    double skyTime = 0;  // since then the shader moves them
    std::vector<Node*> shown[kinds];
    uint32_t others = 0; // instances of the scene itself, which come first
    bool changed = false; // other tiles than in the last frame
    bool replanted = false; // among them some that rays meet
    bool late = false; // and some close by that should have been there before

  private:
    std::vector<uint32_t> models, coverMaterial;
    std::vector<bool> isSmall;
    static Vec wide(QVector3D v) { return {v.x(), v.y(), v.z()}; }
    uint32_t firstAnchor = 0, firstSky = 0;
    uint32_t firstMesh = 0, firstGround = 0, firstTree = 0, firstSmall = 0;
    std::unordered_map<uint64_t, std::unique_ptr<Node>> nodes[kinds];
    std::vector<Node*> groundOwner, treeOwner, smallOwner, anchorOwner, skyOwner;
    uint64_t now = 0, stamps = 0; // frames so far
    int pending = 0;
    Focus focus, soon;         // the view, and where it is turning to
    QVector3D trail;           // the direction of view, following with a delay
    QElapsedTimer sinceFrame;
    float reach = treeReach; // of whole trees, less when there are too many
    float extra = 1;         // of what the focus and the lens add, less when there is no room
    float coasts = 1;        // of what the lines of coasts ask for, less when ground has no slots left
    float lens = 1;          // how much closer the picture brings things than an ordinary one

    std::vector<std::thread> threads;
    std::atomic<int> making{0}; // threads that have a tile in work
    std::mutex lock;
    std::condition_variable wake, done;
    std::vector<Node*> jobs;
    bool stop = false;
    void work();
    void make(Node& n) const;

    Node& want(Kind kind, const Tile& tile, const Node* parent = nullptr);
    void rank(Node& n) const;
    bool splits(Node& n) const;
    ground_split::View view() const;
    std::pair<int, bool> groundAsked() const;
    float closer(const Node& n) const;
    float magnified(const QVector3D& d, float radius) const;
    float magnified(const Node& n) const;
    bool hidden(const Tile& tile, const Vec& from, Kind kind) const; // below the horizon
    void makeSky(Node& n) const;
    void pack(Node& n, std::map<uint32_t, std::vector<SplatLevels::Piece>>& pieces) const;
    void placeClouds(VkCommandBuffer cmd, Node& n);
    void visit(Node& n);
    bool place(VkCommandBuffer cmd, Node& n);
    void plant(VkCommandBuffer cmd, uint32_t base, const Node& n, uint32_t from, uint32_t count);
    parametric::Transform placed(const Node& n, const Plant& p, const Frame& in) const;
    parametric::Transform placed(const Node& n, const Frame& in) const;
    int take(std::vector<Node*>& owners, int Node::* slot, Node& n);
    void drop(Node& n);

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
    TilePages room;    // of that buffer
    std::vector<TilePages::Guest*> wanted; // that found no place in it in this frame
    bool store(Node& n);
    int makeRoom();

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
    std::vector<std::vector<SplatLevels::Splat>> cloudSketches; // a few hundred for each model
    std::vector<QVector3D> cloudMiddles;
    struct Cast { const SplatLevels::Splat* first; uint32_t count; parametric::Transform at; };
    std::vector<Cast> casting(const Frame& in) const;
    static void fillClouds(const std::vector<Cast>& clouds, QVector3D around, QVector3D sun, float reach, char* to);
    uint64_t mappedAt = 0;
    bool dropMaps = false;     // those in work are for another place
    std::optional<Place> going;
    std::string body;          // its name in an address
    bool movable() const;      // nothing holds the scene to its start
    Vec camera() const;        // on the planet, and it may have moved since the last frame
    void arrive(VkCommandBuffer cmd);
    bool mappedEarly = false; // tiles were still missing
    QVector3D mappedSun, cloudSun;
    VkBuffer spare{};
    VkDeviceMemory spareMemory{};
    char* spareMap = nullptr;
    Frame next; // that the maps in work are for
    void refreshMaps(VkCommandBuffer cmd, bool first);
    void move(VkCommandBuffer cmd, const Frame& to);
    void recast(const Frame& from, const Frame& to, const Vec& eyeAt);
    void turnSun(const Frame& from, const Frame& to);
    void moveSky(VkCommandBuffer cmd);
    std::vector<WorldTree::Placed> standing(const Frame& in) const;
    void fillHills(const std::vector<const Node*>& ground, const Frame& in, QVector3D around, QVector3D sun, float* to) const;
};
