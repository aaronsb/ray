// The scene moves around a planet and nothing in the picture may change.
#include "../src/apps/ray/regional_sea.h"
#include "../src/apps/ray/journey.h"
#include "../src/apps/ray/current_packet.h"
#include <cstdio>

using Vec = LandFrame::Vec;
using parametric::Planet;

#define CHECK(expr)                                                              \
    do {                                                                         \
        if (!(expr)) return fprintf(stderr, "Failed at line %d: %s\n", __LINE__, #expr), 1; \
    } while (0)

namespace {
double apart(const Vec& a, const Vec& b) { return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]); }
} // namespace

int main() {
    {
        const auto frame = LandFrame::above({0,0,1});
        parametric::WeatherGrid grid{};
        std::vector<float> dry;
        current_packet::append(dry,frame,&grid,0);
        CHECK(dry.size()==4 && dry[0]==0);
        grid.currents.push_back({5, {}});
        auto& knots = grid.currents.back().knots;
        for (int i=0; i<3; ++i) {
            const double turn = 90*i/frame.radius;
            knots.push_back({{std::sin(turn),0,std::cos(turn)},20.,2.,.5*i});
        }
        const auto surface = [&](Vec up, double ground = 1.) {
            return current_packet::surface(&grid, frame.radius, up, ground);
        };
        CHECK(std::abs(surface(knots[1].up)-20.) < 1.e-7);
        CHECK(surface(knots[0].up,22.) == 22.);
        CHECK(surface({0,0,-1}) == 1.);
        CHECK(surface(land_math::unit({0,6,frame.radius})) == 1.);
        CHECK(surface(land_math::unit({0,4,frame.radius})) > 19.99);
        CHECK(surface(land_math::unit({-6,0,frame.radius})) == 1.);
        std::vector<float> start, moved, replay;
        current_packet::append(start,frame,&grid,0);
        current_packet::append(moved,LandFrame::above(knots[2].up),&grid,.5);
        current_packet::append(replay,frame,&grid,16.);
        // One branch, two leaves. Escape addresses skip the entire subtree.
        CHECK(start==replay && start.size()==52 && start[0]==13 && start[7]==13 && start[15]==8 && start[35]==13);
        CHECK(start[23]==5 && start[29]==0 && start[30]==.5 && start[49]==.5 && start[50]==1);
        CHECK(std::abs(start[28]-45)<.001 && std::abs(std::remainder(start[28]-start[47],16.))<.001);
        CHECK(moved[27]==-.5 && moved[28]==start[28] && moved[47]==start[47]-.5);
        CHECK(std::abs(moved[44])<.001 && std::abs(start[44]-180)<.001);
        // A higher, sloping span crossing the icy strip wins at the bend.
        auto upper = grid.currents.front();
        upper.knots.erase(upper.knots.begin()+1);
        upper.knots.front().level = 30.;
        upper.knots.back().level = 24.;
        const auto bend = knots[1].up;
        grid.currents.push_back(upper);
        CHECK(std::abs(surface(bend)-27.) < .01);
        grid.currents.clear();
        CHECK(surface(bend) == 1.);
    }
    {
        // Energy and phase through a wrap, rebase, eviction and absolute seek.
        parametric::WeatherGrid grid{};
        grid.rows.resize(128*65);
        grid.swellLengthM = 120;
        grid.surfaceWind = .3;
        grid.heightPerSqrtEnergy = .04;
        for (auto& a : grid.rows) {
            a[4] = 20;
            a[7] = .1;
            a[10] = 8;
            a[13] = 100;
            a[14] = 25;
            a[15] = 1;
        }
        grid.rows[32*128+127][13] = 300;
        RegionalSea cache;
        parametric::Waves waves;
        const auto home = Place{"",0,0}.localFrame(3902524);
        const auto height = [&](const LandFrame& frame, Place site, QVector3D origin, double t) {
            const auto up = place_math::Axes(site).up;
            cache.resolve(grid,5e5,9.81,{},frame,up,origin,waves);
            const auto at = frame.toScene(site.world(frame.radius))-origin;
            double sum = 0;
            for (auto w : waves.list) {
                const double phase = WaveClock{WaveClock::Epoch,t}.phase(w.phase,w.speed);
                sum += w.slope/std::hypot(w.kx,w.kz)*std::sin(phase+w.kx*at.x()+w.kz*at.z());
            }
            return sum;
        };
        const Place here{"",.703125,-1.40625};
        const double first = height(home,here,{},0);
        CHECK(waves.list.size() >= 40 && waves.list.size() <= SeaPacket::mostWaves);
        CHECK(std::abs(waves.statistics().heightRmsM - .01*std::sqrt(200.)) < 1.e-8);
        const auto other = here.localFrame(home.radius);
        CHECK(std::abs(first-height(other,here,{310,0,-17},0)) < 1.e-6);
        const double future = height(other,here,{},10800010800.);
        CHECK(std::abs(future-first) > 1.e-4);
        height(home,Place{"",28,33},{},0);
        CHECK(height(home,here,{},0) == first);
        CHECK(height(other,here,{},10800010800.) == future);
        grid.seed = UINT32_MAX;
        cache = {};
        const double seeded = height(home,here,{},0);
        CHECK(std::abs(seeded-first) > 1.e-4);
        CHECK(std::abs(waves.statistics().heightRmsM - .01*std::sqrt(200.)) < 1.e-8);
        grid.tick = UINT32_MAX;
        cache = {};
        CHECK(height(home,here,{},0) == seeded);
        grid.seed.reset();
        cache = {};
        CHECK(std::abs(height(home,Place{"",0,-1.e-10},{},0) -
                       height(home,Place{"",0,1.e-10},{},0)) < .0001);
        const auto polar = Place{"",90,0}.localFrame(home.radius);
        const double pole = height(polar,Place{"",90,0},{},0);
        CHECK(std::abs(pole-height(polar,Place{"",90,90},{},0)) < 1.e-6);
        // Compare both slope moments with a full spectrum at one grid point.
        height(home,Place{"",0,0},{},0);
        parametric::Waves full(20*grid.surfaceWind-double(grid.rows[32*128][7]),0,
                               5e5,9.81,{},SeaPacket::mostWaves-1,32*128);
        const double factor = .1/full.statistics().heightRmsM;
        for (auto& w : full.list) w.slope *= factor;
        const double k = 2*M_PI/grid.swellLengthM;
        full.list.push_back({k,0,std::sqrt(2.)*k*.05,0,0});
        const auto original = full.statistics(), reduced = waves.statistics();
        CHECK(std::abs(original.heightRmsM-reduced.heightRmsM)<1.e-10);
        CHECK(std::abs(original.totalSlopeVariance-reduced.totalSlopeVariance)<1.e-10);
        CHECK(std::abs(original.longWaveSlopeVariance-reduced.longWaveSlopeVariance)<1.e-10);
        // A coast interpolates energy over water. Damp the last half
        // cell toward the dry side without a step at 50 percent.
        auto& a = grid.rows[32*128+127];
        a[13] = a[14] = a[15] = 0;
        cache = {};
        height(home,Place{"",0,-1.40625},{},0);
        CHECK(std::abs(waves.statistics().heightRmsM - .01*std::sqrt(125.)) < 1.e-8);
        height(home,Place{"",0,-2.109375},{},0);
        CHECK(std::abs(waves.statistics().heightRmsM - .01*std::sqrt(62.5)) < 1.e-8);
        height(home,Place{"",0,-2.8125},{},0);
        CHECK(waves.list.empty() && waves.statistics().totalSlopeVariance == 0);
        auto& b = grid.rows[32*128];
        b[13] = b[14] = 0;
        cache = {};
        height(home,Place{"",0,0},{},0);
        CHECK(waves.list.empty() && waves.statistics().totalSlopeVariance == 0);
        b[13] = 49;
        b[4] = b[7] = 0;
        cache = {};
        height(home,Place{"",0,0},{},0);
        CHECK(std::abs(waves.statistics().heightRmsM-.07)<1.e-8);
    }
    {
        const Place anchor{"site", -12, -171, 200, -90};
        const auto site = anchor.localFrame(4444066.);
        CHECK(apart(site.at, anchor.world(4444066.)) < 1e-6);
        CHECK(apart(site.axis[0], place_math::Axes(anchor).north) < 1e-6);
        const auto camera = Place{"site", -11.99, -171.02}.localFrame(4444066.);
        const parametric::Transform local{24, 600, -16, 2, parametric::Quat::fromEulerXYZ(.3f, .7f, -.6f)};
        const auto moved = camera.placed(site, local);
        CHECK(moved.scale == 2);
        CHECK(apart(camera.toWorld({moved.px, moved.py, moved.pz}), site.toWorld({24, 600, -16})) < .001);
        float a[12], b[12];
        local.worldFromLocal(a);
        moved.worldFromLocal(b);
        for (int k = 0; k < 3; ++k) {
            const auto expected = camera.fromScene(site, {a[k], a[k+4], a[k+8]});
            CHECK((expected - QVector3D(b[k], b[k+4], b[k+8])).length() < 1e-5);
        }
    }
    for (double datum : {100000., 4444066., 20000000.}) {
        const Place from{"dry", 0, 0, 10, 90, 0}, to{"dry", 0, 90, 10, 90, 0};
        const auto at = from.world(datum);
        const auto frame = LandFrame::above(at, datum);
        CHECK(frame.radius == datum && frame.toScene(at).y() == 10);
        CHECK(frame.withinColumn({0,0,2*datum}) && !frame.withinColumn({0,0,2*datum+2}));
        const auto restored = Place::of("dry", at, from.forward(), {}, datum);
        CHECK(apart(restored.world(datum), at) < 1e-6 && restored.height == from.height);
        const auto half = Journey(from, to, datum).sample(.5);
        CHECK(std::abs(half.longitude - 45) < 1e-8);
        CHECK(std::abs(half.height - (10 + .22 * datum * M_PI/2)) < 1e-6);
    }
    {
        // Recorded from walking height to a vertical orbit at 30 mm.
        const Place grove{"1-plates-sea0.34",39.274526767793795,-70.92221644839229,
                          15.970027866773307,269.99976543396224,4.000774649598475};
        const Place orbit{grove.body,39.2745268,-70.9222164,5000000,90,-80};
        constexpr double datum = 6371000.;
        const Journey up(grove,orbit,datum,.8), down(orbit,grove,datum,.8);
        const auto gap = [](const Place& p) {
            return p.pitch + std::acos(datum/(datum+p.height))/place_math::degree;
        };
        for (int i=0; i<=200; ++i) {
            const double t = i / 200.;
            const auto p = up.sample(t), q = down.sample(1.-t);
            CHECK(gap(p) <= gap(grove) + 1e-6);
            CHECK(std::abs(p.pitch - q.pitch) < 1e-6);
        }
        // A deliberate sky view, including the same start through a long
        // lens that excludes the horizon, keeps its original angular ease.
        auto sky = grove;
        sky.pitch = 65.;
        for (const auto& route : {Journey(sky,orbit,datum,.8), Journey(grove,orbit,datum,.1)}) {
            CHECK(std::abs(route.sample(.5).pitch - .5*(route.start.pitch + orbit.pitch)) < 1e-6);
            CHECK(route.sample(0) == route.start && route.sample(1) == orbit);
        }
    }
    const double r = Planet::radius;
    const LandFrame start = LandFrame::above(Planet::start);
    for (const Vec& place : {Planet::start, Vec{r, 0, 0}, Vec{0, r, 0}, Vec{0, -r, 0}, Vec{3, r, 1}, Vec{-r, r, r}}) {
        const auto f = LandFrame::above(place);
        CHECK(f.withinColumn(f.toWorld({100, 5000000, -100})));
        CHECK(!f.withinColumn(f.toWorld({40000, 5000000, 40000})));
        CHECK(!f.withinColumn(f.toWorld({0, -50001, 0})));
        CHECK(!f.withinColumn(f.toWorld({0, 7000000, 0})));
        // The axes are square to each other, up leads away from the center.
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) CHECK(std::abs(land_math::dot(f.axis[i], f.axis[j]) - (i == j)) < 1e-12);
        CHECK(std::abs(land_math::dot(f.at, f.axis[1]) - r) < 1e-6);
        CHECK(apart(land_math::cross(f.axis[0], f.axis[1]), f.axis[2]) < 1e-12);
        // There and back, to what a float holds.
        for (const QVector3D& p : {QVector3D(0, 0, 0), QVector3D(1234.5f, 678.9f, -2345.6f), QVector3D(-20000, 400000, 100)})
            CHECK((f.toScene(f.toWorld(p)) - p).length() <= 1e-6f * p.length());
        // The quaternion does the same as the axes.
        float m[9];
        f.turn.toMatrix(m);
        const Vec d{.3, -.5, .7};
        const auto a = f.turned(d);
        for (int k = 0; k < 3; ++k) CHECK(std::abs(m[3 * k] * d[0] + m[3 * k + 1] * d[1] + m[3 * k + 2] * d[2] - a[k]) < 1e-6);
    }
    {
        // The same coastal point sampled independently by tests/wind_fetch.py.
        parametric::PlanetSpec spec;
        spec.landforms = "plates";
        spec.sea = .11;
        const auto coast = parametric::planetOf(spec);
        const double a = 58.95 * place_math::degree;
        SeaWindSample::Input request{27.6936909, -86.8752053, 900 * std::sin(a), 900 * std::cos(a), 65, 9};
        const SeaWindSample sample(request, coast, true);
        CHECK(sample.fetch.valid && !sample.fetch.edge && sample.fetch.directFetchM == 496);
        CHECK(std::abs(sample.fetch.fetchM - 572.20433929) < 1e-6);
        // Verify the inverse of the shader tangent transform after moving frames.
        const place_math::Axes basis(sample.anchor);
        for (auto f : {start, LandFrame::above(sample.anchor.world()), LandFrame::above({0,r,0})}) {
            const auto east = sample.turn(f, {}).apply(1,0);
            const auto up = f.turned(basis.up);
            const double bend = (east[0] * up.x() + east[1] * up.z()) / (1 + up.y());
            CHECK((QVector3D(east[0],0,east[1]) - float(bend) * (up + QVector3D(0,1,0)) - f.turned(basis.east)).length() < 1e-6);
        }
        // Recover the same phase at the sea surface after rebasing the
        // scene and after shifting the wave origin independently of it.
        Place surface = sample.anchor;
        surface.height = coast.seaLevel();
        const auto home = LandFrame::above(surface.world());
        constexpr double phase = .43, omega = 4.15, seconds = 17.5;
        for (auto f : {home, LandFrame::above(home.toWorld({18000,0,-12000})), home}) {
            const auto point = f.toScene(surface.world());
            for (auto origin : {QVector3D{}, QVector3D(3200,0,-2100), point}) {
                const auto turn = sample.turn(f, origin);
                const auto k = turn.apply(1.37, -.81);
                const auto uploaded = float(std::remainder(turn.phaseAtOrigin(k, phase) - omega * seconds, 2 * M_PI));
                const auto at = point - origin;
                const float observed = float(k[0]) * at.x() + float(k[1]) * at.z() + uploaded;
                CHECK(std::abs(std::remainder(observed - (phase - omega * seconds), 2 * M_PI)) < .01);
            }
        }
        // Read the phases that would be bound, without regenerating the
        // spectrum. A shifted anchor and wave origin cancel independently.
        SeaPacket packet;
        const Planet::Water wet{coast.seaLevel(),10};
        const auto read = [&] { return packet.sample(basis,wet.level,wet,false,true); };
        CHECK(read()["status"] == "unresolved");
        packet.words.assign(SeaPacket::wordCount,0);
        for (const auto f : {home,LandFrame::above(home.toWorld({18000,0,-12000}))}) {
            packet.frame = f;
            packet.clock = WaveClock::select(true,-17.5,12.,30.);
            const QVector3D origin = f.toScene(surface.world())+QVector3D(30,0,-4);
            const auto turn = sample.turn(f,origin);
            const auto k = turn.apply(1.37,-.81);
            auto& words = packet.words;
            words[6] = origin.x();
            words[7] = origin.z();
            words[SeaPacket::seaAt+11] = wet.level;
            words[SeaPacket::seaAt+18] = 1;
            float* w = words.data()+SeaPacket::seaModesAt;
            w[0] = k[0];
            w[1] = k[1];
            w[2] = .2;
            w[3] = packet.clock.phase(turn.phaseAtOrigin(k,phase),omega);
            const auto out = read();
            CHECK(out["status"] == "available" && out["count"] == 1);
            CHECK(out["clock"] == "epoch" && out["seconds"].toDouble() == -17.5);
            const double angle = phase+17.5*omega, amplitude = .2/std::hypot(1.37,.81);
            CHECK(std::abs(out["heightM"].toDouble() - amplitude*std::sin(angle)) < .0001);
            CHECK(std::abs(out["slopeEast"].toDouble() - 1.37*amplitude*std::cos(angle)) < .0001);
            CHECK(std::abs(out["slopeNorth"].toDouble() - .81*amplitude*std::cos(angle)) < .0001);
            parametric::Waves spectrum;
            CHECK(!packet.resolved(basis.up,.125,-1,&spectrum)->normalSpeed);
            spectrum.list.push_back({1.37,-.81,.2,omega,phase});
            const auto moving = packet.resolved(basis.up,.125,-1,&spectrum);
            const double filter = std::exp(-.5*(1.37*1.37+.81*.81)*.125*.125);
            const double slope = .2*filter*std::cos(angle);
            const double rise = -omega*amplitude*filter*std::cos(angle);
            CHECK(moving && moving->normalSpeed &&
                  std::abs(*moving->normalSpeed - rise/std::sqrt(1.+slope*slope)) < .001);
        }
        CHECK(packet.sample(basis,wet.level,wet,true,false)["status"] == "frozen");
        CHECK(packet.sample(basis,wet.level,{},false,true)["status"] == "dry");
        CHECK(packet.sample(basis,Planet::none,{},false,false)["status"] == "absent");
        CHECK(packet.sample(basis,Planet::none,wet,false,false)["status"] == "unsupported");
        packet.words[SeaPacket::seaAt+18] = 0;
        CHECK(read()["status"] == "available" && read()["heightM"] == 0);
        packet.words[SeaPacket::seaAt+16] = .005;
        CHECK(read()["status"] == "unresolved" && !read().contains("heightM"));
        // A frozen or missing sea leaves the independent lake modes and
        // wind clock intact. Two lakes share one spectrum at distinct levels.
        const uint32_t header[]{2,1};
        auto& words = packet.words;
        std::memcpy(words.data(),header,sizeof header);
        words[8+12+11] = 150.f;
        packet.lakeClock = {WaveClock::Wind, 5.5};
        packet.frame = home;
        const auto at = home.toScene({basis.up[0]*(Planet::radius+150.),basis.up[1]*(Planet::radius+150.),basis.up[2]*(Planet::radius+150.)});
        words[6] = at.x();
        words[7] = at.z();
        auto* mode = words.data()+SeaPacket::modesAt;
        mode[0] = .5f;
        mode[2] = .06f;
        mode[3] = float(M_PI_2);
        const auto lake = [&](int index) { return packet.sample(basis,wet.level,{150.,8.},true,false,index); };
        const auto local = lake(1);
        CHECK(local["status"] == "available" && local["method"] == "resolved-lake-modes/1");
        CHECK(local["lakeIndex"] == 1 && local["clock"] == "wind" && local["seconds"] == 5.5);
        CHECK(std::abs(local["heightM"].toDouble()-.12) < 1e-6);
        CHECK(lake(0)["status"] == "unresolved" && lake(2)["status"] == "unresolved");
        parametric::Waves lakeSpectrum;
        lakeSpectrum.list.push_back({.5,0,.06,2.,0});
        const auto velocity = [&](double sigma) { return packet.resolved(basis.up,sigma,1,&lakeSpectrum)->normalSpeed; };
        CHECK(std::abs(*velocity(0.)) < 1e-6); // crest
        mode[3] = 0;
        CHECK(std::abs(*velocity(0.) + .24/std::sqrt(1.+.06*.06)) < 1e-6);
        CHECK(std::abs(*velocity(20.)) < 1e-12); // ripples shorter than the footprint
        const uint32_t bad = SeaPacket::mostWaves+1;
        std::memcpy(words.data()+1,&bad,sizeof bad);
        CHECK(lake(1)["status"] == "unresolved");
        // The same 900 m fetch offset subtends a different angle on each sea.
        for (int sphere : {100000, 10090199, 20000000}) {
            parametric::PlanetSpec ocean;
            ocean.radiusM = sphere;
            ocean.sea = 1;
            ocean.bare = std::array<float,3>{.2f,.3f,.4f};
            const auto world = parametric::planetOf(ocean);
            CHECK(world.referenceRadius() == sphere && world.home()[2] == sphere);
            const SeaWindSample anchored({0,0,900,0,65,9}, world, true);
            CHECK(anchored.fetch.edge);
            CHECK(std::abs(anchored.anchor.longitude * place_math::degree - std::atan2(900.,sphere)) < 1e-12);
            const auto here = LandFrame::above(world.home(),sphere);
            const auto turn = anchored.turn(here,QVector3D{});
            CHECK(std::abs(turn.dx + 900.*sphere/std::hypot(sphere,900.)) < 1.e-6);
        }
        const Planet full(5, 1);
        CHECK(SeaWindSample(request, full, true).fetch.edge);
        CHECK(std::string(SeaWindSample(request, full, false).status) == "ground-off");
        CHECK(std::string(SeaWindSample(request, full.iced(Planet::Small{}), true).status) == "frozen");
        CHECK(std::string(SeaWindSample(request, Planet{}, true).status) == "no-sea");
        request.east = request.north = 0;
        CHECK(std::string(SeaWindSample(request, coast, true).status) == "dry");
        request.east = 5200;
        CHECK(std::string(SeaWindSample(request, full, true).status) == "outside");
    }
    {
        const auto legacy = WaveClock::select(false, 12.5, 3., 9.);
        CHECK(legacy.source == WaveClock::Wind && legacy.seconds == 9.);
        const auto track = WaveClock::select(true, std::nullopt, 3., 9.);
        CHECK(track.source == WaveClock::Track && track.seconds == 3.);
        const auto zero = WaveClock::select(true, 0., 3., 9.);
        CHECK(zero.source == WaveClock::Epoch && zero.phase(1.,2.) == 1.f);
        const auto held = WaveClock::select(true, -1., 3., 9.);
        CHECK(zero.rateTo({WaveClock::Epoch,.05},.05,.05) == 0.); // even a plausible interval is a snapshot
        CHECK(track.rateTo(track,.05,.05) == 0.);
        CHECK(track.rateTo({WaveClock::Track,100.},.05,.05) == 0.);
        CHECK(track.rateTo({WaveClock::Wind,3.05},.05,.05) == 0.);
        CHECK(std::abs(track.rateTo({WaveClock::Track,3.05},.05,.05) - 1.) < 1e-10);
        CHECK(std::abs(legacy.rateTo({WaveClock::Wind,9.1},.4,1./60) - 6.) < 1e-10);
        CHECK(held.phase(1.,2.) == 3.f && held.phase(1.,2.) == WaveClock::select(true,-1.,30.,90.).phase(1.,2.));
        CHECK(std::isfinite(WaveClock::select(true,1.e12,0.,0.).phase(.2,123.)));
    }
    // Wind from the west for an hour, seen from the ground.
    const Vec axis = land_math::unit(land_math::cross(start.axis[1], start.axis[0]));
    const auto sky = start.blown(axis, 36000 / r);
    const auto cloud = start.toWorld({100, 2000, 300});
    const auto now = sky.toScene(cloud);
    CHECK((now - QVector3D(100 + 36000 * float(1 + 2000 / r), 2000 - 36000 * 36000 / float(2 * r), 300)).length() < 3);
    printf("Land frame: all checks passed\n");
    return 0;
}
