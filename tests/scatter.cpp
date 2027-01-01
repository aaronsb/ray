#include "land/planet.h"
#include "scene/scene_loader.h"
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <cstdio>
#include <fstream>

using namespace parametric;

#define CHECK(expr) do { if (!(expr)) return fprintf(stderr, "Failed at line %d: %s\n", __LINE__, #expr), 1; } while (0)

int main() {
    // A raised corner changes the displayed diagonal. Contact must
    // match both triangles, including where the older sampler cuts a ridge.
    Planet::Ground ridge{};
    ridge.origin = {0, Planet::radius, 0};
    constexpr int c = Planet::cells + 1, d = c + 1;
    ridge.point.resize(d + 1);
    ridge.height.resize(d + 1);
    ridge.point[d][1] = ridge.height[d] = 4;
    CHECK(ridge.heightAt(.5, .5) == 1);
    CHECK(ridge.contact(.5, .5).point[1] == 0);
    CHECK(ridge.contact(1.5, 1.5).height == 2);
    ridge.point[c][1] = ridge.height[c] = 6;
    CHECK(ridge.contact(1.5, .5).height == 1);
    CHECK(ridge.contact(.5, 1.5).point[1] == 4);
    QTemporaryDir dir;
    CHECK(dir.isValid());
    const auto base = dir.path().toStdString() + "/", path = base + "patch.json";
    const auto save = [&](QJsonArray list, QJsonValue policy = QJsonValue::Undefined, QJsonValue prototypes = QJsonValue::Undefined) {
        const QJsonObject object{{"version", 1}, {"id", "site"}, {"instances", list}, {"smallPolicy", policy}, {"prototypes", prototypes}};
        std::ofstream(path) << QJsonDocument(object).toJson(QJsonDocument::Compact).toStdString();
    };
    const auto refused = [&](QJsonArray list, QJsonValue policy = QJsonValue::Undefined, QJsonValue prototypes = QJsonValue::Undefined) {
        save(list, policy, prototypes);
        try { readScatter(path); } catch (const std::runtime_error&) { return true; }
        return false;
    };
    const auto up = Planet::start;
    const double latitude = std::atan2(up[1], std::hypot(up[0], up[2])) * 180 / M_PI, longitude = std::atan2(up[0], up[2]) * 180 / M_PI;
    const QJsonObject tree{{"model","aspen"}, {"variant",1}, {"id","b"}, {"latitudeDeg",latitude},
                           {"longitudeDeg",longitude}, {"scale",.8}, {"turnDeg",11}};
    auto grass = tree;
    grass["id"] = "a";
    grass["model"] = "grass";
    CHECK(refused({tree, tree}));
    const auto bad = [&](const char* key, QJsonValue v) {
        auto item = tree;
        item[key] = v;
        return refused({item});
    };
    CHECK(bad("model","unknown") && bad("variant",3) && bad("variant",.5) && bad("id",""));
    CHECK(bad("latitudeDeg",-91) && bad("longitudeDeg",181) && bad("scale",.001) && bad("turnDeg","0"));
    QJsonArray dense;
    for (int i = 0; i <= Land::mostTrees; ++i) {
        auto item = tree;
        item["id"] = QString::number(i);
        dense.push_back(item);
    }
    CHECK(refused(dense) && refused(dense, "sample"));
    CHECK(refused({grass}, "thin") && refused({grass}, true) && refused({grass}, QJsonValue::Null));
    auto extra = grass;
    extra["model"] = "sward";
    extra["secondary"] = true;
    auto canopy = tree;
    canopy["secondary"] = true;
    CHECK(refused({extra}) && refused({extra}, "sample") && refused({canopy}, "layered"));
    auto invalid = grass;
    invalid["secondary"] = true;
    CHECK(refused({invalid}, "sample"));
    auto meadow = extra;
    meadow["model"] = "tall-grass";
    CHECK(refused({meadow}, "sample"));
    save({meadow}, "layered");
    CHECK(readScatter(path)->meadow);
    {
        PlanetSpec field;
        field.scatter = readScatter(path);
        const auto world = planetOf(field);
        for (int level : {3, ScatterPatch::fieldLevel, ScatterPatch::fieldLevel + 1}) {
            const auto tile = Planet::under(up, level);
            CHECK(world.plants(world.surface(tile, true)).size() == (level <= ScatterPatch::fieldLevel ? 1 : 0));
        }
    }
    save({extra}, "layered");
    CHECK(!readScatter(path)->meadow);
    save({grass, tree});
    const std::string scene = R"((planet (seed 1) (scatter "patch.json")))";
    SceneData missing;
    std::string error;
    CHECK(!SceneLoader::loadString(scene, missing, base, &error) && error.find("plants.inc") != std::string::npos);
    std::ofstream(base + "covers.mtl") << "newmtl plain\nKd 1 1 1\n";
    std::ofstream(base + "covers.obj") << "mtllib covers.mtl\nusemtl plain\nv 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";
    std::string meshes = R"((obj-mesh covers "covers.obj"))";
    {
        const auto mixPath = base + "surface.json";
        const auto saveMix = [&](const QJsonObject& mix) {
            std::ofstream(mixPath) << QJsonDocument(mix).toJson(QJsonDocument::Compact).toStdString();
        };
        const QJsonObject field{{"version",1}, {"id","soil-2"}, {"latitudeDeg",23.5}, {"longitudeDeg",-103.8},
                                {"widthM",176}, {"side",2}, {"rg8","AP8BAgMECf4="}};
        saveMix(field);
        SceneData bare, invalidGround;
        CHECK(SceneLoader::loadString(meshes + R"((planet (seed 1) (bare .2 .2 .2) (surface-mix "surface.json")))", bare, base, &error));
        CHECK(!bare.planetSpec.scatter && !bare.planetSpec.fragments && bare.planetSpec.surfaceMix);
        CHECK(!SceneLoader::loadString(R"((planet (seed 1) (ground off) (surface-mix "surface.json")))", invalidGround, base, &error));
        CHECK(error.find("surface-mix needs ground") != std::string::npos);
        const auto reject = [&](const char* key, QJsonValue value) {
            auto object = field;
            object[key] = value;
            saveMix(object);
            try { readSurfaceMix(mixPath); } catch (const std::runtime_error&) { return true; }
            return false;
        };
        CHECK(reject("version",2) && reject("extra",1) && reject("id","") && reject("widthM",0) && reject("widthM",1025));
        CHECK(reject("latitudeDeg",91) && reject("longitudeDeg",-181) && reject("side",1) && reject("side",2.5));
        CHECK(reject("side",3) && reject("side",1026) && reject("rg8","AP8BAgMECf4") && reject("rg8","AP8BAgMECf5="));
        CHECK(reject("rg8","AP8B AgMECf4=") && reject("rg8","AP8BAgMECf4=????") && reject("rg8",QJsonValue::Undefined));
        // The resource persists with the loaded scene after unrelated file changes.
        const auto& mix = *bare.planetSpec.surfaceMix;
        CHECK(mix.id == "soil-2" && mix.widthM == 176 && mix.latitudeDeg == 23.5 && mix.longitudeDeg == -103.8 && mix.side == 2);
        CHECK(mix.rg8 == std::vector<uint8_t>({0,255,1,2,3,4,9,254}));
    }
    {
        const QJsonObject prototype{{"model","reed-A_2"}, {"variant",1}, {"heightM",1}, {"trunkRadiusM",0}, {"flexible",true}};
        const QJsonArray declarations{prototype};
        auto reed = grass;
        reed["model"] = "reed-A_2";
        reed["secondary"] = true;
        const auto reject = [&](const char* key, QJsonValue value) {
            auto invalid = prototype;
            invalid[key] = value;
            return refused({}, "layered", QJsonArray{invalid});
        };
        CHECK(reject("model","../reed") && reject("model","7reed") && reject("model","aspen"));
        CHECK(reject("variant",.5) && reject("variant",4) && reject("heightM",0) && reject("heightM",55));
        CHECK(reject("trunkRadiusM",-.1) && reject("trunkRadiusM",1.1) && reject("flexible",1));
        CHECK(reject("biology",true) && reject("heightM",QJsonValue::Undefined));
        CHECK(refused({}, "sample", declarations) && refused({}, "layered", QJsonArray{}));
        CHECK(refused({}, "layered", QJsonArray{prototype, prototype}));
        auto large = prototype;
        large["trunkRadiusM"] = .05;
        CHECK(refused({reed}, "layered", QJsonArray{large}));
        large["heightM"] = 40;
        auto tall = reed;
        tall.remove("secondary");
        tall["scale"] = 2;
        CHECK(refused({tall}, "layered", QJsonArray{large}));

        // A provider-only scene uses one mesh, with no stock plant library.
        const auto custom = meshes + R"((obj-mesh reed-A_21 "covers.obj"))";
        save({reed}, "layered", declarations);
        SceneData absent, duplicate, supplied;
        CHECK(!SceneLoader::loadString(scene + meshes, absent, base, &error) && error.find("reed-A_21") != std::string::npos);
        CHECK(!SceneLoader::loadString(scene + custom + R"((obj-mesh reed-A_21 "covers.obj"))", duplicate, base, &error));
        CHECK(error.find("duplicate") != std::string::npos);
        CHECK(SceneLoader::loadString(scene + custom, supplied, base, &error));
        const auto world = planetOf(supplied.planetSpec);
        const auto patch = world.scatter();
        CHECK(patch && patch->meadow && patch->prototypeCount == 1 && patch->palette().size() == 1);
        CHECK(patch->palette()[0].small() && patch->palette()[0].flexible && patch->secondaryAccepted == 1);
        for (int level : {0, 3}) {
            const auto ground = world.surface(Planet::under(up, level), true);
            const auto items = world.plants(ground);
            CHECK(items.size() == 1 && items.front().model == 0 && world.forest(ground).empty());
        }
        auto tooShort = prototype;
        tooShort["heightM"] = .98;
        save({reed}, "layered", QJsonArray{tooShort});
        SceneData outside;
        CHECK(!SceneLoader::loadString(scene + custom, outside, base, &error) && error.find("bounds") != std::string::npos);

        // Referenced stock meshes follow declared prototypes. Filtering may
        // remove roots but must not invalidate the model indices.
        save({tree, reed}, "layered", declarations);
        SceneData mixed, noTree;
        CHECK(!SceneLoader::loadString(scene + custom, noTree, base, &error) && error.find("aspen1") != std::string::npos);
        CHECK(SceneLoader::loadString(scene + custom + R"((obj-mesh aspen1 "covers.obj"))", mixed, base, &error));
        const auto together = planetOf(mixed.planetSpec);
        const auto& palette = together.scatter()->palette();
        CHECK(palette.size() == 2 && palette[0].name == "reed-A_2" && palette[1].name == "aspen");
        const auto items = together.plants(together.surface(Planet::under(up, 0), true));
        CHECK(items.size() == 2 && items[0].model == 1 && items[1].model == 0);
        mixed.planetSpec.sea = 1;
        const auto submerged = planetOf(mixed.planetSpec);
        const auto filtered = submerged.scatter();
        CHECK(filtered->accepted == 0 && filtered->prototypeCount == 1 && filtered->palette()[1].name == "aspen");
        // A declared stream is only a local resource. Without an installed
        // source, neither loading the file nor sampling terrain contacts it.
        std::ofstream(base + "surface.json") << "opaque";
        const auto stream = [&](QJsonValue name, QJsonValue support = QJsonValue::Undefined,
                                QJsonValue prototypes = QJsonValue::Undefined, QJsonValue span = QJsonValue::Undefined,
                                QJsonValue height = QJsonValue::Undefined) {
            const QJsonObject object{{"version",1}, {"id","region"}, {"instances",QJsonArray{}}, {"smallPolicy","layered"},
                                     {"prototypes",prototypes.isUndefined() ? QJsonValue(declarations) : prototypes},
                                     {"stream",name}, {"support",support}, {"detailSpan",span}, {"heightSource",height}};
            std::ofstream(path) << QJsonDocument(object).toJson().toStdString();
            try { readScatter(path); } catch (const std::runtime_error&) { return false; }
            return true;
        };
        const QString revision(64,'a');
        CHECK(!stream("surface.json",QJsonValue::Undefined,declarations,QJsonValue::Undefined,"bad"));
        CHECK(!stream("surface.json","ground",declarations,16,revision));
        CHECK(!stream("surface.json",QJsonValue::Undefined,declarations,15,revision));
        CHECK(stream("surface.json",QJsonValue::Undefined,declarations,16,revision));
        const auto bound = readScatter(path);
        CHECK(bound->detailSpan == 16 && bound->heightRevision == revision.toStdString());
        CHECK(stream("surface.json",QJsonValue::Undefined,declarations,QJsonValue::Undefined,revision));
        CHECK(readScatter(path)->heightRevision==revision.toStdString());
        SceneData unbound;
        CHECK(!SceneLoader::loadString(scene + custom,unbound,base,&error));
        CHECK(error.find("same terrain") != std::string::npos);
        QJsonArray expanded;
        for (int i=0;i<73;++i) {
            auto item=prototype;
            item["model"]="extra"+QString::number(i);
            expanded.append(item);
            if (i==63 || i==64 || i==71 || i==72) {
                CHECK(stream("surface.json",QJsonValue::Undefined,expanded,16)==(i<72));
                CHECK(stream("surface.json",QJsonValue::Undefined,expanded)==(i<64));
            }
        }
        CHECK(stream("surface.json",QJsonValue::Undefined,declarations,16));
        for (double badSpan : {0.,4.5,6.,17.})
            CHECK(!stream("surface.json",QJsonValue::Undefined,declarations,badSpan));
        CHECK(!stream("surface.json","ground",declarations,8));
        CHECK(!stream(true) && !stream("") && !stream("missing.json") && !stream("../surface.json"));
        CHECK(!stream(QString::fromStdString(base + "surface.json")) && !stream("dir/../surface.json"));
        CHECK(QFile::link(QString::fromStdString(base + "surface.json"), QString::fromStdString(base + "link.json")));
        CHECK(!stream("link.json") && stream("surface.json"));
        SceneData streamed;
        auto library = custom;
        const auto& stock = Land::models(false, false);
        for (const auto& m : stock) library += "(obj-mesh " + m.name + std::to_string(m.variant) + R"( "covers.obj"))";
        CHECK(SceneLoader::loadString(scene + library, streamed, base, &error));
        const auto offline = planetOf(streamed.planetSpec);
        CHECK(offline.scatter()->stream == base + "surface.json");
        CHECK(offline.scatter()->palette().size() == 1 + stock.size() && offline.scatter()->supplied == 0);
        const auto tile = Planet::under(up, 0);
        auto ground = offline.ground(tile, true);
        CHECK(offline.plants(ground, true).empty());
        const auto samples = ground.surfaceSamples();
        CHECK(samples[1].height == ground.height[4 * (Planet::cells + 1) + 12]);
        CHECK(std::isfinite(samples[1].grade) && samples[1].grade >= 0);
        using Region = Planet::SurfaceRegion;
        Region gradient;
        gradient.rg8[0] = 255;
        gradient.rg8[3] = 255;
        gradient.rg8[127] = 255;
        CHECK(gradient.sample(0,0) == gradient.sample(8,8));
        CHECK(gradient.sample(128,128)[1] == 1 && gradient.sample(8,8)[0] == 1);
        CHECK(gradient.sample(16,8)[0] == .5 && gradient.sample(16,8)[1] == .5);
        CHECK(gradient.sample(16,16)[0] == .25 && gradient.sample(16,16)[1] == .25);
        struct Source final : Planet::SurfaceSource {
            Planet::Tile tile;
            std::shared_ptr<const Region> snapshot;
            int requests = 0, coarse = 0;
            bool ready = false;
            std::shared_ptr<const Region> region(const Planet&, const Planet::Tile& home, bool fetch, bool woodyOnly) override {
                if (fetch) ++requests;
                if (woodyOnly) ++coarse;
                if (!(home == tile)) return {};
                if (fetch) ready = true;
                return ready ? snapshot : nullptr;
            }
        };
        const auto provider = std::make_shared<Source>();
        provider->tile = tile;
        const auto live = offline.withSurfaceSource(provider);
        const auto [x, z] = Planet::within(up, tile);
        auto sample = std::make_shared<Region>();
        sample->items.push_back({"one","aspen",1,x,z,.8,11});
        sample->rg8.fill(255);
        for (int j = 0; j < Land::mostSmall + 5; ++j)
            sample->items.push_back({std::to_string(j),"reed-A_2",1,x,z,.8,11});
        CHECK(live.prepareSurfaceRegion(*sample, ground));
        CHECK(sample->resolved.size() == Land::mostSmall + 1 && sample->resolved.front().model != 0);
        {
            auto spec = streamed.planetSpec;
            auto palette = std::make_shared<ScatterPatch>(*spec.scatter);
            auto rare = palette->models.front();
            rare.name = "rare";
            palette->models.insert(palette->models.begin()+1, rare);
            ++palette->prototypeCount;
            spec.scatter = palette;
            auto mixed = planetOf(spec);
            Region crowded = *sample;
            for (int j=0; j<5; ++j)
                crowded.items.push_back({"shape-"+std::to_string(j),rare.name,1,x,z,.8,11});
            for (int j=0; j<4000; ++j)
                crowded.items.push_back({"frequent-"+std::to_string(j),"reed-A_2",1,x,z,.8,11});
            for (int pass=0; pass<2; ++pass) {
                CHECK(mixed.prepareSurfaceRegion(crowded, ground));
                CHECK(crowded.resolved.size() == Land::mostSmall + 1);
                CHECK(std::count_if(crowded.resolved.begin(),crowded.resolved.end(),
                                    [](const auto& p){ return p.model == 1; }) == 5);
                std::reverse(crowded.items.begin(),crowded.items.end());
            }
        }
        {
            // Same model, saturated layer, opposed sides of a half-open
            // boundary. Reversing delivery cannot change the survivors.
            Region field;
            const int cap=(ScatterPatch::layerFactor-1)*Land::mostSmall;
            const int edge=std::clamp(int(x),1,127);
            const int top=std::clamp(int(z),0,127);
            for (int j=0;j<2*cap;++j)
                field.items.push_back({"detail-"+std::to_string(j),"reed-A_2",1,
                                       j<cap ? edge-.01 : double(edge),z,.8,11,true});
            std::vector<std::string> selected;
            for (int pass=0;pass<2;++pass) {
                CHECK(live.prepareSurfaceRegion(field,ground,{edge-1,top,edge,top+1}));
                CHECK(field.secondaryAccepted==cap);
                std::vector<std::string> ids;
                for (const auto& r:field.resolved) ids.push_back(field.items[r.sourceIndex].id);
                if (pass) CHECK(ids==selected);
                selected=ids;
                for (int j=0;j<cap*3/4;++j) CHECK(field.resolved[j].x<edge);
                CHECK(std::any_of(field.resolved.begin(),field.resolved.end(),[&](auto& r){return r.x==edge;}));
                std::reverse(field.items.begin(),field.items.end());
            }
            CHECK(live.prepareSurfaceRegion(field,ground,{edge,top,edge+1,top+1}));
            for (int j=0;j<cap*3/4;++j) CHECK(field.resolved[j].x==edge);
            field.items.push_back(sample->items.front());
            std::string trace;
            for (int budget : {0,1,32,cap}) {
                CHECK(live.prepareSurfaceRegion(field,ground,{edge,top,edge+1,top+1},budget,&trace));
                CHECK(field.secondaryAccepted==budget && trace.back()=='A');
                CHECK(std::count(trace.begin(),trace.end(),'B')==2*cap-budget);
                CHECK(std::count(trace.begin(),trace.end(),'A')==budget+1);
                for (const auto& r:field.resolved) CHECK(trace[r.sourceIndex]=='A');
                if (budget) CHECK(field.resolved[1].x==edge);
            }
            CHECK(!live.prepareSurfaceRegion(field,ground,{},-1));
            CHECK(!live.prepareSurfaceRegion(field,ground,{},cap+1));
        }
        provider->snapshot = sample;
        bool missing = false;
        CHECK(live.plants(ground, false, &missing).empty() && provider->requests == 0 && missing);
        CHECK(offline.plants(ground, false, &missing).empty() && !missing);
        provider->snapshot = std::make_shared<Region>();
        provider->ready = true;
        CHECK(live.plants(ground, false, &missing).empty() && !missing);
        provider->snapshot = sample;
        sample->digest="fixture-page";
        std::string digest;
        const auto first = live.plants(ground, true, &missing, &digest);
        CHECK(!missing && digest==sample->digest);
        CHECK(first.size() == sample->resolved.size() && first.front().model == sample->resolved.front().model);
        CHECK(live.plants(ground).size() == first.size() && provider->requests == 1);
        CHECK(!live.forest(ground).empty());
        auto previous = first.size();
        for (int level : {1, 2, 3}) {
            const auto coarser = live.ground(Planet::under(up, level), true);
            const auto roots = live.plants(coarser, true, nullptr, &digest);
            CHECK(digest.empty());
            CHECK(roots.size() < previous);
            if (level < 3) CHECK(!roots.empty() && roots.front().model == first.front().model);
            else CHECK(roots.empty());
            previous = roots.size();
        }
        CHECK(provider->requests == 5 && provider->coarse == 20);
        // Region material is a local shader input. A resident page must
        // leave the terrain palette intact at the centre and all edges.
        const auto material = live.surfaceRegion(tile);
        CHECK(material == sample && material->sample(64,64)[1] == 1);
        CHECK(live.surface(tile, true).color == ground.color);
        const auto& normal = sample->items.front();
        Region invalidRegion;
        invalidRegion.items = {normal,normal};
        CHECK(!live.prepareSurfaceRegion(invalidRegion, ground));
        invalidRegion.items = {normal};
        invalidRegion.items.front().x = 128;
        CHECK(!live.prepareSurfaceRegion(invalidRegion, ground));
        invalidRegion.items = {normal};
        invalidRegion.items.front().model = "absent";
        CHECK(!live.prepareSurfaceRegion(invalidRegion, ground));
        streamed.planetSpec.lakes.push_back({0, 0, 100, 10, 100, "water"});
        const auto flooded = planetOf(streamed.planetSpec);
        Region underwater;
        underwater.items = {normal};
        std::string decisions;
        CHECK(flooded.prepareSurfaceRegion(underwater, flooded.ground(tile, true),{},0,&decisions));
        CHECK(underwater.resolved.empty() && decisions=="W");
        const auto fence = std::make_shared<Clearing>(std::vector<Clearing::Box>{{-20,-20,20,20}},
            up, Planet::Vec{1,0,0}, Planet::Vec{0,1,0}, Planet::Vec{0,0,1});
        Region excluded;
        excluded.items = {normal};
        CHECK(live.cleared(fence).prepareSurfaceRegion(excluded,ground,{},0,&decisions));
        CHECK(decisions=="C");
        CHECK(excluded.resolved.empty() && excluded.firstId.empty());
        CHECK(live.cleared(fence).plants(ground).empty());
        CHECK(live.cleared(fence).cleared(nullptr).plants(ground).size() == first.size());
        // Explicit support has only declared meshes. The same contact path
        // places them on a dry triangle or on the visible frozen surface.
        const QJsonArray shards{QJsonObject{{"model","shard"}, {"variant",0}, {"heightM",1},
                                            {"trunkRadiusM",0}, {"flexible",false}}};
        CHECK(!stream(QJsonValue::Undefined, "ground", shards));
        CHECK(!stream("surface.json", "unknown", shards) && !stream("surface.json", "ground", QJsonValue::Null));
        CHECK(!stream("surface.json", "ground", QJsonArray{large}));
        const auto objects = scene + meshes + R"((obj-mesh shard0 "covers.obj"))";
        const std::string dry = objects + "(planet (bare .3 .2 .1))";
        const std::string icy = dry + "(planet (sea 1) (ice .7 .8 .9))";
        std::ofstream(base + "pieces.json") << R"({"version":1,"id":"chips","support":"ground","instances":[]})";
        CHECK(stream("surface.json", "ground", shards));
        SceneData invalidBare, wrongSea, fragments;
        CHECK(!SceneLoader::loadString(objects, invalidBare, base, &error));
        CHECK(!SceneLoader::loadString(icy, wrongSea, base, &error));
        CHECK(!SceneLoader::loadString(dry + R"((planet (fragments "pieces.json")))", fragments, base, &error));
        CHECK(stream("surface.json", "frozen-sea", shards));
        SceneData liquid, partial;
        CHECK(!SceneLoader::loadString(dry + "(planet (sea 1))", liquid, base, &error));
        CHECK(!SceneLoader::loadString(dry + "(planet (sea .5) (ice .7 .8 .9))", partial, base, &error));
        const auto metricIce = icy + "(planet (radius 4444066) (air 0) (cover 0) (solid-facets 1.309 .06))";
        for (const auto& terrain : {dry, icy, metricIce}) {
            const bool frozen = terrain != dry;
            CHECK(stream("surface.json", frozen ? "frozen-sea" : "ground", shards));
            SceneData solid;
            CHECK(SceneLoader::loadString(terrain, solid, base, &error));
            const auto body = planetOf(solid.planetSpec).withSurfaceSource(provider);
            CHECK(body.scatter()->bareStream && body.scatter()->frozenStream == frozen);
            CHECK(body.scatter()->palette().size() == 1 && body.scatter()->palette()[0].name == "shard");
            auto support = body.surface(tile, true);
            const auto native = support.color;
            auto page = std::make_shared<Region>();
            page->rg8[0] = 190;
            page->rg8[1] = 15; // 1.5 mm grains
            page->items.push_back({"stone","shard",0,x,z,1,0});
            CHECK(body.prepareSurfaceRegion(*page, support) && page->resolved.size() == 1);
            provider->snapshot = page;
            CHECK(body.surfaceRegion(tile, true) == page && body.surface(tile, true).color == native);
            const auto stones = body.plants(support);
            CHECK(stones.size() == 1 && stones[0].model == 0);
            const auto hit = support.contact(x,z);
            for (int i = 0; i < 3; ++i) CHECK(std::abs(stones[0].at[i] - hit.point[i]) < .001);
            // A coarse request already omits secondary detail. Even a
            // primary outside the quarter sample must survive the first LOD.
            page->resolved.front().rank = 3;
            const auto parent = body.surface(Planet::under(up, 1), true);
            const auto coarse = body.plants(parent, true);
            CHECK(coarse.size() == 1 && coarse.front().model == stones.front().model);
            if (frozen) {
                CHECK(hit.height == body.seaLevel());
                const double radius = terrain == metricIce ? 4444066 : Planet::radius;
                const auto& o = support.origin;
                CHECK(std::abs(std::hypot(o[0]+hit.point[0],o[1]+hit.point[1],o[2]+hit.point[2])-radius) < .01);
                const auto seabed = body.ground(tile, true);
                CHECK(body.plants(seabed).empty());
                Region submerged = *page;
                CHECK(body.prepareSurfaceRegion(submerged, seabed) && submerged.resolved.empty());
            }
        }
        save({grass, tree});
    }
    for (const auto& m : Land::models()) meshes += "(obj-mesh " + std::string(m.name) + std::to_string(m.variant) + R"( "covers.obj"))";
    SceneData data;
    CHECK(SceneLoader::loadString(scene + meshes, data, base, &error));
    save({}); // no re-read after scene load
    auto& spec = data.planetSpec;
    const auto planet = planetOf(spec);
    CHECK(planet.scatter() && planet.scatter()->id == "site" && planet.scatter()->accepted == 2);
    for (int level = 0; level <= 2; ++level) {
        const auto tile = Planet::under(up, level);
        const auto ground = planet.surface(tile, true);
        const auto items = planet.plants(ground);
        CHECK(items.size() == (level == 0 ? 2 : 1));
        const auto& p = items[0];
        CHECK(std::string(Land::models()[p.model].name) == "aspen" && Land::models()[p.model].variant == 1);
        CHECK(p.scale == .8f && p.turn == 11.f);
        if (level == 0) CHECK(Land::models()[items[1].model].small());
        const auto [u, v] = Planet::within(up, tile);
        const auto point = ground.contact(u, v).point;
        if (level == 0)
            for (int i = 0; i < 3; ++i) CHECK(std::abs(items[1].at[i] - point[i]) < .001);
        for (int i = 0; i < 3; ++i) CHECK(std::abs(p.at[i] + p.up[i] * .08 - point[i]) < .001);
        CHECK(!planet.forest(ground).empty());
    }
    const auto& axis = planet.scatter()->tiles.begin()->second.front().up;
    const auto length = std::hypot(axis[0], axis[2]);
    const Planet::Vec east{axis[2] / length, 0, -axis[0] / length};
    const Planet::Vec south{-east[2] * axis[1], -length, east[0] * axis[1]};
    const auto boxes = std::make_shared<Clearing>(std::vector<Clearing::Box>{{-10, -10, 10, 10}},
        Planet::start, east, axis, south);
    CHECK(planet.cleared(boxes).scatter()->accepted == 0);
    CHECK(planet.cleared(boxes).cleared(nullptr).scatter()->accepted == 2);
    spec.lakes.push_back({0, 0, 100, 10, 100, "water"});
    const auto lake = planetOf(spec);
    CHECK(lake.scatter()->accepted == 0 && lake.scatter()->supplied == 2);
    spec.lakes.clear();
    spec.sea = 1;
    CHECK(planetOf(spec).scatter()->accepted == 0);
    spec.sea = 0;
    spec.scatter = readScatter(path);
    const auto empty = planetOf(spec);
    for (int level : {0, 2, 3, 6}) {
        const auto ground = empty.surface(Planet::under(up, level));
        CHECK(empty.plants(ground).empty() && empty.forest(ground).empty());
        for (auto cover : ground.cover) CHECK(cover > Land::Forest3);
    }
    // One crowded tile, a tree sharing it and an independent small root
    // elsewhere. Even sequential IDs must not select the front of the list.
    QJsonArray crowded{tree};
    auto other = grass;
    other["longitudeDeg"] = longitude + 1;
    crowded.append(other);
    for (int i = 0; i < 2 * Land::mostSmall; ++i) {
        auto item = grass;
        item["id"] = QString("tuft-%1").arg(i, 4, 10, QChar('0'));
        crowded.append(item);
    }
    CHECK(refused(crowded));
    save(crowded, "sample");
    spec.scatter = readScatter(path);
    const auto sampled = planetOf(spec);
    const auto* patch = sampled.scatter();
    CHECK(patch->tiles.size() == 2 && patch->accepted == Land::mostSmall + 2);
    CHECK(patch->capacityDropped == Land::mostSmall && patch->supplied == patch->accepted + patch->capacityDropped);
    const auto local = Planet::under(up, 0);
    const ScatterPatch::Home key{local.face, local.x, local.z};
    const auto& kept = patch->tiles.at(key);
    CHECK(kept.size() == Land::mostSmall + 1 && kept.front().id == "b");
    CHECK(sampled.plants(sampled.surface(local, true)).size() == kept.size());
    const auto low = std::count_if(kept.begin()+1, kept.end(), [](const auto& p) { return p.id < "tuft-1640"; });
    CHECK(low > 700 && low < 940);
    QJsonArray reverse;
    for (int i = crowded.size(); i > 0; --i) reverse.append(crowded.at(i-1));
    save(reverse, "sample");
    spec.scatter = readScatter(path);
    const auto reordered = planetOf(spec);
    const auto cleared = sampled.cleared(boxes);
    CHECK(cleared.scatter()->accepted == 1 && cleared.scatter()->capacityDropped == 0);
    const auto restored = cleared.cleared(nullptr);
    for (const auto* result : {reordered.scatter(), restored.scatter()}) {
        const auto& again = result->tiles.at(key);
        CHECK(again.size() == kept.size());
        for (size_t i = 0; i < kept.size(); ++i) CHECK(again[i].id == kept[i].id);
    }
    spec.sea = 1;
    const auto flooded = planetOf(spec);
    CHECK(flooded.scatter()->accepted == 0 && flooded.scatter()->capacityDropped == 0);
    spec.sea = 0;
    // Primary IDs must survive secondary pressure. Filtering and
    // changing tile resolution must not regenerate the patch.
    for (uint32_t i = 0; i <= (ScatterPatch::layerFactor - 1) * Land::mostSmall; ++i) {
        extra["id"] = QString("shoot-%1").arg(i);
        crowded.append(extra);
    }
    save(crowded, "layered");
    spec.scatter = readScatter(path);
    const auto layers = planetOf(spec);
    const auto* both = layers.scatter();
    CHECK(both->layered && both->secondarySupplied == both->secondaryAccepted + 1);
    CHECK(both->secondaryAccepted == (ScatterPatch::layerFactor - 1) * Land::mostSmall);
    CHECK(both->accepted == patch->accepted + both->secondaryAccepted);
    size_t primary = 0;
    for (const auto& i : both->tiles.at(key))
        if (!i.secondary) { CHECK(i.id == kept.at(primary).id); ++primary; }
    CHECK(primary == kept.size());
    CHECK(layers.cleared(boxes).scatter()->secondaryAccepted == 0);
    const auto coarse = layers.surface(Planet::under(up, 1), true);
    CHECK(layers.plants(coarse).size() == both->tiles.at(key).size());
    spec.scatter.reset();
    const auto original = planetOf(spec);
    CHECK(!original.scatter());
    CHECK(!original.forest(original.surface(Planet::under(up, 3))).empty());
    return 0;
}
