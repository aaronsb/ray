// What falls on a planet: that it meets the ground and the trunks which the
// picture shows, wherever it is.
#include "../src/apps/ray/land_solids.h"
#include "../src/apps/ray/sea_sample.h"
#include "../src/apps/ray/launch.h"
#include "../src/apps/ray/walker_ground.h"
#include "../src/apps/ray/workers.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <future>
#include <string>

using parametric::Land;
using parametric::Planet;
using Vec = Solids::Vec;
using Kind = Fall::Kind;
static int failures = 0;
static void check(bool ok, const char* what) {
    if (!ok && ++failures < 20) printf("FAILED: %s\n", what);
}
static double size(const Vec& a) { return std::hypot(a[0], a[1], a[2]); }
static Vec raised(const Vec& a, double by) { const double r = size(a); return {a[0] * (1 + by / r), a[1] * (1 + by / r), a[2] * (1 + by / r)}; }
static void run(Fall& f, double seconds) { for (int k = 0; k < int(std::lround(seconds * 60)); ++k) f.advance(1. / 60); }
// A place some meters away along the ball, on the ground.
static Vec beside(const Planet& planet, const Vec& at, double east, double south) {
    const double r = size(at), lat = std::asin(at[1] / r) - south / Planet::radius, lon = std::atan2(-at[2], at[0]) + east / Planet::radius / std::cos(std::asin(at[1] / r));
    const Vec up{std::cos(lat) * std::cos(lon), std::sin(lat), -std::cos(lat) * std::sin(lon)};
    const double high = Planet::radius + planet.height(up, 2);
    return {up[0] * high, up[1] * high, up[2] * high};
}
// How far a place is from the triangles around it.
static double clear(const Solids& solids, const Vec& at) {
    using V = QVector3D;
    std::vector<Solids::Key> keys;
    solids.near(at, 2, .3, keys);
    double least = 1e9;
    for (const auto key : keys) {
        const auto piece = solids.piece(key, true, 0);
        const V p(float(at[0] - piece->origin[0]), float(at[1] - piece->origin[1]), float(at[2] - piece->origin[2]));
        const auto corner = [&](size_t i) { return V(piece->corners[i][0], piece->corners[i][1], piece->corners[i][2]); };
        for (size_t i = 0; i < piece->corners.size(); i += 3) {
            const V c[]{corner(i), corner(i + 1), corner(i + 2)}, n = V::normal(c[0], c[1], c[2]);
            bool inside = true;
            for (int k = 0; k < 3; ++k) {
                const V side = c[(k + 1) % 3] - c[k], from = p - c[k];
                inside &= V::dotProduct(V::crossProduct(side, from), n) >= 0;
                least = std::min(least, double((from - side * std::clamp(V::dotProduct(from, side) / side.lengthSquared(), 0.f, 1.f)).length()));
            }
            if (inside) least = std::min(least, double(std::abs(V::dotProduct(p - c[0], n))));
        }
    }
    return least;
}

int main() {
    const Land land(1);
    const std::optional<Planet> planet(std::in_place, 1);
    const auto solids = std::make_shared<LandSolids>(land, planet);

    {
        const LandSolids low(land, planet, 1.62), flat(land, {}, 1.62);
        const Vec at{Planet::radius, 0, 0};
        check(low.gravity(at) == Vec{-1.62, 0, 0}, "a sphere directs surface gravity toward its centre");
        check(flat.gravity(at) == Vec{0, -1.62, 0}, "flat ground directs it down");
    }

    // A piece has the corners of the tile that is drawn up close, and the
    // trunks of its trees.
    const auto tile = Planet::under(Planet::start, 0);
    const auto ground = planet->ground(tile, true);
    std::vector<Solids::Key> keys;
    solids->near(Planet::start, 5, .3, keys);
    check(!keys.empty() && keys.size() <= 4, "few pieces lie within some meters");
    size_t shared = 0, corners = 0, trunks = 0;
    for (const auto key : keys) {
        const auto p = solids->piece(key, true, 0);
        if (p->origin != ground.origin) continue;
        check(p->corners.size() == 16 * 16 * 6, "a piece has 16 x 16 cells");
        // Each cell is cut along the more level of its two ways across.
        for (size_t i = 0; i + 5 < p->corners.size(); i += 6) {
            std::vector<std::array<float, 3>> twice, once;
            for (size_t j = i; j < i + 6; ++j) {
                const auto times = std::count(p->corners.begin() + long(i), p->corners.begin() + long(i) + 6, p->corners[j]);
                auto& to = times == 2 ? twice : once;
                if (std::find(to.begin(), to.end(), p->corners[j]) == to.end()) to.push_back(p->corners[j]);
            }
            check(twice.size() == 2 && once.size() == 2, "a cell is two triangles");
            if (twice.size() != 2 || once.size() != 2) break;
            const double r = size(p->origin);
            const auto rise = [&](const auto& ends) {
                double sum = 0;
                for (size_t d = 0; d < 3; ++d) sum += p->origin[d] / r * (ends[0][d] - ends[1][d]);
                return std::abs(sum);
            };
            check(rise(twice) <= rise(once) + 1e-3, "a cell is cut as in the picture");
        }
        for (const auto& c : p->corners) shared += std::find(ground.point.begin(), ground.point.end(), c) != ground.point.end(), ++corners;
    }
    check(corners && shared == corners, "its corners are those of the tile");
    keys.clear();
    solids->near(ground.origin, 80, .3, keys);
    size_t wanted = 0;
    for (const auto& p : planet->plants(ground)) wanted += Land::models()[p.model].trunk > 0;
    for (const auto key : keys)
        if (const auto p = solids->piece(key, true, 0); p->origin == ground.origin)
            for (const auto& post : p->posts) ++trunks, check(post.radius > .03 && post.radius < .7, "trunks are as thick as trunks");
    printf("%zu trunks on the tile of the start\n", trunks);
    check(trunks == wanted && trunks > 20, "every tree has a trunk, and once");

    // A walker arrives while the provider is still preparing the local
    // page. Terrain remains solid, then gains its posts without moving.
    {
        struct Delayed final : Planet::SurfaceSource {
            Planet::Tile home;
            std::shared_ptr<const Planet::SurfaceRegion> page;
            bool fetched = false;
            std::shared_ptr<const Planet::SurfaceRegion> region(const Planet&, const Planet::Tile& t, bool fetch, bool) override {
                if (fetch) fetched = true;
                return t == home ? page : nullptr;
            }
        };
        auto source = std::make_shared<Delayed>();
        source->home = tile;
        auto patch = std::make_shared<parametric::ScatterPatch>();
        patch->stream = "fixture";
        patch->models.push_back({"post", 0, 6, 1, 1, 0, .4});
        parametric::PlanetSpec spec;
        spec.scatter = patch;
        auto world = planetOf(spec).withSurfaceSource(source);
        const auto [x, z] = Planet::within(Planet::start, tile);
        auto page = std::make_shared<Planet::SurfaceRegion>();
        page->items.push_back({"trunk", "post", 0, x, z, 1., 0.});
        check(world.prepareSurfaceRegion(*page, ground) && page->resolved.size() == 1, "one streamed trunk");
        const LandSolids streamed(land, world);
        Walker walker(1.6f);
        WalkerGround around;
        const auto frame = LandFrame::above(Planet::start);
        const float floor = float(ground.contact(x, z).height);
        walker.startAbove({0, floor + 8, 0}, floor);
        check(around.follow(walker, streamed, frame, 8, true) && walker.support().source == Walker::Support::Mesh,
              "ground works before the stream arrives");
        source->page = page;
        check(around.follow(walker, streamed, frame, 8), "ground stays during contact refresh");
        Workers::ground()->finish();
        check(around.follow(walker, streamed, frame, 8) && walker.support().source == Walker::Support::Object,
              "late trunk joins existing walker ground");
        check(!source->fetched, "contact never asks the provider to run");
    }

    // At many places all over the ball, and beside the edges of its faces,
    // things come to rest on the ground that a tile shows there.
    double worst = 0;
    const auto start = std::chrono::steady_clock::now();
    for (int k = 0; k < 24; ++k) {
        Vec at;
        if (k == 0) at = Planet::start;
        else {
            const double y = 1 - (2 * k + 1.) / 24, r = std::sqrt(1 - y * y), a = k * 2.4;
            at = {r * std::cos(a), y, r * std::sin(a)};
            if (k % 3 == 0) at[0] = at[2] + 1e-7; // on the edge between two faces
            at = raised(at, 0);
            const double high = Planet::radius + planet->height(at, 2), l = size(at);
            for (auto& v : at) v *= high / l;
        }
        Fall f(solids);
        f.wait = true;
        f.drop(Kind::Box, raised(at, 3)), f.drop(Kind::Ball, raised(beside(*planet, at, 3, 0), 3));
        run(f, 12);
        for (size_t i = 0; i < 2; ++i) {
            const auto b = f.body(i);
            // The lowest that it can be is on its side, on the ground below.
            const auto t = Planet::under(b.at, 0);
            const auto in = Planet::within(b.at, t);
            const auto g = planet->ground(t);
            const Vec p = g.at(in[0], in[1]);
            const double high = size(b.at) - size({g.origin[0] + p[0], g.origin[1] + p[1], g.origin[2] + p[2]}), low = i ? Fall::ball : Fall::box;
            if (i) worst = std::max(worst, Fall::ball - clear(*solids, b.at));
            // On a mountain it may still be on its way down.
            check(high > low - .06 && (high < low * 2.2 || size(b.velocity) > 5), "a body lies on the ground that is drawn");
        }
    }
    check(worst < .005, "a ball lies on the ground and not in it");
    printf("The deepest that a ball lies in the ground is %.4f m. 24 places took %.1f s\n", worst, std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());

    // A ball that starts beside a trunk and is thrown at it comes back.
    {
        int back = 0, tried = 0;
        for (const auto& p : planet->plants(ground)) {
            if (Land::models()[p.model].trunk <= .1 || tried == 6) continue;
            ++tried;
            const Vec foot{ground.origin[0] + p.at[0], ground.origin[1] + p.at[1], ground.origin[2] + p.at[2]};
            const Vec from = raised(beside(*planet, foot, 3, 0), 1.2);
            Vec v{raised(foot, 1.8)[0] - from[0], raised(foot, 1.8)[1] - from[1], raised(foot, 1.8)[2] - from[2]};
            const double l = size(v);
            for (auto& x : v) x *= 9 / l;
            Fall f(solids);
            f.wait = true;
            f.drop(Kind::Ball, from, v);
            double least = 1e9;
            for (int i = 0; i < 60; ++i) {
                f.advance(1. / 60);
                const auto b = f.body(0);
                least = std::min(least, b.velocity[0] * v[0] + b.velocity[1] * v[1] + b.velocity[2] * v[2]);
            }
            back += least < 0;
        }
        printf("%d of %d balls came back from a trunk\n", back, tried);
        check(tried == 6 && back >= 5, "trunks are solid");
    }

    // The frame of the scene moves along with a camera that travels. Here it
    // jumps by 20 km between any two pictures while a ball rolls, and the ball
    // must go on as if nothing had happened, seen from a camera on the ground.
    {
        const Vec eye = raised(Planet::start, 1.6);
        const LandFrame frames[] = {LandFrame::above(Planet::start), LandFrame::above(raised(beside(*planet, Planet::start, 14000, 14000), 0))};
        Fall f(solids);
        f.wait = true;
        f.drop(Kind::Ball, raised(beside(*planet, Planet::start, 2, 1), 1), {1, 0, 1});
        const auto seen = [&](const LandFrame& frame) {
            const QVector3D d = frame.toScene(f.body(0).at) - frame.toScene(eye);
            Vec out{};
            for (size_t k = 0; k < 3; ++k) out[k] = frame.axis[0][k] * d.x() + frame.axis[1][k] * d.y() + frame.axis[2][k] * d.z();
            return out;
        };
        double most = 0;
        Vec last = seen(frames[0]);
        for (int i = 1; i <= 300; ++i) {
            f.advance(1. / 60);
            const Vec now = seen(frames[i % 2]);
            most = std::max(most, std::abs(size({now[0] - last[0], now[1] - last[1], now[2] - last[2]}) - size(f.body(0).velocity) / 60));
            last = now;
        }
        printf("When the frame of the scene moves by 20 km, a rolling ball is at most %.4f m off its way\n", most);
        check(size(f.body(0).velocity) > .5 || size({last[0], last[1], last[2]}) > 3, "the ball has rolled");
        check(most < .02, "and does not jump with the frame of the scene");
    }

    // 128 bodies, each 3 km from the next, want ground at once. A few threads
    // make it, and all bodies come to rest. Down a long slope a box tumbles for
    // some minutes.
    {
        const auto threads = [] {
            int n = 0;
            for (const auto& t : std::filesystem::directory_iterator("/proc/self/task")) n += t.exists();
            return n;
        };
        // One of them runs before the count. The first thread of a program can
        // bring another one along, as with the thread checker.
        const auto crew = Workers::ground();
        std::promise<void> ran;
        crew->add(0, [&] { ran.set_value(); });
        ran.get_future().wait();
        const int before = threads();
        Fall f(solids);
        for (int i = 0; i < 128; ++i) {
            const Vec at = beside(*planet, Planet::start, 3000. * (i % 12 - 6), 3000. * (i / 12 - 5));
            f.drop(i % 2 ? Kind::Box : Kind::Teapot, raised(at, 2));
        }
        int most = 0, frames = 0;
        double longest = 0;
        for (; f.running() && frames < 60 * 400; ++frames) {
            const auto from = std::chrono::steady_clock::now();
            f.advance(1. / 60);
            longest = std::max(longest, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count());
            if (frames < 600) most = std::max(most, threads());
            // At first beside the threads, as in the viewer. Then no body waits for them.
            if (frames < 600) std::this_thread::sleep_for(std::chrono::milliseconds(2));
            else crew->finish();
        }
        int moving = 0, below = 0;
        for (size_t i = 0; i < f.count(); ++i) moving += !f.body(i).rests, below += clear(*solids, f.body(i).at) > .6;
        printf("128 bodies 3 km apart need %d threads more, and %.1f ms for the longest frame. %d still move after %.0f s\n", most - before, longest, moving, frames / 60.);
        check(most - before < crew->size() && crew->size() <= 4, "a fixed number of threads makes the ground");
        check(!moving && !below, "and all bodies come to rest on it");
    }
    // The nearest job comes first.
    {
        Workers one(1);
        std::mutex lock;
        std::string order;
        lock.lock();
        one.add(0, [&] { std::lock_guard hold(lock); });
        for (const char c : {'5', '2', '4', '1', '3', '6'}) one.add(c - '0', [&, c] { std::lock_guard hold(lock); order += c; });
        std::promise<void> last;
        one.add(9, [&] { last.set_value(); });
        lock.unlock();
        last.get_future().wait();
        check(order == "123456", "the nearest ground is made first");
    }

    // How far the ground of the next coarser tiles lies from this, for what
    // happens further away.
    for (int level = 1; level <= 3; ++level) {
        std::vector<double> off;
        for (int k = 0; k < 400; ++k) {
            const Vec at = beside(*planet, Planet::start, 37. * (k % 20) - 370, 41. * (k / 20) - 410);
            off.push_back(std::abs(planet->height(at, 2) - planet->height(at, 2 << level)));
        }
        std::sort(off.begin(), off.end());
        printf("Cells of %d m lie %.2f m off for half of all places, and %.2f m for one in ten\n", 2 << level, off[200], off[360]);
    }

    // The flat land gives the same.
    {
        const auto flat = std::make_shared<LandSolids>(land, std::optional<Planet>{});
        Fall f(flat);
        f.wait = true;
        const auto high = [&](double x, double z) { return land.height(x, z, 2) - (x * x + z * z) / (2 * Planet::radius); };
        // Here the bend of the Earth is 4 m.
        f.drop(Kind::Box, {5000, high(5000, -5000) + 3, -5000});
        run(f, 12);
        const auto b = f.body(0);
        const double above = b.at[1] - high(b.at[0], b.at[2]);
        check(above > Fall::box - .2 && above < 3 * Fall::box, "a box lies on the flat land");
    }
    // What is thrown leaves with 14 m/s along the view and the speed of the
    // camera, wherever the scene lies and however fast the camera goes.
    for (const Vec& place : {Planet::start, Vec{0, Planet::radius, 1}, Vec{-3e6, -4e6, 3.9e6}})
        for (const float fast : {0.f, 30.f, 1000.f, 5000.f}) {
            const auto frame = LandFrame::above(place);
            const QVector3D ahead = QVector3D(.3f, -.5f, -.8f).normalized(), going = QVector3D(-.6f, .2f, -.7f).normalized();
            Fall f(solids);
            const auto high = raised(place, 5000);
            f.drop(Kind::Ball, high, launchSpeed(frame, ahead, 14, fast * going, 1000));
            const auto v = f.body(0).velocity;
            double off = 0;
            for (int k = 0; k < 3; ++k) {
                double wanted = 0;
                for (int j = 0; j < 3; ++j) wanted += frame.axis[j][k] * (14. * ahead[j] + double(std::min(fast, 1000.f)) * going[j]);
                off = std::max(off, std::abs(v[size_t(k)] - wanted));
            }
            check(off < 2e-4, "a thing starts with its own speed and that of the camera");
            // It moves by that in the world, too. Gravity takes over from there.
            f.wait = true;
            run(f, .5);
            const auto now = f.body(0).at;
            double strays = 0;
            // 60 steps of 1/120 s, of which the last is still on its way.
            const double up = size(high), t = 59 / 120., fallen = 9.81 * 59 * 60 / 2 / (120. * 120);
            for (size_t k = 0; k < 3; ++k) strays = std::max(strays, std::abs(now[k] - high[k] - t * v[k] + fallen * high[k] / up));
            if (strays >= .005) printf("%.4f m off at %.0f m/s\n", strays, double(fast));
            check(strays < .005, "and goes there");
        }
    // A frame that hangs moves the walker by no more than Walker::longest.
    for (const double pause : {1. / 60, .2, 1.}) {
        const QVector3D pace(3, -1, 8);
        QVector3D speed;
        for (int i = 0; i < 60; ++i) speed = carriedSpeed(speed, pace / 60, 1. / 60, .1);
        check((speed - pace).length() < .01f, "a thing takes along the speed of who throws it");
        speed = carriedSpeed(speed, pace * float(std::min(pause, .1)), pause, .1);
        check((speed - pace).length() < .01f, "also after a frame that took long");
        for (int i = 0; i < 60; ++i) speed = carriedSpeed(speed, {}, 1. / 60, .1);
        check(speed.isNull(), "and nothing once they stand");
    }
    // Ground around a walker does not stay in the air at the next place. First
    // they stand at one address, then they come down from 3 km at another one,
    // whose ground can be lower. The scene lies anew at each. Found by the review.
    {
        int caught = 0, lower = 0;
        for (int k = 0; k < 12; ++k) {
            const auto way = [](int i) {
                // Wrap both strides around the 200 points on the sphere.
                // Beyond the last point y falls below -1 and r becomes NaN.
                constexpr int points = 200;
                i %= points;
                const double y = 1 - (2 * i + 1.) / points, r = std::sqrt(1 - y * y), a = i * M_PI * (3 - std::sqrt(5.));
                return Vec{r * std::cos(a), y, r * std::sin(a)};
            };
            Walker walker(1.6f);
            WalkerGround around;
            LandFrame frame;
            const auto height = [&](const parametric::Vec3& at) {
                const Vec up = land_math::unit(frame.toWorld({at.x, 0, at.z}));
                const double r = Planet::radius + planet->height(up, 2);
                return frame.toScene({up[0] * r, up[1] * r, up[2] * r}).y();
            };
            const auto arrive = [&](const Vec& up, double above) {
                const double r = Planet::radius + planet->height(up, 2) + above;
                const Vec at{up[0] * r, up[1] * r, up[2] * r};
                frame = LandFrame::above(at);
                around.forget(walker);
                const auto p = frame.toScene(at);
                const parametric::Vec3 eye{p.x(), p.y(), p.z()};
                walker.startAbove(eye, height(eye));
            };
            const auto step = [&](float up) {
                const float ground = height(walker.eye()), above = walker.eye().y - ground;
                walker.setFloor(ground, around.follow(walker, *solids, frame, above, true));
                walker.haste = std::clamp(above / 10, 1.f, 5e5f);
                Walker::Input in;
                in.up = up;
                walker.step(1. / 60, in, 0, 0);
            };
            const Vec first = way(17 * k + 3), second = way(31 * k + 11);
            lower += planet->height(second, 2) < planet->height(first, 2) - 50;
            arrive(first, 5);
            for (int i = 0; i < 30; ++i) step(0);
            arrive(second, 3000);
            for (int i = 0; i < 60 * 60; ++i) step(-1);
            const float left = walker.eye().y - height(walker.eye());
            if (left > 5) ++caught, printf("%.0f m above the ground something is in the way\n", left);
        }
        printf("%d of 12 second places lie lower than the first\n", lower);
        check(lower >= 3 && !caught, "no ground stays in the air when the scene has moved");
    }
    // Bounded lakes use their own density and bed even on a planet with
    // no sea. The submitted packet carries their shared spectrum.
    {
        parametric::PlanetSpec spec;
        spec.lakes = {{0,0,450,25,150,"a"},{2000,0,200,12,220,"b"}};
        const auto world = parametric::planetOf(spec);
        const auto lakes = world.bodies();
        auto water = std::make_shared<LandSolids>(land,world);
        water->liquidDensity = [](int lake) { return lake == 0 ? 1000. : 517.; };
        const auto centre = [&](int lake) {
            return raised(lakes[lake].middle,Planet::radius+lakes[lake].level-1.);
        };
        const Vec at = centre(0);
        const auto first = water->fluid(at), second = water->fluid(centre(1));
        check(first && first->localIndex == 0 && first->density == 1000. && !first->wave,
              "an unresolved lake retains its own mean plane");
        check(second && second->localIndex == 1 && second->density == 517.,
              "a second lake has an independent liquid");
        const auto bank = beside(world,at,580,0);
        check(world.lakeAt(raised(bank,1.-size(bank))) == 0 && !water->fluid(raised(bank,Planet::radius+150.-size(bank))),
              "a dry bank within reach gets no lift even at the lake level");
        check(!water->fluid(beside(world,at,-2000,0)), "lake support ends at the shore");
        SeaPacket packet;
        packet.frame = LandFrame::above(at);
        packet.lakeClock = {WaveClock::Wind,5.5};
        packet.words.assign(SeaPacket::wordCount,0);
        const uint32_t header[]{2,1};
        std::memcpy(packet.words.data(),header,sizeof header);
        packet.words[8+11] = 150;
        packet.words[8+12+11] = 220;
        auto* wave = packet.words.data()+SeaPacket::modesAt;
        wave[0] = .5f;
        wave[3] = float(M_PI_2);
        water->waves = [&](const Vec& up,double sigma,double,int lake) -> std::optional<Solids::Wave> {
            const auto mode = packet.resolved(up,sigma,lake);
            if (!mode) return {};
            return Solids::Wave{mode->height,mode->slope,sigma,packet.lakeClock.name(),packet.lakeClock.seconds};
        };
        Fall drift(water);
        drift.wait = true;
        drift.drop(Kind::Ball,raised(at,2));
        run(drift,20);
        const double equilibrium = size(drift.body(0).at);
        wave[2] = .06f;
        drift.wakeSurface(false);
        check(drift.body(0).rests,"a sea clock change lets a resting lake hull sleep");
        drift.wakeSurface(true);
        run(drift,20);
        const auto& sample = drift.fluid(0);
        const double rise = size(drift.body(0).at)-equilibrium;
        printf("Rise of floating lake hull %.6f m\n",rise);
        check(sample && sample->localIndex == 0 && sample->wave && sample->wave->clock == "wind" &&
              std::abs(sample->wave->height-.11977)<.001 && std::abs(rise-.11977)<.012,
              "a lake crest lifts a sleeping hull at its own contact point");
    }
    // Walkers can stand on the surface. Dropped objects displace a stated liquid.
    {
        const std::optional<Planet> wet(std::in_place, 1, .5);
        Vec at{};
        for (int k = 0; k < 1000 && at == Vec{}; ++k) {
            const double y = 1 - (2 * k + 1.) / 1000, r = std::sqrt(1 - y * y), a = k * M_PI * (3 - std::sqrt(5.));
            const Vec up{r * std::cos(a), y, r * std::sin(a)};
            if (wet->seaLevel() - wet->height(up, 2) > 50) at = raised(up, Planet::radius + wet->seaLevel() - 1);
        }
        check(at != Vec{}, "a planet that is half under water has a deep place");
        Fall f(std::make_shared<LandSolids>(land, wet));
        f.wait = true;
        f.drop(Kind::Ball, raised(at, 2), {});
        run(f, 5);
        const double over = size(f.body(0).at) - Planet::radius - wet->seaLevel();
        printf("On the sea a ball lies %.3f m above its level\n", over);
        check(std::abs(over - Fall::ball) < .02, "walker collision retains the sea plane");
        check(!LandSolids(land, wet, 9.81, 0.).fluid(at), "zero density keeps the solid floor");
        check(!LandSolids(land, wet, 9.81, NAN).fluid(at), "nonfinite density keeps the solid floor");
        const std::optional<Planet> dry(std::in_place, 1, 0.);
        check(!LandSolids(land, dry, 9.81, 1000.).fluid(at), "a dry world has no liquid");
        const auto ice = wet->iced(Planet::Small{1,1,1});
        check(!LandSolids(land, ice, 9.81, 1000.).fluid(at), "ice has no free liquid surface");
        // A scene box coexists with the preset of the same kind. Swapping
        // liquid density changes support without changing either solid.
        const parametric::SolidBox slab{{.30,.06,.30},917};
        for (double density : {1000.,600.}) {
            Fall motion(std::make_shared<LandSolids>(land,wet,9.81,density));
            motion.wait = true;
            const auto local = motion.release(slab, raised(at,.25));
            const Vec beside = LandFrame::above(at).toWorld({4,float(wet->seaLevel()+.75),0});
            const auto preset = motion.drop(Kind::Box,beside);
            check(motion.body(local).velocity == Vec{} && motion.body(local).kind == Kind::Box &&
                  std::abs(motion.body(local).volumeM3-.0432) < 1e-6 && std::abs(motion.body(local).massKg-39.6144) < .001 &&
                  motion.body(preset).massKg == 25 && std::abs(motion.body(preset).volumeM3-.216) < 1e-5,
                  "the supplied box starts at rest with its own mass and dimensions");
            run(motion,10);
            double selected = 0, standard = 0;
            for (int k=0; k<600; ++k) {
                motion.advance(1./60);
                selected += motion.body(local).submerged.value_or(-1)/600.;
                standard += motion.body(preset).submerged.value_or(-1)/600.;
            }
            printf("Liquid %.0f, local box %.5f, preset %.5f submerged\n",density,selected,standard);
            check(std::abs(standard - 25./(.216*density)) < .025, "preset mass remains independent");
            const double above = size(motion.body(local).at)-size(at);
            if (density > slab.density)
                check(std::abs(selected-.917)<.025 && std::abs(above+.05004)<.009, "local box settles with the predicted freeboard");
            else check(selected>.99 && above < -2, "the identical box sinks in less dense liquid");
        }
        check(!parametric::SolidBox{{.1,.1,NAN},900}.valid() && !parametric::SolidBox{{.1,.1,.1},INFINITY}.valid(),
              "nonfinite box properties are rejected");
        // Compare the same hull in calm water, a long crest and short ripples.
        SeaPacket packet;
        packet.frame = LandFrame::above(at);
        packet.clock = {WaveClock::Epoch,-12.5};
        auto ocean = std::make_shared<LandSolids>(land,wet,9.81,1000.);
        ocean->waves = [&](const Vec& up, double sigma, double, int) -> std::optional<Solids::Wave> {
            auto mode = packet.resolved(up,sigma);
            if (!mode) return {};
            return Solids::Wave{mode->height,mode->slope,sigma,packet.clock.name(),packet.clock.seconds};
        };
        const auto dryUp = wet->home();
        check(!ocean->fluid(raised(dryUp, Planet::radius+wet->seaLevel()-size(dryUp))),
              "missing wave data does not extend mean sea support under dry ground");
        const auto flat = ocean->fluid(at,.125);
        check(flat && !flat->wave, "missing packet leaves the mean plane");
        packet.words.assign(SeaPacket::wordCount,0);
        packet.words[SeaPacket::seaAt+11] = wet->seaLevel();
        const auto calm = ocean->fluid(at,.125);
        check(calm && calm->wave && calm->wave->height == 0 && calm->wave->slope == Vec{},
              "a calm sea gives explicit zeros");
        Fall drift(ocean);
        drift.wait = true;
        drift.drop(Kind::Ball,raised(at,2));
        run(drift,20);
        const double equilibrium = size(drift.body(0).at);
        check(drift.body(0).rests, "a steady free surface lets a balanced hull sleep");
        auto* w = packet.words.data()+SeaPacket::seaModesAt;
        packet.words[SeaPacket::seaAt+18] = 1;
        w[0] = .5f; w[2] = .06f;
        // Approach a real shore from both sides. A crest must survive
        // the sea mask on the wet side and stop at the bank.
        Vec offshore = at, bank = raised(dryUp, size(at)-size(dryUp));
        for (int j = 0; j < 30; ++j) {
            Vec mid{};
            for (int k = 0; k < 3; ++k) mid[k] = .5*(offshore[k]+bank[k]);
            mid = raised(mid, size(at)-size(mid));
            (wet->water(mid,2,false).wet() ? offshore : bank) = mid;
            if (size({bank[0]-offshore[0],bank[1]-offshore[1],bank[2]-offshore[2]}) < 1.) break;
        }
        packet.frame = LandFrame::above(offshore);
        const auto shallow = ocean->fluid(offshore,.125);
        check(shallow && shallow->wave && !ocean->fluid(bank,.125),
              "neighbouring wet and dry contact points respect the shoreline");
        packet.frame = LandFrame::above(at);
        const auto tilted = ocean->fluid(at,.125);
        check(tilted && tilted->wave && size(tilted->wave->slope) > .059 &&
              std::abs(size(tilted->normal)-1) < 1e-8 &&
              std::abs(land_math::dot(tilted->normal,packet.frame.axis[0])+.0598) < .001,
              "a nonzero slope tilts the local immersion plane");
        w[3] = float(M_PI_2);
        LandSolids frozen(land,ice,9.81,1000.);
        frozen.waves = ocean->waves;
        check(!frozen.fluid(at,.125), "an offered wave field cannot thaw ice");
        drift.wakeSurface();
        run(drift,20);
        const auto& applied = drift.fluid(0);
        const double crest = .12*std::exp(-.5*.0625*.0625);
        check(applied && applied->wave && std::abs(applied->wave->sigma-.125)<1e-5 &&
              std::abs(applied->wave->height-crest) < .001 && applied->wave->seconds == -12.5 &&
              std::abs(size(applied->surface)-Planet::radius-wet->seaLevel()-crest)<.001,
              "a hull sees the packet's signed clock, filtered crest and position");
        const double rise = size(drift.body(0).at)-equilibrium;
        check(std::abs(rise-crest)<.012, "a resolved long wave lifts the sleeping hull");
        w[0] = 80.f; w[2] = .3f;
        const auto shortWave = ocean->fluid(at,.125), point = ocean->fluid(at);
        check(shortWave && shortWave->wave && std::abs(shortWave->wave->height) < 1e-12 &&
              point && point->wave && std::abs(point->wave->height) > .003,
              "centimetre waves remain visible to a point and cancel across the hull");
        drift.wakeSurface();
        run(drift,20);
        const double settled = size(drift.body(0).at)-equilibrium;
        printf("Rise of floating hull, long wave %.6f m, short wave %.6f m\n",rise,settled);
        check(std::abs(settled)<.012, "short waves leave the floating hull near mean equilibrium");

        for (double density : {1000., 200., 70.}) {
            const double gravity = density == 200. ? 1.6 : 9.81;
            Fall floating(std::make_shared<LandSolids>(land, wet, gravity, density));
            floating.wait = true;
            floating.drop(Kind::Ball, raised(at, 2), {});
            run(floating, 10);
            // The impact starts a damped oscillation, especially under weak
            // gravity. Check displacement averaged over several cycles.
            double fraction = 0;
            constexpr int samples = 20 * 60;
            for (int n = 0; n < samples; ++n) {
                floating.advance(1./60);
                fraction += floating.body(0).submerged.value_or(-1) / double(samples);
            }
            const auto body = floating.body(0);
            const double wanted = 8. / (density * (4./3.) * M_PI * std::pow(Fall::ball, 3));
            const double height = size(body.at) - Planet::radius - wet->seaLevel();
            printf("density %.0f, gravity %.2f, mean submerged %.4f, centre %.3f m\n", density, gravity, fraction, height);
            if (wanted < 1)
                check(std::abs(fraction - wanted) < .025 && std::abs(height) < Fall::ball,
                      "an immersed hull displaces its mass in liquid");
            else check(fraction > .99 && height < -2, "a denser body sinks below the surface");
        }
    }
    if (failures) return printf("%d failed\n", failures), 1;
    printf("land solids ok\n");
}
