// Balls and lights beyond the planet: where they stand in the picture, how large
// and how bright they are. The light is worked out by the shader's own file.
#include "../src/apps/ray/distant.h"
#include "../src/apps/ray/distant_report.h"
#include "../src/apps/ray/epoch_focus.h"
#include "../src/apps/ray/focus_gain.h"
#include "../src/apps/ray/air_tables.h"
#include "../src/apps/ray/standpoint.h"
#include "../src/apps/ray/spectral_profile.h"
#include "scene/scene_forms.h"
#include "scene/scene_loader.h"
#include <QJsonDocument>
#include <QCryptographicHash>
#include <QTemporaryDir>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <random>
#include <regex>
#include <set>
using uint = unsigned;
#include "glsl.h"

namespace thermal {
using std::exp;
using std::sqrt;
#include "../shaders/includes/ground_thermal.glsl"
}
namespace glsl {
struct DistantBody;
static vec3 paint(1, 1, 1);
static float ringHides = 0; // evenly from the inner edge to the outer one
#include "../shaders/includes/distant_ball.glsl"
// Texture 1 is solid. Texture 2 has an edge just east of longitude zero.
static int coarseReads = 0, detailReads = 0;
float distantSheetDepth(DistantBody b, vec3 n, float) {
    ++coarseReads;
    return b.sheet == 1 || sheetLongitude(b,n) > .05 ? b.depth : 0;
}
// Texture 3 is twice the base depth. Texture 4 exposes half each tile.
static float lastU, lastV, lastDx, lastDy;
float distantDetail(uint index, float u, float v, float dx, float dy, float) {
    ++detailReads;
    lastU = u; lastV = v; lastDx = dx; lastDy = dy;
    if (index == 5) return .5;
    return index == 3 || u-floor(u) < .5 ? 1 : 0;
}
vec3 distantPaint(DistantBody, vec3, vec3, vec3, float incidence) { return incidence < 0 ? paint : paint * incidence; }
float distantStrip(DistantBody b, float from, float to, vec3& color) {
    color = vec3(1, 1, 1);
    return ringHides * max(0, min(to, b.outer) - max(from, b.inner)) / (to - from);
}
} // namespace glsl
static_assert(sizeof(glsl::DistantBody) == sizeof(distant::Body));
static_assert(offsetof(glsl::DistantBody, taper) == offsetof(distant::Body, taper));

using Vec = distant::Vec;
using parametric::Distant, parametric::FarLights;
using namespace land_math;
static int failures = 0;
static void check(bool ok, const std::string& what, double found) {
    if (!ok && ++failures < 30) printf("FAILED: %s, %.6g\n", what.c_str(), found);
}
static glsl::vec3 v3(const float (&v)[3]) { return {v[0], v[1], v[2]}; }
static glsl::vec3 v3(const QVector3D& v) { return {v.x(), v.y(), v.z()}; }

// A picture as pass 36 of ray.comp takes it: light, and what is left of what lies behind.
struct Picture {
    int wide, high;
    std::vector<glsl::vec3> light;
    std::vector<float> left;
    double pixel;
    glsl::vec3& at(int x, int y) { return light[size_t(y * wide + x)]; }
    // All light, by the angle that each pixel fills.
    double whole() const {
        double sum = 0;
        for (int y = 0; y < high; ++y)
            for (int x = 0; x < wide; ++x) sum += light[size_t(y * wide + x)].y * solid(x, y);
        return sum;
    }
    double hidden() const {
        double sum = 0;
        for (int y = 0; y < high; ++y)
            for (int x = 0; x < wide; ++x) sum += (1 - left[size_t(y * wide + x)]) * solid(x, y);
        return sum;
    }
    double solid(int x, int y) const {
        const double a = (x + .5 - .5 * wide) * pixel, b = (y + .5 - .5 * high) * pixel;
        return pixel * pixel * std::pow(1 + a * a + b * b, -1.5);
    }
};
struct Camera {
    Vec at, forward, right;
    double film = .8;
    int wide = 160, high = 90;
};
static Picture take(const std::vector<Distant>& bodies, const Camera& c, const Vec& toSun, const LandFrame& scene) {
    const double pixel = c.film / c.high;
    Picture out{c.wide, c.high, std::vector<glsl::vec3>(size_t(c.wide * c.high)), std::vector<float>(size_t(c.wide * c.high), 1.f), pixel};
    const distant::Eye eye{c.at, c.forward, pixel, std::atan(.5 * c.film * std::hypot(1, double(c.wide) / c.high))};
    std::vector<std::pair<double, distant::Body>> seen;
    for (const auto& d : bodies)
        if (const auto b = distant::seen(d, eye, scene, scene.turned(toSun))) seen.push_back({distant::away(d.at, c.at).far, *b});
    std::sort(seen.begin(), seen.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    const auto forward = v3(scene.turned(c.forward)), right = v3(scene.turned(c.right)), down = glsl::cross(forward, right);
    for (int y = 0; y < c.high; ++y)
        for (int x = 0; x < c.wide; ++x) {
            const float a = float((x + .5 - .5 * c.wide) * pixel), b = float((y + .5 - .5 * c.high) * pixel);
            const auto dir = glsl::normalize(forward + a * right + b * down);
            const float ahead = glsl::dot(dir, forward);
            for (const auto& [far, body] : seen) {
                glsl::DistantBody g;
                std::memcpy(static_cast<void*>(&g), &body, sizeof(g));
                const auto off = dir - g.toward;
                if (glsl::dot(off, off) > g.reach) continue;
                const float before = std::max(1e-6f, glsl::dot(g.toward, forward));
                const float px = glsl::dot(g.toward, right) / before / float(pixel) + .5f * float(c.wide) - (float(x) + .5f), py = glsl::dot(g.toward, down) / before / float(pixel) + .5f * float(c.high) - (float(y) + .5f);
                glsl::distantSeen(g, dir, right * pixel * ahead, down * pixel * ahead, px * px + py * py, float(pixel * pixel * ahead * ahead * ahead), .0047f, out.at(x, y), out.left[size_t(y * c.wide + x)]);
            }
        }
    return out;
}

static double lambert(double phase) { return 2. / 3 * (std::sin(phase) + (distant::pi - phase) * std::cos(phase)); }

static bool refused(const std::string& text, const std::string& folder, const std::string& why) {
    parametric::SceneData data;
    std::string said;
    const bool loaded = parametric::SceneLoader::loadString(text, data, folder, &said);
    const bool ok = !loaded && said.find(why) != std::string::npos;
    if (!ok && why != "Unknown scene form") printf("  said: %s\n", said.c_str());
    return ok;
}

static void followFocus() {
    std::vector<Distant> sky(2);
    auto& focus = sky.back();
    focus.name = "globe";
    focus.at = {41111240,56522753,77323369};
    focus.radius = 3420201;
    focus.focus = 16.978795434486;
    focus.rings = Distant::Rings{5e6,6e6,"strip.png"};
    focus.light = Distant::Light{{1,0,0},.25};
    const QJsonArray command{"epoch-focus",1,21,0,60,"globe",41111240,56522753,77323369,
                             3420201,16.978795434486,0,1,0,90,3,4,0,385};
    QString reason;
    for (int index : {5,6,7,8,9,10,12}) {
        auto bad = command;
        if (index == 5) bad[index] = "other";
        else bad[index] = command[index].toDouble()+1;
        check(!EpochFocus::read(bad,sky,reason) && !reason.isEmpty(), "wrong focus frame", index);
    }
    auto unlit = command;
    unlit[15] = 0;
    unlit[16] = 0;
    check(!EpochFocus::read(unlit,sky,reason), "zero light direction refused",0);
    unlit[15] = 1;
    unlit[18] = 0;
    const auto dark = EpochFocus::read(unlit,sky,reason);
    check(dark && dark->light.strength == 0, "zero strength accepted",0);
    RayCamera camera;
    const Vec start{41111240,56522753,87323369};
    camera.filmScale = .8f;
    camera.setDistance(1e7);
    camera.stand(LandFrame::above(start),start,{0,0,-1},{1,0,0});
    const auto request = EpochFocus::read(command,sky,reason);
    check(request && request->index == 1,"the explicit focus may be last",0);
    if (!request) return;
    const Vec east{51111240,56522753,77323369};
    sky.front().at = east;
    sky.front().radius = 500;
    check(!request->follow(camera,sky,reason) && focus.turn == 0 &&
          focus.light->strength == .25 && camera.world() == start,
          "collision refusal preserves pose and illumination",0);
    sky.front().at = {1e10,0,0};
    const auto attached = request->follow(camera,sky,reason);
    check(bool(attached),"quarter turn",0);
    if (!attached) return;
    request->apply(focus);
    const auto close = [](Vec a, Vec b, double tolerance) {
        return std::hypot(a[0]-b[0],a[1]-b[1],a[2]-b[2]) < tolerance;
    };
    check(close(attached->world(),east,1e-6) && close(attached->worldTarget(),focus.at,1e-6) &&
          close(attached->worldForward(),{-1,0,0},1e-12) && close(attached->worldUp(),{0,1,0},1e-12) &&
          attached->rolled() && attached->filmScale==camera.filmScale && attached->distance()==camera.distance(),
          "rotate the offset and basis, preserve lens",0);
    check(focus.rings && focus.rings->outer == 6e6 && !sky.front().light && sky.front().turn == 0,
          "keep radial strip and siblings",0);
    const auto spheres = distant::report(sky,{})["spheres"].toArray();
    const auto report = spheres.at(0).toObject();
    check(report["lightTowardWorld"].toArray() == QJsonArray{.6,.8,0} && report["lightStrength"] == 385 &&
          !spheres.at(1).toObject().contains("lightStrength"),"preview reports normalized local light",0);
    const distant::Eye eye{attached->world(),attached->worldForward(),.001,.75,false};
    const auto upload = distant::seen(focus,eye,*attached->frame(),QVector3D{0,0,1});
    const auto direction = attached->frame()->turned({.6,.8,0});
    check(upload && upload->strength == 385 &&
          close({upload->sun[0],upload->sun[1],upload->sun[2]}, {direction.x(),direction.y(),direction.z()},1e-6),
          "upload the applied light in the current render frame",0);
    // Applying the same focus to a new scene can change file paths,
    // texture indices and round-off on the unit vectors.
    distant::FocusGain old{focus,{3,0,0,32,16,"pixels"},"rings",{1,1,1,3,0,.1f},
                           60,*attached,{800,600},0,25,0,true,false,true,.42f};
    auto view = old;
    view.gain = 0;
    view.sphere.axis[2] += 1e-15;
    view.sphere.picture = "new/scene.png";
    view.sphere.rings->picture = "new/strip.png";
    view.picture.color = 5;
    check(view.accepts(old),"reuse adapted gain after focused reload",0);
    const auto refuse = [&](auto change) {
        auto mismatch = old;
        change(mismatch);
        check(!view.accepts(mismatch),"reject incompatible exposure handoff",0);
    };
    for (float bad : {0.f,-1.f,std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()})
        refuse([=](auto& v) {v.gain = bad;});
    refuse([](auto& v) {v.adapts = false;});
    refuse([](auto& v) {v.centered = true;});
    refuse([](auto& v) {v.cartesian = false;});
    refuse([](auto& v) {v.stops = .5f;});
    refuse([](auto& v) {v.pixels.setWidth(802);});
    refuse([](auto& v) {v.focus += 1;});
    refuse([](auto& v) {v.aperture += 1;});
    refuse([](auto& v) {v.camera.filmScale *= .5f;});
    refuse([&](auto& v) {v.camera = camera;});
    refuse([](auto& v) {v.epoch += 1;});
    refuse([](auto& v) {v.sun[3] *= 2;});
    refuse([](auto& v) {v.sphere.name += "2";});
    refuse([](auto& v) {v.sphere.focus *= 2;});
    refuse([](auto& v) {v.sphere.at[0] += 10;});
    refuse([](auto& v) {v.sphere.turn += .01;});
    refuse([](auto& v) {v.sphere.light->strength *= 2;});
    refuse([](auto& v) {v.sphere.light.reset();});
    refuse([](auto& v) {v.picture.color = 0;});
    refuse([](auto& v) {v.picture.digest = "repainted";});
    refuse([](auto& v) {v.ringDigest.clear();});
    refuse([](auto& v) {v.sphere.rings.reset();});
    {
        auto before = old, after = view;
        before.preview = false;
        after.epoch += 900;
        after.sphere.turn += 15;
        check(after.accepts(before),"clock jump preserves an identical ring map",0);
        auto ring = after;
        ring.ringDigest.clear();
        check(!ring.accepts(before),"unknown ring remeasures",0);
        ring.ringDigest = "changed";
        check(!ring.accepts(before),"different ring remeasures",0);
        ring = after;
        ring.sphere.rings->outer *= 1.1;
        check(!ring.accepts(before),"new ring extent remeasures",0);
        ring.sphere.rings.reset();
        check(!ring.accepts(before),"lost ring remeasures",0);
        before.sphere.rings.reset();
        after.sphere.rings.reset();
        check(after.accepts(before),"turn a static map on a direct clock jump",0);
        const auto reject = [&](auto change) {
            auto different = after;
            change(different);
            check(!different.accepts(before),"reject changed orbital exposure",0);
        };
        reject([&](auto& v) {v.epoch = before.epoch;});
        reject([](auto& v) {v.epoch = std::numeric_limits<double>::infinity();});
        reject([](auto& v) {v.sphere.turn = std::numeric_limits<double>::quiet_NaN();});
        reject([](auto& v) {v.sphere.name += "2";});
        auto drift = after;
        drift.sphere.axis[0] += .0007;
        drift.sphere.light->toward[2] -= .00033;
        check(drift.accepts(before),"small orbital changes retain a metered starting point",0);
        reject([](auto& v) {v.sphere.axis[0] += .0008; v.sphere.axis[1] += .0008;});
        reject([](auto& v) {v.sphere.light->toward[0] -= .002;});
        reject([](auto& v) {v.sphere.axis[1] = std::numeric_limits<double>::quiet_NaN();});
        reject([](auto& v) {v.sphere.light->strength *= 2;});
        reject([](auto& v) {v.camera.filmScale *= .5f;});
        reject([](auto& v) {v.picture.digest = "other";});
        reject([](auto& v) {v.picture.relief = 1;});
        reject([](auto& v) {v.adapts = false;});
        after.epoch = before.epoch - 900;
        check(after.accepts(before),"direct clock rewind",0);
        before.preview = true;
        check(!after.accepts(before),"live preview still requires the same epoch",0);
    }
    old.sphere.sheet = Distant::Sheet{"map.png",1.1,.5,.01,{1,1,1}};
    old.picture.sheet = {9,16,8,"optical"};
    check(!view.accepts(old),"added sheet resets exposure",0);
    view.sphere.sheet = old.sphere.sheet;
    view.picture.sheet = old.picture.sheet;
    ++view.picture.sheet.texture;
    check(view.accepts(old),"same sheet at another index",0);
    refuse([](auto& v) {v.sphere.sheet->drift *= 2;});
    refuse([](auto& v) {v.sphere.sheet->depth16 = true;});
    refuse([](auto& v) {v.sphere.sheet->thickness = .0001;});
    refuse([](auto& v) {v.picture.sheet.digest = "changed";});
    refuse([](auto& v) {v.sphere.sheet->fractions = std::array<double,4>{.1,.2,.3,.4};});
    old.sphere.sheet->thickness = view.sphere.sheet->thickness = .001;
    old.sphere.sheet->repeats = view.sphere.sheet->repeats = 512;
    old.picture.detail = view.picture.detail = {12,64,64,"tile"};
    check(view.accepts(old),"unchanged repeating detail",0);
    refuse([](auto& v) {v.sphere.sheet->repeats *= 2;});
    refuse([](auto& v) {v.sphere.sheet->upperDrift = 0.;});
    refuse([](auto& v) {v.sphere.sheet->flow.emplace();});
    refuse([](auto& v) {v.sphere.sheet->taper = .5;});
    refuse([](auto& v) {v.picture.detail.digest = "changed";});
    old.sphere.veil = Distant::Veil{1.2,1.3,.5,{1,.5,0}};
    check(!view.accepts(old),"adding an optical veil resets exposure",0);
    view.sphere.veil = old.sphere.veil;
    check(view.accepts(old),"unchanged veil",0);
    refuse([](auto& v) {v.sphere.veil.reset();});
    refuse([](auto& v) {v.sphere.veil->depth *= 2;});
    refuse([](auto& v) {v.sphere.veil->inner += .01;});
    refuse([](auto& v) {v.sphere.veil->outer += .01;});
    refuse([](auto& v) {v.sphere.veil->albedo[1] = .6;});
    EpochFocus flip{1,{0,-1,0},0,*focus.light};
    const auto inverted = flip.follow(*attached,sky,reason);
    check(inverted && close(inverted->worldUp(),{0,-1,0},1e-12) &&
          close(inverted->worldForward(),{0,0,1},1e-12), "inverted pole",0);
    if (!inverted) return;
    flip.apply(focus);
    EpochFocus restore{1,{0,1,0},0,*focus.light};
    const auto restored = restore.follow(*inverted,sky,reason);
    check(restored && close(restored->world(),start,1e-6) &&
          close(restored->worldForward(),camera.worldForward(),1e-12) &&
          close(restored->worldUp(),camera.worldUp(),1e-12), "reverse both changes",0);

    Vec near = focus.at;
    near[2] += focus.radius*1.0001;
    camera.setDistance(float(focus.radius*1.0001));
    camera.stand(LandFrame::above(near),near,{0,0,-1},{1,0,0});
    focus.sheet = Distant::Sheet{"depth.png",1.0001,.5,0,{1,1,1}};
    check(!request->follow(camera,sky,reason), "thin sheet retains the usual camera margin",0);
    focus.sheet->thickness = .000025;
    check(request->follow(camera,sky,reason) && distant::outside(sky,near) == near,
          "rotate and move through a band below the usual margin",0);
    const auto range = distant::zoomRange(focus,focus.at,{0,0,-1});
    camera.zoom(1,range.first,range.second);
    const auto radius = [&] {return distant::away(focus.at,camera.world()).far/focus.radius;};
    check(std::abs(radius()-1-.0001*std::exp(-.1)) < 2e-7,"wheel scales the gap above the solid",radius());
    camera.zoom(200,range.first,range.second);
    check(std::abs(radius()-1.000002) < 2e-7 && request->follow(camera,sky,reason),
          "rotation remains available at the wheel stop",radius());
    auto clear = command;
    clear.append("eyJzaGVldCI6bnVsbH0");
    const auto remove = EpochFocus::read(clear,sky,reason,{},std::vector<distant::Surface>(sky.size()));
    check(remove && !remove->follow(camera,sky,reason) && focus.sheet,
          "removing the band would put this camera inside the larger safety margin",0);
    near[2] = focus.at[2]+focus.radius;
    camera.stand(LandFrame::above(near),near,{0,0,-1},{1,0,0});
    check(!request->follow(camera,sky,reason) &&
          std::abs(distant::away(focus.at,distant::outside(sky,near)).far/focus.radius-1.000002) < 1e-10,
          "a band still keeps the camera outside the sphere",0);
}

static void replaceSheet() {
    QTemporaryDir dir;
    QImage image(4,2,QImage::Format_RGBA8888);
    image.fill(QColor(127,255,0));
    const auto path = dir.filePath("map.png");
    check(dir.isValid() && image.save(path),"write optical fixture",0);
    distant::Surface pixels;
    pixels.identify(image);
    const auto hash = QString::fromLatin1(pixels.digest);
    std::vector<Distant> sky(1);
    auto& globe = sky[0];
    globe.name = "globe";
    globe.at = {0,0,1e7};
    globe.radius = 500;
    globe.focus = 1000;
    std::vector<distant::Surface> pictures(1);
    const QJsonObject tile{{"picture","map.png"},{"rgbaSha256",hash},{"width",4},{"height",2},{"repeats",4}};
    QJsonObject sheet{{"picture","map.png"},{"rgbaSha256",hash},{"width",4},{"height",2},
                      {"precision",16},{"radiusRatio",1.1},{"thicknessRatio",.01},{"depth",1.5},
                      {"albedo",QJsonArray{1,.9,.8}},{"driftRadPerSec",.002},{"detail",tile},
                      {"fractions",QJsonArray{.1,.2,.3,.4}},{"upperDriftRadPerSec",-.001},
                      {"flow",QJsonArray{.001,.05,10.,-.04,5.}}};
    QString reason;
    const auto stage = [&](QJsonValue value, double ground = 1e6) {
        const QJsonDocument data(QJsonObject{{"sheet",value}});
        const auto token = data.toJson(QJsonDocument::Compact).toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
        const QJsonArray command{"epoch-focus",1,1,60,0,"globe",0,0,1e7,500,1000,0,1,0,90,1,0,0,.5,QString::fromLatin1(token)};
        return EpochFocus::read(command,sky,reason,dir.filePath("world.scene"),pictures,ground);
    };
    for (const auto& [key,bad] : std::vector<std::pair<QString,QJsonValue>>{
             {"picture","../map.png"},{"picture",path},{"picture","missing.png"},{"rgbaSha256",QString(64,'0')},
             {"precision",12},{"width",2},{"height",0},{"radiusRatio",1.001},{"thicknessRatio",1e-9},
             {"depth",false},{"driftRadPerSec",2},{"albedo",QJsonArray{0,0}},{"detail",QJsonObject{}},
             {"fractions",QJsonArray{1,1,1,1}},{"upperDriftRadPerSec",2},{"flow",QJsonArray{0,1,0,0,0}},
             {"unknown",true}}) {
        auto invalid = sheet;
        invalid[key] = bad;
        check(!stage(invalid) && !globe.light && !globe.sheet && !globe.turn,"refuse bad "+key.toStdString(),0);
    }
    check(!stage(false) && !stage(sheet,1e7-540),"bad absence or intersection refused",0);
    globe.veil = Distant::Veil{1.1,1.2,.1,{.5,.5,.5}};
    check(!stage(sheet),"conflicting veil refused",0);
    globe.veil.reset();
    const auto add = stage(sheet);
    check(add && add->sheet && !globe.sheet && !globe.light,"stage an added layer before mutating the focus",0);
    if (!add || !add->sheet) return;
    const auto& update = *add->sheet;
    check(update.base.upload.size()==1 && update.base.upload[0].kind==texture::Kind::Value16 &&
          update.detail.upload.size()==1 && update.detail.upload[0].kind==texture::Kind::Value,
          "stage filtered 16-bit depth and compressed detail separately",0);
    auto& map = pictures[0];
    map.sheet = update.base.info;
    map.sheet.texture = 5;
    map.detail = update.detail.info;
    map.detail.texture = 6;
    add->apply(globe);
    const auto report = distant::report(sky,pictures,false,60)["spheres"].toArray()[0].toObject()["sheet"].toObject();
    check(report["rgbaSha256"] == hash && report["precision"] == 16 && report["phaseRad"] == .12 &&
          report["upperPhaseRad"] == -.06 && report["detail"].toObject()["rgbaSha256"] == hash &&
          globe.light && globe.light->strength == .5 && globe.focus == 1000,"one optical and light receipt",0);
    auto tapered = sheet;
    tapered["taper"] = 0;
    check(!stage(tapered),"a taper cannot share the two drift rates",0);
    tapered.remove("flow");
    tapered.remove("upperDriftRadPerSec");
    for (double k : {0.,.75}) {
        tapered["taper"] = k;
        const auto swap = stage(tapered);
        check(swap && swap->sheet->layer->taper == k && swap->sheet->base.upload.empty() &&
              swap->sheet->detail.upload.empty(),"replace taper without replacing maps",k);
    }
    for (const auto& bad : {QJsonValue(false),QJsonValue(-.01),QJsonValue(.751)}) {
        tapered["taper"] = bad;
        check(!stage(tapered),"reject invalid taper in a live replacement",0);
    }
    sheet["radiusRatio"] = 1.2;
    const auto moved = stage(sheet);
    check(moved && moved->sheet->base.upload.empty() && moved->sheet->detail.upload.empty() &&
          moved->sheet->base.info.texture == 5 && moved->sheet->layer->ratio == 1.2,
          "geometry change reuses both immutable images",0);
    check(image.save(dir.filePath("same.png")),"write identical copy",0);
    sheet["picture"] = "same.png";
    const auto copy = stage(sheet);
    check(copy && copy->sheet->base.upload.empty() && copy->sheet->base.info.texture == 5,
          "verify a new filename and preserve matching pixels",0);
    sheet.remove("precision");
    const auto changed = stage(sheet);
    check(changed && changed->sheet->base.upload.size()==1 &&
          changed->sheet->base.upload[0].kind==texture::Kind::Value,
          "precision change requires an upload even with identical RGBA",0);
    sheet["precision"] = 16;
    image.fill(QColor(128,0,0));
    pixels.identify(image);
    check(image.save(dir.filePath("next.png")),"write replacement",0);
    sheet["picture"] = "next.png";
    check(!stage(sheet),"reject new file with stale digest before reusing anything",0);
    sheet["rgbaSha256"] = QString::fromLatin1(pixels.digest);
    const auto next = stage(sheet);
    check(next && next->sheet->base.upload.size()==1 && next->sheet->detail.upload.empty() &&
          next->sheet->base.info.digest != map.sheet.digest && next->sheet->detail.info.texture == 6,
          "new depth leaves the tile in place",0);
    const auto clear = stage(QJsonValue::Null);
    check(clear && clear->sheet && !clear->sheet->layer && globe.sheet,"explicit removal is staged",0);
    if (clear) clear->apply(globe);
    check(!globe.sheet && stage(sheet),"add again after absence",0);
}

int main(int count, char** argument) {
    followFocus();
    replaceSheet();
    check(distant::canProject(true, 0, false, 1), "sky in a normal picture", 0);
    check(!distant::canProject(true, .1, false, 1), "resumed open lens cannot submit sky", 0);
    check(!distant::canProject(false, 0, false, 1), "diagnostic view cannot submit sky", 0);
    check(!distant::canProject(true, 0, true, 1), "thermal emission cannot submit sky", 0);
    check(!distant::canProject(true, 0, false, 3), "sliced frame cannot submit sky", 0);
    {
        // The focus may follow the reporting limit. The picture bytes include
        // alpha but exclude scanline padding, metadata and the file name.
        std::vector<Distant> bodies(20);
        for (size_t i=0; i<bodies.size(); ++i) bodies[i].name = std::to_string(i);
        auto& focus = bodies.back();
        focus.at = {1e14, -2, 3}, focus.radius = 1234.25, focus.focus = 1000;
        focus.axis = {1,0,0}, focus.turn = -distant::pi/3;
        bodies[0].picture = "private/other.png";
        focus.picture = "private/path.png";
        std::vector<distant::Surface> maps(bodies.size());
        uchar bytes[]{0,1,2,3,4,5,6,7,99,99,99,99,8,9,10,11,12,13,14,15,99,99,99,99};
        auto& map = maps.back();
        map.color = 5, map.relief = 6, map.range = .125f;
        map.identify(QImage(bytes,2,2,12,QImage::Format_RGBA8888));
        const auto report = distant::report(bodies,maps);
        const auto items = report["spheres"].toArray();
        const auto first = items[0].toObject();
        check(items.size() == 16 && report["count"] == 20 && items[15]["id"] == "14",
              "bounded report in stable order",items.size());
        check(first["id"] == "19" && report["focusId"] == first["id"] && report["metresPerUnit"] == 1000 &&
              first["center"].toArray() == QJsonArray{1e14,-2,3} && first["radius"] == 1234.25 &&
              first["axis"].toArray() == QJsonArray{1,0,0} && std::abs(first["turnDeg"].toDouble()+60) < 1e-9,
              "focus survives truncation with its actual pose and scale",0);
        QJsonObject camera;
        distant::describeFocus(camera,focus);
        check(camera["body"] == first["id"] && camera["bodyRadius"] == first["radius"] &&
              camera["metresPerUnit"] == report["metresPerUnit"] && camera["bodyCenter"] == first["center"],
              "camera bounds agree with the applied sphere in scene units",0);
        const auto picture = first["picture"].toObject();
        check(picture["status"] == "loaded" && picture["width"] == 2 && picture["height"] == 2 &&
              picture["rgbaSha256"] == "be45cb2605bf36bebde684841a28f0fd43c69850a3dce5fedba69928ee3a8991" &&
              picture["reliefApplied"].toBool() && picture["reliefRange"] == .125 &&
              !QJsonDocument(report).toJson().contains("private"), "decoded RGBA8 digest and relief",0);
        check(items[1]["picture"]["status"] == "unloaded" && items[2]["picture"]["status"] == "absent",
              "missing and omitted pictures differ",0);
        maps[0] = map;
        maps[0].relief = 0;
        focus.focus = 0;
        const auto plain = distant::report(bodies,maps);
        const auto color = plain["spheres"][0]["picture"].toObject();
        check(!plain.contains("metresPerUnit") && !plain.contains("focusId") &&
              color["status"] == "loaded" && !color["reliefApplied"].toBool() && !color.contains("reliefRange"),
              "colour only and no supplied scale",0);
    }
    {
        const guides::View view{{0,0,0},{0,0,-1},{0,1,0},800,600,500,10,false};
        const auto p = view.project({1,2,-10});
        check(p.x == 450 && p.y == 200, "the guides use the camera lens", p.x);
        auto tipped = view;
        tipped.top = {1,0,0};
        const auto q = tipped.project({1,2,-10});
        check(q.x == 300 && q.y == 250, "rolling turns the guides with the view", q.x);
        check(guides::behind({0,0,-12},{0,0,-10},1) && !guides::behind({0,0,-8},{0,0,-10},1),
              "a track in front remains visible", 0);
        check(guides::extent({{}, {1,0,0}, {0,9,0}}) == 9 && guides::extent({{}, {0,9,0}, {1,0,0}}) == 9,
              "the larger path axis in either order",0);
        guides::Canvas c{{},1};
        parametric::Distant visible;
        visible.at = {0,0,-10}, visible.radius = 1, visible.name = "companion";
        guides::draw(c,view,{visible},{},true);
        check(!c.hit({400,300}), "hidden bodies cannot be picked",0);
        check(guides::pick(view.eye,view.forward,{visible},{0},0) == 0 &&
              !guides::pick(view.eye,view.top,{visible},{0},0) &&
              !guides::pick({0,0,10},view.forward,{visible},{0},1), "disc, empty and occluded",0);
        const auto compassOnly = c.items.size();
        c.items.clear();
        guides::draw(c,view,{visible},{0},true);
        check(c.hit({400,300}) == 0 && c.hit({400,234}) == 0 && !c.hit({30,30}), "bracket, label and background",0);
        check(c.items.size() > compassOnly, "only a rendered companion gets a label",0);
        c.items.resize(guides::limit);
        guides::draw(c,view,{visible},{0},true);
        check(!c.hit({400,300}), "no invisible target when the guide buffer fills",0);
        c.items.clear();
        auto close = view;
        close.eye = {0,0,parametric::Planet::radius+10};
        guides::Standpoint map;
        map.lights.push_back({0,0,1});
        const guides::Vec preview{1,0,0};
        map.draw(c,close,7,&preview);
        const auto applied = c.items.at(0);
        c.items.clear();
        map.draw(c,close,7);
        const auto original = c.items.at(0);
        check(applied.low != original.low || applied.high != original.high || applied.scale != original.scale,
              "hatching follows the applied preview direction without changing the saved map",0);
        c.items.clear();
        map.lights.push_back({0,0,1});
        const guides::Vec second{0,1,0};
        map.draw(c,close,7,&preview,&second);
        check(c.items.size() == 2 && c.items[0].low == applied.low && c.items[0].high == applied.high &&
              (c.items[1].low != original.low || c.items[1].high != original.high || c.items[1].scale != original.scale),
              "both overlay directions follow the same preview",0);
        c.items.clear();
        map.lights.clear();
        const auto angle = .2*distant::pi/180;
        map.paths.push_back({{-std::sin(angle),0,std::cos(angle)},{std::sin(angle),0,std::cos(angle)}});
        map.draw(c,close,7);
        check(!c.items.empty(), "visible arc with both endpoints beyond the horizon",0);
        c.items.clear();
        guides::track(c,view,{{0,0,-1},{3,0,0},{0,1,3}}, {}, 0);
        check(c.items.size() > 60, "a track across the near plane", c.items.size());
        for (auto& item : c.items)
            check(item.x>=-.01 && item.x<=800.01 && item.a>=-.01 && item.a<=800.01 &&
                  item.y>=-.01 && item.y<=600.01 && item.b>=-.01 && item.b<=600.01,
                  "track stays in the viewport",item.x);
        c.items.clear();
        guides::segment(c,view,{-800,-300,-1},{400,300,1});
        check(c.items.size() == 1 && std::abs(c.items.front().x) < .01 && c.items.front().a == 400,
              "an edge entering from behind the eye is clipped at the left", c.items.size());
    }
    constexpr double earth = parametric::Planet::radius, moon = 1737400;
    const Vec x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1};
    const LandFrame plain;
    {
        Distant body;
        body.radius = 1;
        body.sheet = Distant::Sheet{"depth.png",1.2,.5,.01,{1,0,0}};
        distant::Eye eye{{0,0,4},{0,0,-1},.0001,.5,false};
        const auto upload = [&](uint texture, double seconds, uint detail = 0) {
            const auto b = distant::seen(body,eye,plain,{0,0,1},texture,seconds,detail).value();
            glsl::DistantBody g;
            std::memcpy(static_cast<void*>(&g), &b, sizeof(g));
            return g;
        };
        auto g = upload(1,0);
        const auto probe = [&](glsl::vec3 dir) {
            glsl::vec3 light;
            float left = 1;
            glsl::distantSeen(g,dir,{.0001,0,0},{0,-.0001,0},1e8,1e-8,.0047f,light,left);
            return std::pair{light,left};
        };
        const glsl::vec3 center{0,0,-1};
        const auto [lit,left] = probe(center);
        check(left == 0 && std::abs(lit.x-1) < 1e-6 && std::abs(lit.y-std::exp(-1.)) < 1e-6,
              "normal incidence crosses the sheet toward the star and the eye",lit.y);
        const double sine = 1.1/4, facing = std::sqrt(1-std::pow(1.1/1.2,2));
        const auto [limb,through] = probe({sine,0,-std::sqrt(1-sine*sine)});
        check(limb.x > 0 && limb.y == 0 && std::abs(through-std::exp(-1/facing)) < 1e-5,
              "two sheet crossings outside the solid limb",through);
        g.sun = {0,0,-1};
        check(probe(center).first.x == 0,"sphere shields the sheet at night",0);
        g = upload(2,0);
        g.sun = {.8,0,.6};
        const auto shadow = probe(center).first.y;
        check(shadow < .4 && shadow > .2,"sun ray crosses the eastern patch while the eye sees a hole",shadow);
        g = upload(2,10);
        check(probe(center).first.y > .99,"eastward drift leaves the meridian clear",0);
        g = upload(2,-10);
        check(std::abs(probe(center).first.y-lit.y) < 1e-6,"negative time moves the patch west",0);
        g = upload(1,1e12);
        check(std::abs(g.phase-std::remainder(1e10,2*M_PI)) < 1e-6,"wrap the epoch before narrowing",g.phase);
        g = upload(0,0);
        check(g.sheet == 0 && probe(center).first.y > .99,"unloaded sheet leaves the sphere intact",0);

        // Blue scatters once in the veil. At normal incidence integrating
        // exp(-2*tau)/4 from 0 to .4 gives the blue excess over green.
        const auto chord = [](double r, double impact) {return std::sqrt(std::max(0.,r*r-impact*impact));};
        body.veil = Distant::Veil{1.3,1.4,.4,{0,0,1}};
        g = upload(0,0);
        const auto haze = probe(center).first;
        check(std::abs(haze.y-std::exp(-.8)) < 1e-6 &&
              std::abs(haze.z-haze.y-.125*(1-std::exp(-.8))) < 1e-6,"sun and eye cross the veil",haze.z);
        g.sun = {.8,0,.6};
        const double slant = 4*(chord(1.4,.8)-chord(1.3,.8));
        check(std::abs(probe(center).first.y-.6*std::exp(-.4-slant)) < 1e-6,
              "oblique incident light crosses the curved layer",slant);
        g.sun = {0,0,-1};
        check(probe(center).first.z == 0,"sphere shields the veil at night",0);
        for (double thickness : {0.,.02}) {
            body.sheet->thickness = thickness;
            g = upload(1,0);
            const auto combined = probe(center).first;
            check(std::abs(combined.x-std::exp(-.8)) < 1e-5 && std::abs(combined.y-std::exp(-1.8)) < 1e-5,
                  "both incident and returning sheet light cross the veil",combined.x);
            for (double impact : {1.1,1.26,1.33,1.405}) {
                const double x = impact/4;
                const auto [color,pass] = probe({x,0,-std::sqrt(1-x*x)});
                const double veilPath = 8*(chord(1.4,impact)-chord(1.3,impact));
                const double sheetPath = thickness > 0 ? (chord(1.21,impact)-chord(1.19,impact))/thickness
                                       : impact < 1.2 ? 1.2/chord(1.2,impact) : 0;
                check(std::abs(pass-std::exp(-veilPath-sheetPath)) < 2e-5 && (color.z > 0) == (impact < 1.4),
                      "layered transmission and scatter beyond the solid limb",pass);
            }
        }
        eye.at = {0,0,1.35};
        eye.forward = {0,0,1};
        g = upload(0,0);
        check(g.reach > 4,"veil remains visible facing away from the sphere",g.reach);
        const auto outward = probe({0,0,1});
        check(std::abs(probe(center).first.y-std::exp(-.6)) < 1e-6 &&
              std::abs(outward.second-std::exp(-.2)) < 1e-6 && outward.first.z > 0,
              "inward and outward paths starting halfway into a veil",outward.second);
        eye.at = {0,0,1.1};
        g = upload(0,0);
        check(std::abs(probe({0,0,1}).second-std::exp(-.4)) < 1e-6,
              "looking outward across the entire veil",g.veilOffset);
        eye.at = {0,0,4};
        eye.forward = {0,0,-1};
        body.veil.reset();

        // Compare the same shader with exact Beer paths through uniform
        // material. Red scatters, green sees only the lit white surface.
        body.sheet->thickness = .02;
        g = upload(1,0);
        for (double impact : {1.1,1.189,1.195,1.205,1.211}) {
            const double x = impact/4;
            const auto [color,pass] = probe({x,0,-std::sqrt(1-x*x)});
            const double path = 2*(chord(1.21,impact)-chord(1.19,impact));
            check(std::abs(pass-std::exp(-.5*path/.02)) < 2e-5 && std::isfinite(color.x),
                  "grazing chord crosses both halves or misses",pass);
        }
        // Resolve each radial boundary in double precision independently
        // of the shader's four horizontal samples. Include an empty quarter.
        const std::array<double,4> fractions{.1,0,.35,.55};
        body.sheet->fractions = fractions;
        const auto optical = [&](double impact, double base, double h, double until) {
            double sum = 0;
            for (int i=0; i<4; ++i) {
                const double low = std::min(until,base+.25*i*h);
                const double high = std::min(until,base+.25*(i+1)*h);
                sum += fractions[i]*(chord(high,impact)-chord(low,impact))*4/h;
            }
            return .5*sum;
        };
        g = upload(1,0);
        for (double impact : {1.1,1.189,1.192,1.198,1.202,1.207,1.211}) {
            const double x = impact/4;
            const auto [color,pass] = probe({x,0,-std::sqrt(1-x*x)});
            const double expected = std::exp(-2*optical(impact,1.19,.02,1.21));
            check(std::abs(pass-expected) < 2e-5 && std::isfinite(color.x),
                  "both halves through a profiled band",pass-expected);
        }
        g.sun = {.8,0,.6};
        check(std::abs(probe(center).first.y-.6*std::exp(-.5-optical(.8,1.19,.02,1.21))) < 2e-6,
              "oblique surface shadow integrates the same fractions",probe(center).first.y);

        // Opposite rates put a patch on only one half of the column.
        // The view takes four steps and the oblique shadow just one.
        body.sheet->upperDrift = -.01;
        const double lower = optical(.8,1.19,.02,1.2);
        const double upper = optical(.8,1.19,.02,1.21)-lower;
        for (double seconds : {40.,-40.,40.}) {
            g = upload(2,seconds);
            const auto normal = probe(center).first;
            const double share = seconds > 0 ? .9 : .1;
            check(std::abs(normal.y-std::exp(-share)) < 2e-6 && std::abs(normal.x-1) < 2e-6,
                  "view, scatter and shadow follow the same drifting half on rewind",normal.y);
            g.sun = {.8,0,.6};
            const double expected = .6*std::exp(-.5*share-(seconds > 0 ? upper : lower));
            check(std::abs(probe(center).first.y-expected) < 2e-6,
                  "one oblique light sample spans both phases",probe(center).first.y);
        }
        g = upload(2,200);
        for (double impact : {1.189,1.198,1.202}) {
            const double x = impact/4;
            const double expected = std::exp(-2*(optical(impact,1.19,.02,1.21)-optical(impact,1.19,.02,1.2)));
            const double pass = probe({x,0,-std::sqrt(1-x*x)}).second;
            check(std::abs(pass-expected) < 2e-5,"only outer material visible on both grazing halves",pass);
        }
        // Sharing the moving map prevents a duplicate edge in the rendered
        // column. Both the eye and an oblique light cross it on rewind.
        body.sheet->flow = std::array<double,5>{.01,.08,3.,-.06,-7.};
        for (double t : {40.,-40.,40.}) {
            g = upload(2,t);
            const double expected = t > 0 ? 1. : std::exp(-1.);
            check(std::abs(probe(center).first.y-expected) < 2e-6,
                  "one flowing edge across both halves on view and shadow rays",t);
            g.sun = {.8,0,.6};
            const double slant = t > 0 ? .6 : .6*std::exp(-.5-lower-upper);
            check(std::abs(probe(center).first.y-slant) < 2e-6,"flow casts one oblique shadow",t);
        }
        for (double t : {1e12,-1e12}) {
            g = upload(2,t);
            for (double y : {-.5,.25}) {
                const double phase = std::remainder(.01*t,2*M_PI)
                    +.08*std::sin(std::remainder(3*t,2*M_PI))*std::sin(11*y)
                    -.06*std::sin(std::remainder(-7*t,2*M_PI))*std::cos(23*y);
                check(g.flow && std::abs(glsl::sheetLongitude(g,{0,y,std::sqrt(1-y*y)})+phase) < 1e-6,
                      "shared longitude wraps in double precision before latitude terms",y);
            }
        }
        body.sheet->flow.reset();
        g = upload(2,1e12);
        check(std::abs(g.upperPhase-std::remainder(-1e10,2*M_PI)) < 1e-6,
              "wrap the independent epoch before narrowing",g.upperPhase);
        body.sheet->fractions = std::array<double,4>{.25,.25,.25,.25};
        body.sheet->upperDrift = 0.;
        g = upload(2,-40);
        check(std::abs(probe(center).first.y-std::exp(-.5)) < 2e-6,
              "stationary outer half of a uniform profile",probe(center).first.y);
        body.sheet->upperDrift.reset();
        body.sheet->fractions.reset();
        g = upload(2,0);
        g.sun = {.8,0,.6};
        const double path = chord(1.21,.8)-chord(1.19,.8);
        check(std::abs(probe(center).first.y-.6*std::exp(-.5*path/.02)) < 1e-6,
              "oblique illumination samples a different column",probe(center).first.y);
        g = upload(2,10);
        check(probe(center).first.y > .99,"drifting band leaves the meridian clear",0);
        body.sheet->depth = 100;
        g = upload(1,0);
        check(std::abs(probe(center).first.x-1) < 1e-5,"opaque lit skin",probe(center).first.x);
        g.sun = {0,0,-1};
        check(probe(center).first.x == 0,"solid shadows the band",0);

        body.sheet->ratio = 1.00009832;
        body.sheet->thickness = .00002466;
        body.sheet->depth = .5;
        const double h = body.sheet->thickness, base = body.sheet->ratio-.5*h, top = base+h;
        body.sheet->fractions = fractions;
        for (int i=-10; i<=110; ++i) {
            const double r = base+h*i/100.;
            eye.at[2] = r;
            g = upload(1,0);
            const double tau = optical(0,base,h,r);
            const auto down = probe(center).first;
            const auto [up,pass] = probe({0,0,1});
            check(std::abs(down.y-std::exp(-.5-tau)) < 1e-5 &&
                  std::abs(pass-std::exp(tau-.5)) < 1e-5 && std::isfinite(up.x),
                  "eye inside a thin profiled band, including the empty layer",pass);
        }
        body.sheet->upperDrift = -.01;
        eye.at[2] = base+.5*h;
        g = upload(2,40);
        check(std::abs(probe({0,0,1}).second-std::exp(-.45)) < 1e-5 &&
              std::abs(probe(center).first.y-std::exp(-.45)) < 1e-5,
              "an eye at the interface sees clear material below and a shadow from above",probe(center).first.y);
        body.sheet->upperDrift.reset();
        body.sheet->fractions.reset();
        for (int i=-10; i<=110; ++i) {
            const double eyeRadius = base+h*i/100., fraction = std::clamp(i/100.,0.,1.);
            eye.at[2] = eyeRadius;
            g = upload(1,0);
            const auto down = probe(center).first;
            const auto [up,pass] = probe({0,0,1});
            const double outward = std::exp(-.5*(1-fraction));
            check(std::abs(down.x-outward) < 1e-5 && std::abs(down.y-std::exp(-.5*(1+fraction))) < 1e-5 &&
                  std::abs(up.x-(1-fraction)*outward) < 1e-5 && std::abs(pass-outward) < 1e-5,
                  "continuous normal paths above, within and below a narrow band",down.x-outward);
            const double impact = eyeRadius*.8;
            const double toEye = chord(std::clamp(eyeRadius,base,top),impact)-chord(base,impact);
            g.sun = {-.8,0,.6};
            const auto oblique = probe({.8,0,-.6}).first;
            const double incoming = chord(top,impact)-chord(base,impact);
            check(std::abs(oblique.y-chord(1,impact)*std::exp(-.5*(toEye+incoming)/h)) < 1e-5,
                  "oblique partial chord and full shadow",oblique.y);
        }
        eye.at[2] = top-.1*h;
        eye.forward = {0,0,1};
        const auto out = distant::seen(body,eye,plain,{0,0,1},1);
        check(out && out->reach > 4,"outward view sees the upper half even with the centre behind",0);

        double worst = 0;
        for (int i=-8192; i<=8192; ++i) {
            const double angle = M_PI*i/8192;
            const double found = glsl::bandAngle(std::sin(angle),std::cos(angle));
            worst = std::max(worst,std::abs(std::remainder(found-angle,2*M_PI)));
        }
        check(worst < 4e-7,"detail angles resolve small tile texels",worst);
        body.sheet->repeats = 4096;
        eye.forward = {0,0,-1};
        eye.at[2] = top+h;
        g = upload(1,0,3);
        check(g.detail == 3 && std::abs(probe(center).first.y-std::exp(-2.)) < 1e-5,
              "uniform detail modulates both view and shadow",probe(center).first.y);
        const double period = 2*M_PI/body.sheet->repeats;
        body.sheet->fractions = fractions;
        body.sheet->upperDrift = -.01;
        g = upload(1,.25*period/body.sheet->drift,4);
        check(std::abs(probe(center).first.y-std::exp(-1.8)) < 1e-5,
              "opposite detail strips in view and surface shadow",probe(center).first.y);
        // Rotate the upper detail tile even with equal rates and density.
        // At a quarter period only the rotated sample has positive depth.
        body.sheet->flow.emplace();
        body.sheet->upperDrift = body.sheet->drift;
        body.sheet->fractions = std::array<double,4>{.25,.25,.25,.25};
        g = upload(1,.25*period/body.sheet->drift,4);
        check(std::abs(probe(center).first.y-std::exp(-1.)) < 1e-5,
              "equal phases still resolve two detail tiles in the view and shadow",probe(center).first.y);
        const auto segment = [&](double distance) {
            glsl::coarseReads = glsl::detailReads = 0;
            return glsl::bandSegment(g,{.25,.75,.875},0,1,{0,0,1},1e-6,distance,{.0001,-.0002,0},1,1);
        };
        check(std::abs(segment(0)-.75) < 1e-6 && glsl::coarseReads == 1 && glsl::detailReads == 2 &&
              glsl::lastU < 0 && glsl::lastV < 0 && glsl::lastDx < 0 && glsl::lastDy < 0,
              "one coarse sample plus two path-weighted tiles with reversed upper gradients",glsl::lastDx);
        check(segment(1000) == .5 && glsl::coarseReads == 1 && !glsl::detailReads,
              "unresolved flow keeps a single coarse lookup",0);
        body.sheet->flow.reset();
        body.sheet->upperDrift.reset();
        body.sheet->fractions.reset();
        g = upload(1,0,3);
        const auto depthAt = [&](glsl::vec3 n, double tiles) {
            float inset;
            return glsl::bandDepth(g,n,1e-6,tiles*period/g.diagonal,{.0001,-.0002,0},0.,inset);
        };
        check(depthAt({0,0,1},0) == 1 && std::abs(glsl::lastDx-.0001/period) < 1e-6 &&
              std::abs(glsl::lastDy-.0002/period) < 1e-6,"slanted path supplies both gradients",glsl::lastDx);
        check(depthAt({0,1,0},0) == .5 && depthAt({0,0,1},1.5) == .5 &&
              std::abs(depthAt({0,0,1},.875)-.75) < 1e-6,"neutral poles and continuous orbital fade",0);
        depthAt({0,.5,std::sqrt(.75)},0);
        check(std::abs(glsl::lastV-body.sheet->repeats/6.) < 1e-4,"half as many vertical repeats",glsl::lastV);
        g = upload(1,0,0);
        check(g.detail == 0 && std::abs(probe(center).first.y-std::exp(-1.)) < 1e-5,
              "missing detail leaves the base intact",probe(center).first.y);
        {
            auto local = upload(1,0,5);
            local.taper = .5f;
            local.sheetRadius = 1.125f;
            local.thickness = .125f;
            const float tip = local.sheetRadius+.5f*local.thickness;
            const auto length = [&](float from, float to, float distance = 0.f) {
                return glsl::bandSegment(local,glsl::bandCuts(local,tip),from*.125f,(to-from)*.125f,
                                         {0,0,1},0,distance,{0,0,-1},.125f,tip);
            };
            glsl::detailReads = 0;
            check(length(0,.1f) == 0 && length(.9f,1) == 0 && glsl::detailReads == 2,
                  "taper clears both margins with one lookup per segment",glsl::detailReads);
            check(std::abs(length(0,1)-.5f)<1e-6 && std::abs(length(.125f,.5f)-.25f)<1e-6 &&
                  std::abs(length(0,.1f,1000)-.05f)<1e-6,
                  "contracted column conserves depth and returns to full support at distance",length(0,1));
            local.density[0]=2; local.density[1]=0; local.density[2]=0; local.density[3]=2;
            check(std::abs(length(.25f,.3125f)-1.f/12)<1e-6 &&
                  length(.33f,.67f)==0 && std::abs(length(0,1)-.5f)<1e-6,
                  "optical support can move into a formerly empty cell without filling a gap",length(.25f,.3125f));
            local.density[0]=0; local.density[3]=4;
            check(std::abs(length(.03125f,.21875f)-.5f)<1e-6 &&
                  glsl::taperedPath(local,.01f,0,.01f,.25f)==0,
                  "asymmetric centroid and grazing ray outside the contracted top",length(.03125f,.21875f));
        }
        // The view is in a clear strip. The oblique light passes through
        // the adjacent dense strip, even below the base. One repeat later
        // and on rewind the same optical path must give the same shadow.
        eye.at[2] = base-h;
        const auto shade = [&](double phase) {
            g = upload(1,phase/body.sheet->drift,4);
            g.sun = {.8,0,.6};
            return probe(center).first.y;
        };
        const double shadowed = shade(.03*period);
        const double midpoint = .5*(chord(top,.8)+chord(base,.8))-.6;
        const double split = shade(std::atan2(.8*midpoint,1+.6*midpoint));
        check(std::abs(split-.6*std::exp(-.5*(chord(top,.8)-chord(base,.8))/h)) < 1e-5,
              "a strip edge bisects the slanted shadow path",split);
        check(std::abs(shadowed-.6*std::exp(-(chord(top,.8)-chord(base,.8))/h)) < 1e-5 &&
              std::abs(shade(.25*period)-.6) < 1e-5 && shade(1.03*period) == shadowed &&
              shade(-.97*period) == shadowed,"oblique detail shadow follows tile drift and rewind",shadowed);
    }
    {
        parametric::Distant ring;
        ring.radius = 1;
        ring.rings.emplace().inner = 1.5, ring.rings->outer = 3.;
        // At (2, .25, 0) an outward and downward ray reaches the ring
        // at (2.25, 0, 0), behind the old hemisphere cutoff.
        const auto outward = unit(Vec{1,-1,0});
        const auto bound = distant::seen(ring, {{2,.25,0},outward,.001,.3,false}, plain, {0,1,0});
        check(bound && bound->reach >= 4, "ring remains visible looking away from its center",0);
        check(!distant::seen(ring, {{8,.25,0},x,.001,.3,false}, plain, {0,1,0}),
              "keep rejecting a distant ring behind the camera",0);
        ring.rings->outer = 130.;
        ring.color = {1,1,1};
        const auto away = take({ring}, {{0,120,0}, y, x}, y, plain);
        check(away.whole() == 0, "the planet behind a surrounding ring casts no point ahead",away.whole());
    }

    // ---- Places in doubles

    // Two eyes a few meters apart, far from the planet and 100,000 km from a body.
    // Its direction for the second is worked out from that of the first by the
    // meters between them alone, so no large number is taken from another.
    {
        const Vec place{1.496e11, 2.3e10, -7.1e10}, way = unit(Vec{.3, -.5, .81}), step{3, -4, 2.5};
        const Vec first{place[0] - 1e8 * way[0], place[1] - 1e8 * way[1], place[2] - 1e8 * way[2]};
        const Vec second{first[0] + step[0], first[1] + step[1], first[2] + step[2]};
        const auto a = distant::away(place, first), b = distant::away(place, second);
        double worst = 0, moved = 0, floats = 0;
        const float fx = float(place[0]) - float(second[0]), fy = float(place[1]) - float(second[1]), fz = float(place[2]) - float(second[2]), fn = std::sqrt(fx * fx + fy * fy + fz * fz);
        const Vec single{fx / fn, fy / fn, fz / fn};
        const double along = dot(step, way);
        for (size_t k = 0; k < 3; ++k) {
            const double expected = -(step[k] - along * way[k]) / 1e8; // the rest is a part in 10^15
            worst = std::max(worst, std::abs(b.toward[k] - a.toward[k] - expected));
            moved = std::max(moved, std::abs(expected));
            floats = std::max(floats, std::abs(single[k] - way[k] - expected));
        }
        printf("a step of 5.6 m turns the view of a body at 1e8 m by %.3g, wrong by %.2g in doubles and %.2g in floats\n", moved, worst, floats);
        check(worst < 1e-12, "the direction of a distant body follows from doubles", worst);
        check(moved > 100 * worst, "a step of some meters can be told apart", moved / worst);
        check(floats > 1e-5, "floats could not have done this, so the test can fail", floats);
    }
    // The origin of the scene makes no difference, whatever its axes are.
    {
        Distant d;
        d.at = {3.844e8, 2e7, 5e7}, d.radius = moon, d.axis = unit(Vec{.1, .9, .2}), d.turn = .7;
        const Vec at{0, earth + 1000, 0};
        const distant::Eye eye{at, x, .8 / 1000, .8};
        const LandFrame here = LandFrame::above(at), there = LandFrame::above({4e6, 5e6, 1e6});
        const auto a = distant::seen(d, eye, here, {}), b = distant::seen(d, eye, there, {});
        check(a && b, "the body is in view in both frames", 0);
        if (a && b) {
            const auto now = distant::away(d.at, at).toward;
            for (const auto& [body, frame] : {std::pair(*a, here), std::pair(*b, there)})
                for (size_t k = 0; k < 3; ++k) {
                    const double back = frame.axis[0][k] * body.toward[0] + frame.axis[1][k] * body.toward[1] + frame.axis[2][k] * body.toward[2];
                    check(std::abs(back - now[k]) < 2e-7, "a move of the scene leaves the body where it is", back - now[k]);
                }
            check(a->far == b->far, "and as far away", a->far - b->far);
        }
    }

    // ---- Size

    const auto ball = [&](double far, double radius) { Distant d; d.at = {0, 0, -far}, d.radius = radius; return d; };
    const Camera ahead{{0, 0, 0}, {0, 0, -1}, x};
    Camera out = ahead;
    out.at = {0, 0, -1e7}; // beyond the planet, which lies behind this eye
    for (const double pixels : {4., 9., 20., 40.}) {
        const double angle = std::atan(pixels * out.film / out.high), far = 3e8;
        auto d = ball(1e7 + far, far * std::sin(angle));
        const auto picture = take({d}, out, z, plain);
        double row = 0, column = 0;
        for (int i = 0; i < out.wide; ++i) row += 1 - .5 * (picture.left[size_t(44 * out.wide + i)] + picture.left[size_t(45 * out.wide + i)]);
        for (int i = 0; i < out.high; ++i) column += 1 - .5 * (picture.left[size_t(i * out.wide + 79)] + picture.left[size_t(i * out.wide + 80)]);
        check(std::abs(row / 2 - pixels) < .06 && std::abs(column / 2 - pixels) < .06, "a ball of " + std::to_string(pixels) + " pixels is as wide as its distance says", row / 2);
    }
    // It grows as one flies toward it, also very close.
    double last = 0;
    for (const double far : {7e7, 5e7, 3e7, 1e7, 4e6, 2.5e6}) {
        const double now = take({ball(1e7 + far, moon)}, out, z, plain).hidden(), angle = std::asin(moon / far), whole = 2 * distant::pi * (1 - std::cos(angle));
        check(now > last, "a body grows on the way to it", now / last);
        if (angle < .35) check(std::abs(now / whole - 1) < .03, "it covers the angle of a ball at " + std::to_string(far) + " m", now / whole);
        last = now;
    }

    // ---- Light

    // From a point to a ball: the whole light changes with the distance alone,
    // wherever the body lies between the pixels and wherever the sun stands.
    double worst = 0;
    for (const double phase : {0., .6, 1.5, 2.3}) {
        const Vec sun{std::sin(phase), 0, std::cos(phase)};
        for (double pixels = .05; pixels < 12; pixels *= 1.12) {
            double least = 1e9, most = 0;
            for (int k = 0; k < 9; ++k) {
                Camera c = out;
                c.film = .08; // narrow, so that all of the ball is seen from the same side
                const double far = 3e8, pixel = c.film / c.high;
                const auto d = ball(1e7 + far, far * pixels * pixel);
                // The camera turns by parts of a pixel, and the body stays.
                c.forward = unit(Vec{(k % 3) * pixel / 3 + .001, (k / 3) * pixel / 3 - .002, -1}), c.right = unit(cross(c.forward, y));
                const double found = take({d}, c, sun, plain).whole() / (lambert(phase) * std::pow(d.radius / far, 2));
                least = std::min(least, found), most = std::max(most, found);
            }
            worst = std::max({worst, most - 1, 1 - least});
            // A thin crescent of a few pixels cannot be exact with one ray for each.
            const double room = phase > 2 ? .12 : .05;
            check(least > 1 - room && most < 1 + room, "a ball of " + std::to_string(pixels) + " pixels keeps its light at a phase of " + std::to_string(phase), std::max(most - 1, 1 - least));
            if (pixels < 1) check(most / least < 1.004, "a point does not twinkle between the pixels", most / least);
        }
    }
    printf("from point to ball the light is off by %.1f %% at most\n", 100 * worst);
    // The same at another resolution.
    for (const int high : {90, 180, 360}) {
        Camera c = out;
        c.high = high, c.wide = high * 16 / 9;
        const double found = take({ball(1e7 + 3e8, 4e5)}, c, z, plain).whole() / (lambert(0) * std::pow(4e5 / 3e8, 2));
        check(std::abs(found - 1) < .05, "more pixels do not change the light", found);
    }
    // The bright side faces the sun, the far side is dark and still hides what is behind it.
    {
        const Vec sun = unit(Vec{1, 0, .2});
        const auto d = ball(1e7 + 2e7, moon);
        auto p = take({d}, out, sun, plain);
        const int half = int(.5 * std::tan(std::asin(moon / 2e7)) * out.high / out.film);
        const float toward = p.at(80 + half, 45).y, off = p.at(79 - half, 45).y;
        check(toward > .3 && off == 0, "the side toward the sun is lit and the other one dark", toward - off);
        check(p.left[size_t(45 * out.wide + 79 - half)] == 0, "the dark side hides what is behind it", p.left[size_t(45 * out.wide + 79 - half)]);
        // At the point below the sun it is as bright as a flat thing that faces it.
        float peak = 0;
        for (const auto& l : take({d}, out, z, plain).light) peak = std::max(peak, l.y);
        check(std::abs(peak - 1) < .01, "a white ball is as bright as a white wall", peak);
    }
    // A light of its own: another direction, and as strong as it says.
    {
        auto d = ball(1e7 + 2e7, moon), own = d;
        own.light = Distant::Light{x, 385};
        const auto scene = take({d}, out, z, plain), side = take({d}, out, x, plain), strong = take({own}, out, z, plain);
        check(std::abs(strong.whole() / (385 * side.whole()) - 1) < 1e-3, "a body is lit by its own star and not by the sun of the scene", strong.whole() / side.whole());
        check(std::abs(side.whole() / scene.whole() - lambert(distant::pi / 2) / lambert(0)) < .06, "the phase follows that star", side.whole() / scene.whole());
        // Also as a point.
        auto far = ball(1e7 + 3e9, moon), lit = far;
        lit.light = Distant::Light{x, 2};
        check(std::abs(take({lit}, out, z, plain).whole() / (2 * take({far}, out, x, plain).whole()) - 1) < 1e-3, "and as a point", 0);
    }
    // Two in a line: the near one hides the far one, in whatever order they are named.
    {
        auto near = ball(1e7 + 2e7, 1e6), far = ball(1e7 + 4e7, 1e6);
        const auto alone = take({near}, out, z, plain), both = take({near, far}, out, z, plain), turned = take({far, near}, out, z, plain);
        check(std::abs(both.whole() / alone.whole() - 1) < .002 && both.whole() == turned.whole(), "a near ball hides one behind it", both.whole() / alone.whole());
    }

    // ---- Behind the planet

    {
        const distant::Eye eye{{0, 0, earth + 4e5}, {0, 0, -1}, 1e-3, .8};
        check(!distant::seen(ball(4e8, moon), eye, plain, {}), "a body behind the planet is not drawn", 0);
        const distant::Eye up{{0, 0, earth + 4e5}, {0, 0, 1}, 1e-3, .8};
        check(!distant::seen(ball(4e8, moon), up, plain, {}), "nor one behind the camera", 0);
        check(bool(distant::seen(ball(-4e8, moon), up, plain, {})), "the one before it is", 0);
        // Just at the edge it has to stay, though its middle is hidden.
        const double r = earth + 4e5, edge = std::asin(earth / r);
        for (const double off : {-.8, .8, -1.5, 3.}) {
            Distant d;
            d.radius = moon;
            const double far = 4e8, a = edge + off * std::asin(moon / far);
            d.at = {far * std::sin(a), 0, r - far * std::cos(a)};
            const distant::Eye there{{0, 0, r}, unit(Vec{std::sin(edge), 0, -std::cos(edge)}), 1e-5, .8};
            check(bool(distant::seen(d, there, plain, {})) == (off > -1), "a body sets behind the edge of the planet", off);
        }
    }

    // Without the planet nothing hides them, and nobody gets into one.
    {
        const distant::Eye free{{0, 0, earth + 4e5}, {0, 0, -1}, 1e-3, .8, false};
        check(bool(distant::seen(ball(4e8, moon), free, plain, {})), "where no planet is, it hides nothing", 0);
        const std::vector<Distant> two{ball(4e8, moon), ball(5e8, 3e6)};
        check(std::abs(distant::toNearest(two, {0, 0, -4.1e8}) - (1e7 - moon)) < 1, "the way to the nearest ball", distant::toNearest(two, {0, 0, -4.1e8}));
        const Vec in{1e5, 0, -4e8}, freed = distant::outside(two, in), stays{0, 7, -4.1e8};
        check(std::abs(distant::away(two[0].at, freed).far / moon - 1.001) < 1e-9 && freed[0] > moon && distant::outside(two, stays) == stays, "who gets into a ball stands on it", freed[0]);
    }

    // ---- Rings

    const auto ringed = [&](double tilt) {
        auto d = ball(1e7 + 3e8, 5e6);
        d.axis = unit(Vec{0, std::cos(tilt), std::sin(tilt)});
        d.rings.emplace().inner = 7e6, d.rings->outer = 1.2e7;
        return d;
    };
    {
        glsl::ringHides = .9999f;
        const Vec sun = unit(Vec{0, .5, 1});
        Camera c = out;
        c.film = .2;
        const auto d = ringed(.5);
        const double pixel = c.film / c.high, disc = distant::pi * (std::pow(1.2e7, 2) - std::pow(7e6, 2)) * std::sin(.5) / 9e16;
        auto alone = d;
        alone.rings.reset();
        const auto with = take({d}, c, sun, plain), without = take({alone}, c, sun, plain);
        // Before and behind the ball, rings and ball share 2 x a piece of the disc.
        check(with.hidden() > without.hidden() + .7 * disc && with.hidden() < without.hidden() + disc, "rings cover the area of a tilted disc", (with.hidden() - without.hidden()) / disc);
        // The axis leans toward the eye, so the near side of the rings is below the middle.
        const int below = int(45 + 9e6 * std::sin(.5) / 3e8 / pixel), above = int(45 - 9e6 * std::sin(.5) / 3e8 / pixel);
        check(with.left[size_t(below * c.wide + 80)] == 0 && with.left[size_t(above * c.wide + 80)] == 0, "the ball and the rings cover both places", 0);
        auto w = with, o = without;
        check(std::abs(w.at(80, above).y - o.at(80, above).y) < 1e-3 && std::abs(w.at(80, below).y - o.at(80, below).y) > .01, "the rings pass before the ball on the near side and behind it on the far one", w.at(80, above).y - o.at(80, above).y);
        // Light from the side: the ball throws a shadow on the rings, away from the sun.
        const auto side = [&](double from) { return unit(Vec{from, .3, .2}); };
        auto a = take({d}, c, side(1), plain), b = take({d}, c, side(-1), plain);
        const int far = int(9.5e6 / 3e8 / pixel);
        check(a.at(80 - far, 45).y < .02 && a.at(79 + far, 45).y > .2 && b.at(79 + far, 45).y < .02, "the shadow of the ball lies on the rings", a.at(80 - far, 45).y);
        // And the rings one on the ball: with them, less of it is lit.
        glsl::ringHides = 0;
        const double open = take({d}, c, sun, plain).whole(), bare = without.whole();
        check(std::abs(open / bare - 1) < 1e-3, "rings that hide nothing change nothing", open / bare);
        glsl::ringHides = .5f;
        const Vec low = unit(Vec{0, -.1, 1}); // 23 degrees above the rings
        float shaded = 0;
        {
            const auto e = distant::seen(d, {c.at, c.forward, pixel, .5}, plain, plain.turned(low));
            glsl::DistantBody g;
            std::memcpy(static_cast<void*>(&g), &*e, sizeof(g));
            g.flat_ = glsl::vec3(0, 1, 0), g.thin = 0; // only their shadow
            for (double lift = -.9; lift < .9; lift += .05) {
                const auto dir = glsl::normalize(glsl::vec3(0, lift * 5e6 / 3e8, -1));
                glsl::vec3 lit, free;
                float l = 1, f = 1;
                glsl::distantSeen(g, dir, glsl::vec3(pixel, 0, 0), glsl::vec3(0, -pixel, 0), 1e6, float(pixel * pixel), .0047f, lit, l);
                auto none = g;
                none.outer = 0;
                glsl::distantSeen(none, dir, glsl::vec3(pixel, 0, 0), glsl::vec3(0, -pixel, 0), 1e6, float(pixel * pixel), .0047f, free, f);
                if (free.y > .1) shaded = std::max(shaded, 1 - lit.y / free.y);
            }
        }
        // Light crosses them at a slant, so more than the half is lost.
        const double lost = 1 - std::pow(.5, 1 / dot(low, d.axis));
        check(std::abs(shaded - lost) < .02, "the shadow of the rings lies on the ball", shaded - lost);
    }
    // Seen along their plane they fade and do not flicker.
    glsl::ringHides = .9f;
    double flicker = 1, wide = 0;
    for (double tilt = .04, before = -1; tilt > 1e-4; tilt *= .9) {
        double least = 1e9, most = 0;
        Camera c = out;
        c.film = .3;
        for (int k = 0; k < 8; ++k) {
            c.forward = unit(Vec{0, k / 8. * c.film / c.high, -1});
            const double now = take({ringed(tilt)}, c, unit(Vec{0, .4, 1}), plain).whole();
            least = std::min(least, now), most = std::max(most, now);
        }
        flicker = std::max(flicker, most / least);
        check(most / least < 1.07, "thin rings do not flicker at a tilt of " + std::to_string(tilt), most / least);
        check(before < 0 || std::abs(most / before - 1) < .06, "they fade evenly", most / before);
        before = most;
        // What the rings add goes with the area that shows, also where they are drawn less flat.
        auto black = ringed(tilt); // the ball
        black.color = {0, 0, 0};
        const double added = take({black}, c, unit(Vec{0, .4, 1}), plain).whole() / std::sin(tilt);
        if (!wide) wide = added;
        else if (tilt > .002) check(std::abs(added / wide - 1) < .25, "rings nearly along the view are as bright as their area says, at a tilt of " + std::to_string(tilt), added / wide);
    }
    printf("thin rings change by %.1f %% while the view turns by a pixel\n", 100 * (flicker - 1));

    // Along their plane a pixel sees very far, and nothing of it is rings. Their
    // thin average there once made a line as wide as they are.
    {
        glsl::ringHides = .9f;
        Camera c = out;
        c.film = .8, c.wide = 320, c.high = 180;
        const double far = 3e7, tilt = 12 * distant::pi / 180;
        auto d = ball(1e7 + far, 6e6);
        d.axis = {0, std::cos(tilt), std::sin(tilt)};
        d.rings.emplace().inner = 8e6, d.rings->outer = 1.4e7;
        for (const double side : {1., -1.}) { // the sun above the rings and below
            const auto p = take({d}, c, unit(Vec{.2, side, .5}), plain);
            double beyond = 0, on = 0;
            int places = 0;
            for (int y = 0; y < c.high; ++y)
                for (int x = 0; x < c.wide; ++x) {
                    const double a = (x + .5 - c.wide / 2.) * c.film / c.high, b = (y + .5 - c.high / 2.) * c.film / c.high;
                    const Vec dir{a, -b, -1}, eye{0, 0, far};
                    const double t = -dot(eye, d.axis) / dot(dir, d.axis);
                    const double r = t > 0 ? std::sqrt(std::pow(t * dir[0], 2) + std::pow(t * dir[1], 2) + std::pow(eye[2] + t * dir[2], 2)) : 1e30;
                    const double light = std::max<double>(p.light[size_t(y * c.wide + x)].y, 1 - p.left[size_t(y * c.wide + x)]);
                    if (r > 1.6e7 && std::hypot(a, b) > .25) beyond = std::max(beyond, light), ++places;
                    else if (r < 1.3e7) on = std::max(on, light);
                }
            check(places > 1000 && on > .1 && beyond < .01, "no line stands where the plane of the rings has its horizon", beyond);
        }
    }

    // ---- Lights without a distance

    {
        // The shares of all pixels, wherever the light lies between them.
        double least = 2, most = 0;
        for (int k = 0; k < 100; ++k) {
            double sum = 0;
            for (int j = -5; j <= 5; ++j)
                for (int i = -5; i <= 5; ++i) sum += glsl::distantShare(float(std::pow(i + k % 10 * .1, 2) + std::pow(j + k / 10 * .1, 2)));
            least = std::min(least, sum), most = std::max(most, sum);
        }
        printf("the pixels of a point share %.4f to %.4f of its light\n", least, most);
        check(least > .997 && most < 1.0005, "a point keeps its light", least);
        std::mt19937 random(5);
        std::normal_distribution<double> any;
        FarLights far;
        for (int i = 0; i < 5000; ++i) far.lights.push_back({unit(Vec{any(random), any(random), any(random)}), 1, {1, 1, 1}});
        // Also at the seams of the square, and at its corners.
        for (double a : {0., 1e-5, -1e-5}) far.lights.push_back({unit(Vec{a, 1, -a}), 1, {1, .2f, .2f}}), far.lights.push_back({unit(Vec{a, a, -1}), 1, {1, 1, 1}}), far.lights.push_back({unit(Vec{1, a, a}), 1, {1, 1, 1}});
        const auto sorted = distant::sorted(far);
        const auto number = [&](uint32_t row, int k) { float f; std::memcpy(&f, &sorted.rows[row][size_t(k)], 4); return f; };
        const auto start = [&](uint32_t c) { return sorted.rows[c / 4][c % 4]; };
        printf("%zu lights stand %u times in %u cells\n", far.lights.size(), start(distant::cells * distant::cells), distant::cells * distant::cells);
        check(start(distant::cells * distant::cells) < 4 * far.lights.size(), "a cell has few lights", start(distant::cells * distant::cells));
        int missing = 0, other = 0;
        for (const auto& l : far.lights)
            for (int k = 0; k < 16; ++k) {
                Vec d = l.toward;
                for (double& v : d) v += .0035 * any(random);
                d = unit(d);
                if (distant::between(d, l.toward) > .0118) continue;
                const uint32_t c = glsl::distantCell(glsl::vec3(float(d[0]), float(d[1]), float(d[2])), distant::cells);
                other += c != distant::cellOf(d, distant::cells);
                bool found = false;
                for (uint32_t i = start(c); i < start(c + 1); ++i) found |= number(sorted.first + 2 * i, 0) == float(l.toward[0]) && number(sorted.first + 2 * i, 1) == float(l.toward[1]) && number(sorted.first + 2 * i, 2) == float(l.toward[2]);
                missing += !found;
            }
        check(missing == 0, "each pixel finds the lights near it", missing);
        check(other < 20, "shader and processor agree on the cells", other);
        // One lux against the 30,000 lux that make a white wall shine with .85.
        double light = 0;
        for (int k = 0; k < 3; ++k) light += std::array<double, 3>{.2126, .7152, .0722}[size_t(k)] * number(sorted.first + 1, k);
        check(std::abs(light / (.85 * distant::pi / 30000) - 1) < 1e-5, "lux become light", light);
    }

    // ---- What a scene says

    {
        const auto folder = std::filesystem::temp_directory_path() / ("ray-distant-" + std::to_string(std::random_device{}()));
        std::filesystem::create_directories(folder);
        const auto put = [&](const char* name, const char* text) { std::ofstream(folder / name) << text; };
        put("some.lights", "# invented\n1 0 0 2.5e-6 1 1 1\n\n0 -2 0 1e-7 1 .5 .2 # a red one\n");
        put("bad.lights", "1 0 0 1 1 1 1\n1 0 0 1 1 1\n");
        put("word.lights", "1 0 0 1 1 1 1 much\n");
        put("none.lights", "0 0 0 1 1 1 1\n");
        put("blinding.lights", "1 0 0 1e300 1 1 1\n");
        put("black.lights", "1 0 0 1 0 0 1e-50\n");
        put("glaring.lights", "1 0 0 1 1e40 1 1\n");
        put("covers.mtl", "newmtl plain\nKd 1 1 1\n");
        put("covers.obj", "mtllib covers.mtl\nusemtl plain\nv 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n");
        put("a.png", ""), put("b.png", "");
        const std::string base = folder.string() + "/", planet = "(planet (seed 1))";
        // The models of the planet are not here, which only the renderer asks for.
        parametric::SceneData data;
        std::string said;
        const bool ok = parametric::SceneLoader::loadString("(planet (seed 1)) (obj-mesh covers \"covers.obj\") (distant gray (at 384400000.5 0 -12) (r 1737400) (axis 0 0 2) (turn 90) (color .1 .2 .3) (picture \"a.png\") (rings (inner 2000000) (outer 3000000) (picture \"b.png\"))) (far-lights \"some.lights\")", data, base, &said);
        if (!ok) printf("  said: %s\n", said.c_str());
        check(ok && data.distant.size() == 1 && data.farLights, "a scene names a body and lights", data.distant.size());
        if (ok && data.distant.size() == 1 && data.farLights) {
            const auto& d = data.distant[0];
            check(d.at[0] == 384400000.5 && d.at[2] == -12 && d.radius == 1737400, "its place keeps all digits", d.at[0]);
            check(d.axis[2] == 1 && std::abs(d.turn - distant::pi / 2) < 1e-12 && d.color[2] == .3f && d.rings && d.rings->outer == 3e6, "axis, turn, color and rings", d.turn);
            // The shortest turn from y to z takes +z to -y, and east of that lies +x.
            check(std::abs(dot(d.zero(), x) - 1) < 1e-9, "a quarter turn goes east", dot(d.zero(), x));
            const auto& f = *data.farLights;
            check(f.lights.size() == 2 && f.lights[1].toward[1] == -1 && f.lights[0].lux == 2.5e-6f, "a file of lights", f.lights.size());
        }
        Distant upright;
        check(upright.zero() == z, "without a turn longitude 0 lies as on the planet", upright.zero()[2]);
        const std::string body = "(distant a (at 1000000000 0 0) (r 1000000)";
        {
            const auto start = "(planet (seed 1) (ground off))" + body;
            const std::string veil = "(veil (inner 1.1) (outer 1.25) (depth .4) (albedo .25 .5 1))";
            const std::string sheet = "(sheet \"b.png\" (depth .1) (drift 0) (albedo 1 0 0) ";
            parametric::SceneData scene;
            const bool valid = parametric::SceneLoader::loadString(start+veil+sheet+"(radius 1.1)))",scene,base);
            check(valid && scene.distant[0].veil && scene.distant[0].reach() == 1250000,
                  "tangent sheet and outer veil expand the visible radius",0);
            const auto info = distant::report(scene.distant,{})["spheres"][0]["veil"].toObject();
            check(info["depth"] == .4 && info["innerRatio"] == 1.1 && info["outerRatio"] == 1.25 &&
                  info["albedo"].toArray() == QJsonArray{.25,.5,1},"applied veil report",0);
            check(refused(start+"(veil (inner 1) (outer 1.2) (depth .1)))",base,"veil needs"),"missing albedo",0);
            check(refused(start+"(veil (inner 1) (outer 1.00000001) (depth .1) (albedo 1 0 0)))",
                          base,"veil edges"),"collapsed veil",0);
            check(refused(start+"(veil (inner 1) (outer 1.2) (depth 0) (albedo 1 0 0)))",
                          base,"veil depth"),"empty veil",0);
            check(refused(start+veil+sheet+"(radius 1.11)))",base,"veil must lie outside") &&
                  refused(start+sheet+"(radius 1.099) (thickness .01))"+veil+")",base,"veil must lie outside"),
                  "overlap with sheet or band refused in either order",0);
        }
        {
            const std::string start = "(planet (seed 1) (ground off))" + body + " (sheet \"b.png\" ";
            const std::string fields = "(radius 1.03) (depth 2) (drift -.1) (albedo .25 .5 1)";
            parametric::SceneData scene;
            const bool valid = parametric::SceneLoader::loadString(start + fields + "))",scene,base);
            check(valid && scene.distant[0].sheet && scene.distant[0].reach() == 1030000,
                  "groundless scene with a raised sheet",0);
            distant::Surface map;
            map.sheet = {7,32,16,"digest"};
            const auto info = distant::report(scene.distant,{map},false,5)["spheres"][0]["sheet"].toObject();
            check(info["status"] == "loaded" && info["rgbaSha256"] == "digest" && info["width"] == 32 &&
                  info["depth"] == 2 && info["radiusRatio"] == 1.03 && info["phaseRad"] == -.5 &&
                  info["driftRadPerSec"] == -.1 && info["albedo"].toArray() == QJsonArray{.25,.5,1},
                  "applied sheet report",0);
            check(!info.contains("thicknessRatio"),"no thickness in a thin report",0);
            check(!scene.distant[0].sheet->depth16 && !info.contains("precision"),"ordinary sheet keeps its report",0);
            parametric::SceneData precise;
            check(parametric::SceneLoader::loadString(start+"(precision 16)"+fields+"))",precise,base) &&
                  precise.distant[0].sheet->depth16 &&
                  distant::report(precise.distant,{map})["spheres"][0]["sheet"]["precision"] == 16 &&
                  distant::report(precise.distant,{map})["spheres"][0]["sheet"]["rgbaSha256"] == "digest",
                  "16-bit sheet reports its precision and original RGBA digest",0);
            check(refused(start+fields+"(precision 8)))",base,"precision takes 16") &&
                  refused(start+fields+"(precision 16 16)))",base,"precision takes 16") &&
                  refused(start+fields+"(precision 16)(precision 16)))",base,"two of precision"),
                  "only one explicit precision of 16 is supported",0);
            check(distant::report(scene.distant,{})["spheres"][0]["sheet"]["status"] == "unloaded",
                  "unavailable sheet report",0);
            for (double thickness : {0.,.0001}) {
                parametric::SceneData band;
                const auto text = start+fields+"(thickness "+std::to_string(thickness)+")))";
                check(parametric::SceneLoader::loadString(text,band,base) &&
                      std::abs(band.distant[0].reach()-1e6*(1.03+.5*thickness)) < 1e-8 &&
                      distant::report(band.distant,{map})["spheres"][0]["sheet"]["thicknessRatio"].toDouble(-1) ==
                          (thickness > 0 ? thickness : -1),
                      "band extends the bound and only positive thickness is reported",thickness);
            }
            const auto band = start+fields+"(thickness .0001)";
            parametric::SceneData layered;
            check(parametric::SceneLoader::loadString(band+"(profile 0 .2 .3 .5)))",layered,base) &&
                  distant::report(layered.distant,{map})["spheres"][0]["sheet"]["fractions"].toArray() ==
                      QJsonArray{0,.2,.3,.5},"load radial depth shares in increasing radius order",0);
            check(refused(band+"(profile .2 .2 .2)))",base,"takes 4 numbers") &&
                  refused(band+"(profile .2 .2 .2 .2)))",base,"sum to one") &&
                  refused(band+"(profile -.1 .2 .3 .6)))",base,"out of its range") &&
                  refused(start+fields+"(profile 0 0 0 1)))",base,"needs positive thickness"),
                  "only finite bands support four normalized fractions",0);
            const auto single = distant::report(layered.distant,{map},false,5)["spheres"][0]["sheet"].toObject();
            check(!single.contains("upperDriftRadPerSec") && !single.contains("upperPhaseRad"),
                  "a profile alone retains the single drift report",0);
            for (double rate : {0.,.2}) {
                parametric::SceneData shear;
                const auto text = band+"(upper-drift "+std::to_string(rate)+")(profile 0 .2 .3 .5)))";
                check(parametric::SceneLoader::loadString(text,shear,base),"load optional upper drift",rate);
                const auto report = distant::report(shear.distant,{map},false,-50)["spheres"][0]["sheet"].toObject();
                check(report["driftRadPerSec"] == -.1 && report["phaseRad"] == std::remainder(5.,2*M_PI) &&
                      report["upperDriftRadPerSec"] == rate && report["upperPhaseRad"] == std::remainder(-50*rate,2*M_PI),
                      "two applied phases including explicit zero",rate);
            }
            check(refused(band+"(upper-drift 0)))",base,"needs a profile") &&
                  refused(start+fields+"(profile 0 0 0 1)(upper-drift .1)))",base,"needs positive thickness") &&
                  refused(band+"(profile 0 0 0 1)(upper-drift -1.01)))",base,"out of its range") &&
                  refused(band+"(profile 0 0 0 1)(upper-drift 0)(upper-drift 0)))",base,"two of upper-drift"),
                  "upper drift requires a finite profile and a single valid rate",0);
            const auto moving = band+"(profile .25 .25 .25 .25)(upper-drift 0)";
            parametric::SceneData flowing;
            check(!single.contains("flow") && parametric::SceneLoader::loadString(
                      moving+"(flow -1 .1 40 -.1 -40)))",flowing,base),"optional bounded envelope motion",0);
            const auto flow = distant::report(flowing.distant,{map},false,-30)["spheres"][0]["sheet"]["flow"].toObject();
            check(flow["phaseRad"] == std::remainder(30.,2*M_PI) &&
                  flow["sineRad"] == .1*std::sin(std::remainder(-1200.,2*M_PI)) &&
                  flow["cosineRad"] == -.1*std::sin(std::remainder(1200.,2*M_PI)),
                  "report applied displacement and latitude coefficients",0);
            check(refused(band+"(profile 0 0 0 1)(flow 0 0 0 0 0)))",base,"needs upper-drift") &&
                  refused(moving+"(flow 1 0 0 0)))",base,"takes 5 numbers") &&
                  refused(moving+"(flow 0 0 0 0 0)(flow 0 0 0 0 0)))",base,"two of flow"),
                  "flow requires shear and five coefficients once",0);
            for (const char* values : {"1.01 0 0 0 0","0 -.11 0 0 0","0 0 41 0 0","0 0 0 .11 0","0 0 0 0 -41"})
                check(refused(moving+"(flow "+values+")))",base,"out of its range"),"bounded flow coefficients",0);
            parametric::SceneData tiled;
            check(parametric::SceneLoader::loadString(band+"(detail a.png 16384)))",tiled,base) &&
                  tiled.distant[0].sheet->repeats == 16384,"load an even count of detail repeats",0);
            check(distant::report(tiled.distant,{map})["spheres"][0]["sheet"]["detail"]["status"] == "unloaded",
                  "unavailable detail reported separately",0);
            map.detail = {8,64,32,"fine"};
            const auto detail = distant::report(tiled.distant,{map})["spheres"][0]["sheet"]["detail"].toObject();
            check(detail["status"] == "loaded" && detail["width"] == 64 && detail["height"] == 32 &&
                  detail["repeats"] == 16384 && detail["rgbaSha256"] == "fine","loaded detail receipt",0);
            const auto profiled = band+"(profile 0 .2 .3 .5)(detail a.png 16)";
            const distant::Eye eye{{},x,.0001,.5,false};
            for (const auto k : {std::optional<double>{},std::optional<double>{0},std::optional<double>{.75}}) {
                parametric::SceneData layer;
                const auto text = profiled+(k ? "(taper "+std::to_string(*k)+")" : "")+"))";
                const bool loaded = parametric::SceneLoader::loadString(text,layer,base);
                check(loaded,"load optional taper",k.value_or(-1));
                if (!loaded) continue;
                const auto& sphere = layer.distant[0];
                check(sphere.sheet->taper == k,"preserve taper absence and zero",k.value_or(-1));
                for (const uint tile : {0u,8u}) {
                    auto images = map;
                    images.detail.texture = tile;
                    const auto receipt = distant::report(layer.distant,{images})["spheres"][0]["sheet"].toObject();
                    const auto gpu = distant::seen(sphere,eye,plain,{},images.sheet.texture,0,tile);
                    check(gpu && gpu->taper == (tile ? k.value_or(0) : 0) &&
                          (tile && k ? receipt["taper"] == *k : !receipt.contains("taper")),
                          "upload and report taper only with detail available",k.value_or(-1));
                }
            }
            check(refused(band+"(detail a.png 2)(taper 0)))",base,"needs a profile and detail") &&
                  refused(band+"(profile 1 0 0 0)(taper .5)))",base,"needs a profile and detail") &&
                  refused(start+fields+"(profile 1 0 0 0)(detail a.png 2)(taper .5)))",base,"positive thickness") &&
                  refused(profiled+"(upper-drift 0)(taper 0)))",base,"cannot use upper-drift") &&
                  refused(profiled+"(taper .5)(flow 0 0 0 0 0)))",base,"cannot use upper-drift"),
                  "taper needs a profiled band, a tile and one drift",0);
            check(refused(profiled+"(taper -.01)))",base,"out of its range") &&
                  refused(profiled+"(taper .75001)))",base,"out of its range") &&
                  refused(profiled+"(taper nan)))",base,"takes numbers") &&
                  refused(profiled+"(taper .1 .2)))",base,"takes 1 number") &&
                  refused(profiled+"(taper .1)(taper .2)))",base,"two of taper"),
                  "taper takes one finite value in [0, .75]",0);
            check(refused(start+fields+"(detail a.png 2)))",base,"positive thickness") &&
                  refused(band+"(detail a.png 3)))",base,"even repeat") &&
                  refused(band+"(detail a.png 2.5)))",base,"even repeat") &&
                  refused(band+"(detail a.png 16386)))",base,"even repeat") &&
                  refused(band+"(detail a.png 0)))",base,"even repeat") &&
                  refused(band+"(detail a.png)))",base,"repeat count"),"invalid detail refused",0);
            check(refused(start+fields+"(thickness .06)))",base,"sheet edges") &&
                  refused(start+fields+"(thickness .000000001)))",base,"sheet edges") &&
                  refused(start+fields+"(thickness -.1)))",base,"out of its range") &&
                  refused(start+fields+"(thickness .01)(thickness .01)))",base,"two of thickness") &&
                  refused(start+"(radius 1.99)"+fields.substr(fields.find("(depth"))+"(thickness .03)))",base,"sheet edges") &&
                  refused(start+"(thickness .01)"+fields.substr(fields.find("(depth"))+"))",base,"sheet needs radius"),
                  "reject invalid or incomplete bands",0);
            check(refused(start + "(radius 1.1)))",base,"sheet needs radius") &&
                  refused(start + fields + " (depth 1)))",base,"two of depth") &&
                  refused(start + "(depth -1)))",base,"out of its range") &&
                  refused(start + "(radius 1)" + fields.substr(fields.find("(depth")) + "))",base,"must exceed") &&
                  refused(planet + body + "(sheet \"missing.png\"))",base,"no sheet picture"),
                  "reject incomplete or invalid optical data",0);
        }
        check(refused(body + ")", base, "distant needs a planet"), "a body needs a planet", 0);
        check(refused("(far-lights \"some.lights\")", base, "far-lights needs a planet"), "lights need one too", 0);
        check(refused(planet + "(distant a (r 5))", base, "needs a place"), "a body needs a place", 0);
        check(refused(planet + "(distant a (at 7000000 0 0) (r 1000000))", base, "would touch the planet"), "a body in the planet is refused", 0);
        check(refused(planet + body + ")" + body + ")", base, "two distant a"), "two of a name", 0);
        check(refused(planet + body + "(track (center 0 0 0) (u 1 0 0) (v 2 0 0)))", base, "independent"), "flat track", 0);
        check(refused(planet + body + "(focus 0))", base, "out of its range"), "zero unit scale", 0);
        check(refused(planet + body + "(glow 1))", base, "not glow"), "an unknown word", 0);
        check(refused(planet + body + "(picture \"c.png\"))", base, "there is no picture"), "a missing picture", 0);
        check(refused(planet + body + "(rings (inner 100) (outer 200) (picture \"a.png\")))", base, "outside of the ball"), "rings inside the ball", 0);
        check(refused(planet + body + "(light (toward 1 0 0)))", base, "needs toward and strength"), "a light without its strength", 0);
        check(refused(planet + body + "(light (toward 0 0 0) (strength 1)))", base, "needs a direction"), "a light from nowhere", 0);
        check(refused(planet + "(sun (toward 0 0 1) (elevation 3))", base, "toward or elevation, not both"), "a sun in two places", 0);
        check(refused("(sun (toward 0 0 1))", base, "sun toward needs a planet"), "the axes of no planet", 0);
        {
            const std::string models = "(obj-mesh covers \"covers.obj\")";
            const std::string matte = "(material slab (type diffuse) (rgb .8 .9 1))";
            const std::string local = "(local-solid ref-17 (box (half .30 .06 .30)) (density 917) (at 0 .25 -3) slab)";
            parametric::SceneData floating;
            check(parametric::SceneLoader::loadString(planet + models + matte + local, floating, base)
                      && floating.localSolid && floating.localSolid->id == "ref-17" && floating.localSolid->material == "slab"
                      && floating.localSolid->box.half[1] == .06 && floating.localSolid->at[2] == -3 && floating.localSolid->box.density == 917,
                  "a mobile box has scene coordinates, density and an existing material",0);
            check(refused(matte + local,base,"needs a planet") &&
                      refused("(planet (seed 1) (ground off))" + matte + local,base,"ground on") &&
                      refused(planet + models + local,base,"Unknown material") &&
                      refused(planet + models + "(material slab (type glass))" + local,base,"diffuse material") &&
                      refused(planet + models + matte + local + local,base,"Duplicate local-solid"),
                  "a single mobile box needs a ground and diffuse binding",0);
            for (const auto& [from,to] : std::vector<std::pair<std::string,std::string>>{
                    {"ref-17","bad/id"},{"box","other"},{".06",".029"},{" .30"," .301"},{"917","0"},{"917","30001"},
                    {"-3","100001"},{"(density 917)","(density 17 19)"},{"(at 0 .25 -3)","(at 0 .25)"}}) {
                auto invalid = local;
                invalid.replace(invalid.find(from),from.size(),to);
                parametric::SceneData rejected;
                check(!parametric::SceneLoader::loadString(planet + models + matte + invalid,rejected,base),
                      "strict local-solid fields: " + invalid,0);
            }
            parametric::SceneData sun, after;
            const bool one = parametric::SceneLoader::loadString(planet + models + "(sun (toward 0 3 4) (intensity 2))" + body + "(light (toward 0 0 -2) (strength 385)))", sun, base);
            check(one && sun.lights.sun.ofPlanet && sun.lights.sun.toward[1] == .6 && sun.lights.sun.toward[2] == .8 && sun.lights.sun.intensity == 2, "a sun along the axes of the planet", sun.lights.sun.toward[1]);
            check(one && sun.distant[0].light && sun.distant[0].light->toward[2] == -1 && sun.distant[0].light->strength == 385, "a light of its own", 0);
            if (one) {
                const auto sphere = distant::report(sun.distant,{})["spheres"].toArray().at(0).toObject();
                check(sphere["lightTowardWorld"].toArray() == QJsonArray{0,0,-1} && sphere["lightStrength"] == 385,
                      "loaded distant light telemetry",0);
            }
            const bool two = parametric::SceneLoader::loadString(planet + models + "(sun (toward 0 3 4)) (sun (azimuth 10) (elevation 20))", after, base);
            check(two && !after.lights.sun.ofPlanet && after.lights.sun.elevation == 20, "a second sun with angles takes its place", after.lights.sun.elevation);
        }
        {
            parametric::SceneData none, some;
            const std::string models = " (obj-mesh covers \"covers.obj\")";
            check(parametric::SceneLoader::loadString("(planet (seed 1) (air 0))" + models, none, base) && none.air == 0, "a planet without air", none.air);
            check(parametric::SceneLoader::loadString(planet + models, some, base) && some.air == 1, "the air of the Earth without a word", some.air);
            // A field binds the same optical moments with or without a sea.
            const auto field = [&](QByteArray rows, QByteArray extra = "", int version = 1) {
                const QByteArray bytes = R"({"kind":"cloud-field","version":)" + QByteArray::number(version) + R"(,"revision":"provider/1","tick":17,"seed":0,"condensates":["drops","ice"],"rows":[)"
                    + rows + "]" + extra + "}";
                put("sky.cloud",bytes.constData());
                const auto sha = QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex().toStdString();
                return planet + models + "(planet (cloud-field sky.cloud \"" + sha + "\"))";
            };
            const QByteArray row = "[0.6,800,600,0.3,1,2,3,1,0.4,0.2,0.1,8200,700,2,6,7,8]";
            // Test current-specific refusals before allocating global weather rows.
            const auto sheets = [&](QByteArray endpoints) {
                const QByteArray bytes = R"({"version":2,"currentHeight":")" + QByteArray(64,'a') +
                    R"(","currents":[{"halfWidthM":7,"knots":[[1,0,0,4,1,0],)" + endpoints + "]}]}";
                put("water.grid",bytes.constData());
                const auto sha = QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex().toStdString();
                return planet + models + "(planet (weather-grid water.grid \"" + sha + "\"))";
            };
            check(refused(sheets("[1,0,0,3,1,0]"),base,"invalid current reach"),"duplicate point",0);
            check(refused(sheets("[1,0.00001,0,5,1,0]"),base,"invalid current reach"),"uphill flow",0);
            check(refused(sheets("[1,0.00001,0,3,1,2]"),base,"invalid current units"),"excess ice",0);
            check(refused(sheets("[1,0.00001,0,3,1]"),base,"invalid current knot"),"missing ice",0);
            check(refused(sheets("[1,0.00001,0,3,1,0]"),base,"invalid weather-grid anchor"),"valid knots need weather",0);
            const auto sky = field(row);
            parametric::SceneData dry, wet;
            check(parametric::SceneLoader::loadString(sky,dry,base) && dry.planetSpec.cloudField &&
                  !dry.planetSpec.weatherGrid && !dry.planetSpec.sea, "clouds without a liquid contract",0);
            if (!dry.planetSpec.cloudField) return 1;
            const auto& offer = *dry.planetSpec.cloudField;
            const auto a = offer.at({0.,0.,1.});
            check(offer.seed == 0 && offer.tick == 17 && offer.hasClouds() && a[15] == 0 &&
                  std::abs(a[0] - .6*(1-std::exp(-1.))) < 1e-6 && a[6] == 3 && a[16] == 1 &&
                  a.back() == 8 && a == offer.at({0.,1.,0.}),"uniform cloud optics and independent winds",a[0]);
            check(parametric::SceneLoader::loadString(sky + "(planet (sea .4 water))",wet,base) &&
                  wet.planetSpec.cloudField && !wet.planetSpec.weatherGrid, "ordinary sea with prescribed clouds",0);
            for (const auto key : {"(air 0)", "(cover 0)", "(weather fair)", "(ground off)"})
                check(refused(sky + "(planet " + key + ")", base, "cloud-field needs"),"conflicting cloud sources",0);
            check(refused(field(row + "," + row),base,"invalid weather-grid header"),"truncated grid",0);
            check(refused(field("[1,2]"),base,"stride"),"invalid field row",0);
            check(refused(field(row,R"(,"seaIce":[])"),base,"unexpected cloud-field"),"no water channels",0);
            check(refused(sky,base,"SHA-256"),"reject replaced sky",0);
            check(offer.at({0.,0.,1.}) == a, "loaded sky survives file changes",0);
            const QByteArray cells = R"(,"radiusM":6371000,"storms":[[0,0,90,-1,1,1200,9000,0.5,0.8,12000,1],[0,0.2,90,-1,1,1200,8100,0.4,0.7,12000,2]])";
            const QByteArray clearRow = "[0,0,0,0,0,0,0,0,0,0,0,7000,600,0,0,0,0]";
            parametric::SceneData band;
            check(parametric::SceneLoader::loadString(field(clearRow,cells,2),band,base) && band.planetSpec.cloudField,
                  "load convection over a clear background",0);
            if (!band.planetSpec.cloudField) return 1;
            const auto& front = *band.planetSpec.cloudField;
            check(front.hasClouds() && front.storms.size()==2,"standalone storm counts as a cloud",0);
            if (front.storms.size()!=2) return 1;
            const auto& cell = front.storms[0];
            check(cell.axis[0]>.99999 && cell.ahead[1]>.99999 && cell.next==front.storms[1].up &&
                  cell.next[0]>0 && cell.next[0]<.004 && cell.base==1200 && cell.top==9000 &&
                  std::abs(cell.opacity+std::exp(-1.)-1.)<1e-6 && cell.upper==1 && cell.substance==0,
                  "compass, link, optical projection and materials",0);
            check(refused(field(row,cells),base,"unexpected cloud-field"),"legacy reader refuses cells",0);
            check(refused(field(row,QByteArray(cells).replace("6371000","3000000"),2),base,"storm radius differs"),"wrong body",0);
            check(refused(field(row,R"(,"radiusM":6371000)",2),base,"storm count"),"empty storm offer",0);
            check(refused(field(row,QByteArray(cells).replace("-1,1,","-1,2,"),2),base,"storm direction or link"),"invalid link",0);
            check(refused(field(row,QByteArray(cells).replace("0.2,90","2,90"),2),base,"storm link exceeds"),"unbounded bank",0);
            check(refused(field(row,QByteArray(cells).replace("9000","1190"),2),base,"storm value"),"inverted tower",0);
            QByteArray all;
            for (int i = 0; i < 128*65; ++i) {
                if (i) all += ',';
                all += i%128 == 0 ? row : QByteArray("[0,0,0,0,0,0,0,0,0,0,0,7000,600,0,0,0,0]");
            }
            parametric::SceneData varied;
            check(parametric::SceneLoader::loadString(field(all),varied,base) && varied.planetSpec.cloudField,
                  "whole spherical atmosphere without an inset",0);
            if (!varied.planetSpec.cloudField) return 1;
            const auto& grid = *varied.planetSpec.cloudField;
            const auto half = grid.at({-std::sin(M_PI/128),0.,std::cos(M_PI/128)});
            check(std::abs(half[0]-.5*a[0])<1e-6 && half[1]==a[1] && half[20]==a[20] &&
                  grid.at({1.,0.,0.})[0]==0, "wrap field and preserve optical weights",half[0]);
            parametric::SceneData thin, clear, cloudy;
            check(parametric::SceneLoader::loadString("(planet (seed 1) (air 0.00514) (weather storm) (cover 0))" + models, thin, base) &&
                  thin.cloudCover == 0 && thin.air == .00514 && thin.ground, "cloudless thin air", thin.air);
            const AirTables air(.000025, thin.air);
            const auto through = air.sunlight(.5, 0.);
            check(through[0] < 1 && through[0] > through[2] && through[2] > .99 && air.sky(.5) > 0,
                  "thin air scatters sunlight even without clouds", through[2]);
            check(parametric::SceneLoader::loadString(planet + models + "(planet (cover 0))", clear, base) &&
                  clear.air == 1 && clear.cloudCover == 0 && !some.cloudCover && !some.planetSpec.cloudField && !clear.planetSpec.cloudField, "neutral and explicitly clear skies keep air", clear.air);
            check(parametric::SceneLoader::loadString(planet + models + "(planet (cover .05))", cloudy, base) &&
                  cloudy.cloudCover == .05 && cloudy.planetSpec.cloudField &&
                  cloudy.planetSpec.cloudField->digest == parametric::loadSkyPreset("fair", .05)->digest, "lowest supported positive cloud cover", cloudy.cloudCover.value_or(-1));
            for (const auto bad : {"-1", "0.01", "1", "none", "0 1", ""})
                check(refused(planet + "(planet (cover " + bad + "))", base, "cover takes 0"), "invalid cloud cover", 0);
            parametric::SceneData example;
            const auto guide = "(planet (seed 1) (ground off))" + models +
                "(distant planet (at 0 0 10000000) (r 6000) (focus 1000))"
                "(distant moon (at 40000 0 10000000) (r 500)"
                " (track (center 0 0 10000000) (u 40000 0 0) (v 0 0 40000)))";
            check(parametric::SceneLoader::loadString(guide,example,base) && example.distant.size() == 2 &&
                  example.distant[0].focus == 1000 && example.distant[1].track &&
                  example.distant[1].track->center[2] == 10000000, "camera guide example",0);
            parametric::SceneData space, far;
            check(parametric::SceneLoader::loadString("(planet (seed 1) (ground off))" + models, space, base) && !space.ground && space.air == 0 && some.ground, "a scene without its planet", space.air);
            check(parametric::SceneLoader::loadString(planet + models + "(camera (at 0 0 4000000000000) (target 1 0 0))", far, base) && far.camera && far.camera->eye[2] == 4e12, "a camera as far out as a planet of the same star", 0);
            check(refused("(planet (seed 1) (ground maybe))", base, "on or off"), "ground is there or not", 0);
            check(refused("(planet (seed 1) (air 2))", base, "from 0 to 1"), "more air than the Earth has", 0);
        }
        // What `ray --forms` says is what the loader reads.
        std::set<std::string> listed, materialFields, windFields, seaWindFields, directionalFields, solidFields;
        bool bareTerrain = false, coverZero = false, fullSea = false, seaRadius = false, iceRadius = false, thermalForm = false, gasForm = false, radiusForm = false;
        bool sheetBand = false, sheetDetail = false, sheetProfile = false, sheetShear = false, sheetFlow = false, spectra = false, rotation = false, epochSheet = false, sphereFrame = false, scatterPrototypes = false, scatterPieces = false, scatterAggregate = false, scatterSpectrum = false, scatterStream = false, detailStream = false, solidStream = false;
        bool veilForm = false, sheetDepth16 = false, sheetTaper = false;
        for (const std::string line : parametric::sceneForms) {
            if (line == "spectral-profile emission-wavelength-nm") {
                spectra = true;
                continue; // a session capability, no corresponding scene form
            }
            std::istringstream words(line);
            std::string name, part;
            words >> name, listed.insert(name);
            check(!refused("(" + name + ")", base, "Unknown scene form"), "the loader does not know the form " + name, 0);
            while (words >> part) {
                if (name == "distant" && part == "veil") {
                    veilForm = true;
                    continue;
                }
                if (name == "distant" && part == "sheet-depth16") {
                    sheetDepth16 = true;
                    continue;
                }
                if (name == "distant" && part == "sheet-taper") {
                    sheetTaper = true;
                    continue;
                }
                if (name == "distant" && part == "sheet-flow") {
                    sheetFlow = true;
                    continue;
                }
                if (name == "distant" && part == "sheet-shear") {
                    sheetShear = true;
                    continue;
                }
                if (name == "distant" && part == "sheet-profile") {
                    sheetProfile = true;
                    continue;
                }
                if (name == "distant" && part == "sheet-detail") {
                    sheetDetail = true;
                    continue; // optional tile inside a finite sheet
                }
                if (name == "distant" && part == "sheet-band") {
                    sheetBand = true;
                    continue; // optional thickness inside sheet, exercised above
                }
                if (name == "distant" && part == "epoch-spheres") {
                    sphereFrame = true;
                    continue; // live command, not a scene form
                }
                if (name == "distant" && part == "epoch-sheet") {
                    epochSheet = true;
                    continue;
                }
                if (name == "distant" && part == "epoch-focus") {
                    rotation = true;
                    continue; // live command, not a scene form
                }
                if (name == "far-lights" && part == "epoch-axes") continue; // live command, as above
                if (name == "viewpoint" && part == "launch") continue; // viewer option, covered by launch_viewpoint.py
                if (name == "camera" && part == "launch-restore") continue; // likewise
                if (name == "sun") continue; // it leaves out what it does not know, without a word
                if (name == "local-solid") {
                    solidFields.insert(part);
                    continue;
                }
                if (name == "sea-wind") {
                    seaWindFields.insert(part);
                    continue;
                }
                if (name == "wind") {
                    windFields.insert(part);
                    continue;
                }
                if (name == "directional") {
                    directionalFields.insert(part);
                    continue;
                }
                if (name == "material") {
                    materialFields.insert(part);
                    continue;
                }
                if (name == "planet" && part == "thermal") thermalForm = true;
                if (name == "planet" && part == "radius") radiusForm = true;
                if (name == "planet" && part == "gas") gasForm = true;
                if (name == "planet" && part == "frame-canonical") {
                    parametric::SceneData world;
                    check(parametric::SceneLoader::loadString("(planet (ground off) (frame canonical))",world,base) &&
                          !world.ground && world.planetSpec.name() == "canonical",
                          "canonical groundless frame needs no seed",0);
                    const auto origin = parametric::planetOf(world.planetSpec).home();
                    const auto basis = LandFrame::above(origin);
                    check(origin == Vec{0,0,earth} && basis.toWorld({7,11,19}) == Vec{7,-19,earth+11} &&
                          basis.toScene({7,-19,earth+11}) == QVector3D(7,11,19),
                          "canonical east, up and south axes",0);
                    parametric::SceneData explicitSeed, legacy;
                    check(parametric::SceneLoader::loadString("(planet (seed 3) (frame canonical) (ground off))",explicitSeed,base) &&
                          parametric::planetOf(explicitSeed.planetSpec).home() == origin,
                          "seed does not move the canonical frame",0);
                    check(parametric::SceneLoader::loadString("(planet (seed 3) (ground off))",legacy,base) &&
                          parametric::planetOf(legacy.planetSpec).home() == parametric::Planet::start,
                          "legacy groundless frame keeps its origin",0);
                    check(refused("(planet (frame canonical))",base,"ground off") &&
                          refused("(planet (ground off) (frame unknown))",base,"expected (frame canonical)") &&
                          refused("(planet (ground off) (frame canonical) (frame canonical))",base,"two of frame") &&
                          refused("(planet (ground off))",base,"needs a seed"),
                          "canonical frames are explicit and groundless",0);
                    continue;
                }
                if (name == "planet" && (part == "fragment-v1" || part == "fragment-fines")) part = "fragments";
                if (name == "planet" && part == "scatter-prototypes") scatterPrototypes = true;
                if (name == "planet" && part == "scatter-spectrum-v1") scatterSpectrum = true;
                if (name == "planet" && part == "scatter-aggregate-v1") scatterAggregate = true;
                if (name == "planet" && part == "scatter-pieces-v1") scatterPieces = true;
                if (name == "planet" && part == "scatter-stream") scatterStream = true;
                if (name == "planet" && part == "scatter-detail-v1") detailStream = true;
                if (name == "planet" && part == "scatter-solid-stream") solidStream = true;
                // Scatter resources include JSON and optional OBJ groups.
                // Their readers are exercised in scatter and optical_pieces.
                if (name == "planet" && (part == "scatter-v1" || part == "scatter-sample" || part == "scatter-layered" ||
                                         part == "scatter-meadow" || part == "scatter-prototypes" || part == "scatter-stream" ||
                                         part == "scatter-detail-v1" || part == "scatter-solid-stream" || part == "scatter-pieces-v1" ||
                                         part == "scatter-aggregate-v1" || part == "scatter-spectrum-v1")) part = "scatter";
                // Versioned capabilities advertise the unversioned scene forms.
                if (name == "planet" && (part == "height-source-v1" || part == "height-source-radius-v1" || part == "height-source-clear-v1" ||
                                         part == "height-source-finish-v1" || part == "height-source-stream-v1" || part == "height-source-detail-v1"))
                    part = "height-source";
                if (name == "planet" && (part == "weather-grid-v1" || part == "weather-grid-v2" ||
                                         part == "weather-sea-ice-v1" || part == "weather-currents-v1"))
                    part = "weather-grid";
                if (name == "planet" && (part == "cloud-field-v1" || part == "cloud-field-v2")) part = "cloud-field";
                if (name == "planet" && part == "ground-finish-v1") part = "ground-finish";
                if (name == "planet" && part == "sea-full") {
                    parametric::SceneData ocean;
                    fullSea = parametric::SceneLoader::loadString("(planet (seed 7) (sea 1)) (obj-mesh covers \"covers.obj\")", ocean, base) && ocean.planetSpec.sea == 1;
                    continue;
                }
                if (name == "planet" && part == "radius-sea-full") {
                    seaRadius = true; // permitted combination of existing fields, exercised below
                    continue;
                }
                if (name == "planet" && part == "radius-sea-ice") {
                    iceRadius = true;
                    continue;
                }
                if (name == "planet" && part == "cover-zero") {
                    coverZero = true; // advertises an allowed value of cover, tested above
                    continue;
                }
                if (name == "include") {
                    // Try the shipped resource with just a palette, no generated vegetation.
                    const std::filesystem::path scenes = count > 2 ? argument[2] : "scenes";
                    check(std::filesystem::is_regular_file(scenes / part), "missing scene resource " + part, 0);
                    if (part != "planet/bare.inc") continue;
                    bareTerrain = true;
                    std::filesystem::create_directories(folder / "planet/models");
                    for (const auto file : {"planet/frame.inc", "planet/bare.inc"})
                        std::filesystem::copy_file(scenes / file, folder / file);
                    for (const auto file : {"covers.obj", "covers.mtl"})
                        std::filesystem::copy_file(folder / file, folder / "planet/models" / file);
                    parametric::SceneData rock;
                    const auto scene = "(include \"" + part + "\") (planet (seed 1) (bare .2 .2 .2))";
                    check(parametric::SceneLoader::loadString(scene, rock, base) && rock.ground && rock.planetSpec.bare &&
                          rock.objMeshes.size() == 1 && rock.objMeshes.count(parametric::SceneData::landCovers),
                          "bare terrain keeps the palette without loading plants", rock.objMeshes.size());
                    continue;
                }
                parametric::SceneData any;
                std::string why;
                parametric::SceneLoader::loadString(name == "distant" ? planet + "(distant a (" + part + "))" : "(planet (" + part + "))", any, base, &why);
                check(why.find("not " + part) == std::string::npos, name + " does not take " + part, 0);
            }
        }
        check(solidFields == std::set<std::string>{"box"}, "local-solid only advertises a box", 0);
        check(sheetDepth16, "distant 16-bit sheet depth",0);
        check(sheetTaper,"distant sheet taper",0);
        check(sheetBand && sheetDetail && sheetProfile && sheetShear && sheetFlow, "distant sheet thickness, detail, profile, shear and flow",0);
        check(veilForm,"ray --forms advertises distant veil",0);
        check(rotation && epochSheet, "distant focus and optical preview",0);
        check(sphereFrame, "distant sphere preview",0);
        check(scatterSpectrum, "ray --forms advertises optional shape detail", 0);
        check(scatterAggregate, "ray --forms advertises aggregate optical meshes", 0);
        check(scatterPieces, "ray --forms advertises optional OBJ piece groups", 0);
        check(solidStream, "ray --forms advertises solid scatter support", 0);
        check(scatterStream, "ray --forms advertises incremental scatter regions", 0);
        check(detailStream, "ray --forms advertises bounded scatter refinement", 0);
        check(scatterPrototypes, "ray --forms advertises scene-owned scatter prototypes", 0);
        check(bareTerrain, "ray --forms advertises the bare terrain include", 0);
        check(directionalFields == std::set<std::string>{"toward","color","intensity","shadow","epoch-lights"},
              "directional capabilities", 0);
        {
            using namespace parametric;
            put("dry.map", "");
            const std::string ground = R"((obj-mesh covers "covers.obj") (planet (seed 1) (height-map "dry.map" dry) (air 0) (cover 0) (bare .1 .2 .3)))";
            const std::string colors = "(color 1 .25 .5) (intensity 0.023) ";
            const std::string light = "(directional (toward 3 4 0) " + colors + "(shadow on))";
            SceneData test;
            check(SceneLoader::loadString(light + ground + "(planet (thermal 1000 30) (radius 4444066))", test, base) &&
                  test.lights.directional && test.planetSpec.thermal, "independent light before terrain", 0);
            if (const auto& source = test.lights.directional) {
                check(test.lights.sun.intensity == 0 && source->enabled() && source->shadow &&
                      source->toward == std::array<double,3>{.6,.8,0} && source->local.g == .25f,
                      "only the second source shines",0);
                test.lights.pointLights.push_back({1,2,3,1,1,1,1,3});
                const auto row = test.lights.buildBuffer();
                check(row.size() == 3 && test.lights.totalCount() == 2 && row[1].intensity == 3 &&
                      row[2].intensity == .023f, "second direction stays outside finite light range",0);
            }
            SceneData off;
            check(SceneLoader::loadString(ground + "(directional (toward 0 1 0) (color 1 1 1) (intensity 0) (shadow off))",
                  off,base) && off.lights.directional && !off.lights.directional->enabled() && !off.lights.directional->shadow,
                  "explicit zero and shadow off",0);
            for (const std::string& bad : {light, light + ground + light,
                    ground + "(directional (toward 1 2 3) " + colors + ")",
                    ground + "(directional (toward 0 0 0) " + colors + "(shadow off))",
                    ground + "(directional (toward 1 0 0) " + colors + "(shadow maybe))",
                    ground + "(directional (toward 1 0 0) " + colors + "(shadow on) (shadow off))",
                    ground + "(directional (toward 1 0 0) " + colors + "(shadow on) (radius 2))",
                    ground + "(directional (toward 1 0 0) (color 2 1 1) (intensity 1) (shadow off))",
                    ground + "(directional (toward 1 0 0) (color 1 1 1) (intensity 1001) (shadow off))",
                    ground + "(directional (toward 1 0 0) (color 1 1 1) (intensity 1e-100) (shadow off))",
                    light + R"((obj-mesh covers "covers.obj") (planet (seed 1) (height-map "dry.map" dry) (air 1) (cover 0) (bare 1 1 1)))",
                    light + R"((obj-mesh covers "covers.obj") (planet (seed 1) (air 0) (cover 0) (bare 1 1 1)))"}) {
                SceneData rejected;
                check(!SceneLoader::loadString(bad, rejected, base), "unsupported directional scene",0);
            }
        }
        check(radiusForm, "ray --forms advertises numeric ground radius", 0);
        {
            using namespace parametric;
            // Parser checks use a placeholder file. Loading and sampling are tested in landforms.
            put("relief.map", "");
            const std::string dry = R"((obj-mesh covers "covers.obj") (planet (seed 1) (height-map "relief.map" test) (air 0) (cover 0) (bare .1 .2 .3) )";
            const std::string near = "(distant neighbor (at 500000 0 0) (r 2500))";
            for (int radius : {100000, 4444066, 20000000}) {
                SceneData loaded;
                check(SceneLoader::loadString(dry + "(radius " + std::to_string(radius) + "))", loaded, base) &&
                      loaded.planetSpec.radiusM == radius, "radius in whole metres", radius);
            }
            SceneData small;
            check(SceneLoader::loadString(near + dry + "(radius 100000))", small, base),
                  "distant before a smaller sphere", 0);
            for (auto value : {"99999","100000.25","20000001","1e300","100000 200000"}) {
                SceneData rejected;
                check(!SceneLoader::loadString(dry + "(radius " + value + "))", rejected, base),
                      "radius must be a bounded whole number",0);
            }
            for (auto bad : {dry + "(radius 100000) (radius 100000))", dry + "(radius 100000) (ground off))",
                             dry + "(radius 100000)) (clear (box 0 0 1 1))", dry + "(radius 100000) (sea 1))",
                             dry + "(radius 100000)) (lake (at 0 0) (r 100) water)", near + dry + "(radius 500000))",
                             dry + "(radius 500000))" + near,
                             std::string(R"((obj-mesh covers "covers.obj") (planet (seed 1) (radius 100000) (air 0) (cover 0) (bare 1 1 1)))")}) {
                SceneData rejected;
                check(!SceneLoader::loadString(bad, rejected, base), "incompatible radius accepted",0);
            }
        }
        check(gasForm, "ray --forms advertises numeric gas", 0);
        {
            using namespace parametric;
            const std::string globe = "(obj-mesh covers \"covers.obj\") (planet (seed 1) ";
            const std::string gas = "(gas (height 5684.93) (scatter .22 .35 0) (absorb 0 .05 1))";
            SceneData clear;
            const bool loaded = SceneLoader::loadString(globe + gas + "(cover 0))", clear, base);
            check(loaded && clear.planetSpec.gas && clear.planetSpec.gas->height == 5684.93,
                  "gas and cloud cover resolve together", 0);
            if (clear.planetSpec.gas) {
                const AirTables column(*clear.planetSpec.gas);
                const auto through = column.sunlight(1,0);
                check(column.scattering(0)[2] == 0 && column.extinction(0)[2] > 0, "pure absorption has no source", 0);
                check(std::abs(through[0]-std::exp(-.22)) < .001 && std::abs(through[1]-std::exp(-.40)) < .001 &&
                      std::abs(through[2]-std::exp(-1.)) < .001, "zenith transmission includes absorption once", through[1]);
                check(column.sunlight(-1,0)[0] == 0 && column.sunlight(.2,0)[0] < through[0],
                      "a longer path attenuates the primary", 0);
            }
            for (const auto bad : {gas, "(air 1) (cover 0)" + gas, "(ground off) (cover 0)" + gas, "(cover .5)" + gas,
                                   "(cover 0)" + gas + gas, "(cover 0) (thermal 0 0)" + gas,
                                   std::string("(cover 0) (gas (height 8000) (scatter 0 0 0))")}) {
                SceneData rejected;
                check(!SceneLoader::loadString(globe + bad + ")", rejected, base), "incompatible gas accepted", 0);
            }
            for (const auto bad : {"(height 999)", "(height 20001)", "(height 1000) (height 2000)",
                                   "(height 1200) (dust 0)"}) {
                SceneData rejected;
                check(!SceneLoader::loadString(globe + "(cover 0) (gas " + bad + " (scatter 1 1 1) (absorb 0 0 0)))", rejected, base),
                      "invalid gas height or unsupported component accepted", 0);
            }
            for (const auto bad : {"1 0", "-1 0 0", "0 0 8", "nan 0 0"}) {
                SceneData rejected;
                check(!SceneLoader::loadString(globe + "(cover 0) (gas (height 8000) (scatter " + bad + ") (absorb 0 0 1)))", rejected, base),
                      "invalid gas optical depth accepted", 0);
            }
            for (double h : {1000., 20000.}) {
                const AirTables test(GasColumn{h,{8,0,0},{0,8,0}});
                const auto through = test.sunlight(1,0);
                const double expected = std::exp(-8 * (1 - std::exp(-AirTables::top/h)));
                check(std::abs(through[0]/expected - 1) < .035 && through[0] == through[1] && through[2] == 1,
                      "bounded optical depths preserve vacuum and finite-top extinction",through[0]);
                bool finite = true;
                for (const auto& row : test.cells)
                    for (int band = 0; band < 3; ++band) finite &= std::isfinite(row[band]) && row[band] >= 0;
                check(finite, "multiple scatter stays finite at the envelope", h);
            }
        }
        check(thermalForm, "ray --forms advertises ground emission", 0);
        check(spectra, "ray --forms advertises live thermal emission wavelengths", 0);
        {
            const auto request = [](QJsonArray bands) {
                return SpectralRequest::read({{"name","detector"},{"emissionWavelengthNm",bands}});
            };
            const SpectralView selected{request({2500,853.5,300}),{}};
            check(selected.emission() && selected.name() == "detector" &&
                  selected.channels() == QJsonArray{2500,853.5,300}, "display order and closed wavelength bounds", 0);
            for (const auto& bad : {QJsonArray{2500.1,850,300}, QJsonArray{2500,850,299.9},
                    QJsonArray{1000,"850",500}, QJsonArray{700,800}, QJsonArray{1000,900,800,700}})
                check(request(bad).invalid && !SpectralView{request(bad),{}}.emission(), "invalid triplet is never partially applied", 0);
            const SpectralView refused{selected.request,QStringLiteral("unsupported")};
            check(!refused.emission() && refused.name()=="eye" && !SpectralView{}.emission(),
                  "rejection retains the ordinary display", 0);
            check(std::abs(thermal::thermalRadiance(2304.98f,952.632f)-216.893f)<.002f, "infrared radiance per nm", 0);
        }
        {
            using namespace thermal;
            const std::string dry = "(obj-mesh covers \"covers.obj\") (planet (seed 5) (air 0) (sea 0) ";
            parametric::SceneData scene;
            check(parametric::SceneLoader::loadString(dry + "(thermal 140.77 1600000))",scene,base)
                  && scene.planetSpec.thermal && scene.planetSpec.thermal->normal == 1600000,
                  "thermal absorbs two numeric fluxes", 0);
            parametric::SceneData cold;
            check(parametric::SceneLoader::loadString(dry + "(thermal 0 0))",cold,base) && cold.planetSpec.thermal,
                  "thermal preserves explicit zero flux", 0);
            for (const auto& bad : {dry + "(thermal -1 0))", dry + "(thermal 1))", dry + "(thermal 0 1000000000001))",
                                    dry + "(thermal 1 2) (ground off))", dry + "(thermal 1 2) (thermal 3 4))",
                                    std::string("(planet (seed 5) (sea 1) (air 0) (thermal 1 2)) (obj-mesh covers \"covers.obj\")"),
                                    std::string("(planet (seed 5) (sea 0) (air 1) (thermal 1 2)) (obj-mesh covers \"covers.obj\")")}) {
                parametric::SceneData rejected;
                check(!parametric::SceneLoader::loadString(bad,rejected,base), "invalid thermal ground accepted", 0);
            }
            const float kelvin = thermalKelvin(140.77f + 1600000.f);
            check(std::abs(kelvin - 2304.81788) < .001, "unit emissivity normal temperature", kelvin);
            check(thermalRadiance(thermalKelvin(0),thermalRed) == 0 && thermalRadiance(thermalKelvin(140.77f),thermalRed) < 1.e-28,
                  "cold surfaces approach zero radiance", 0);
            check(std::abs(thermalRadiance(kelvin,thermalRed) - 64.41720) < .001 &&
                  std::abs(thermalRadiance(kelvin,thermalGreen) - 27.85455) < .001 &&
                  std::abs(thermalRadiance(kelvin,thermalBlue) - 4.97893) < .001 && thermalRadiancePerUnit == 10,
                  "RGB Planck radiance and display scale", 0);
        }
        {
            const std::string prefix = "(obj-mesh covers \"covers.obj\") (planet (seed 1) (landforms plates) "
                                       "(bare .2 .2 .2) (cover 0) (radius 500000) ";
            const std::string solid = "(material sample (type diffuse) (rgb .7 .8 .9)) "
                "(local-solid test (box (half .3 .06 .3)) (density 917) (at 0 .25 0) sample)";
            for (const auto& air : {"(air 0)", "(gas (height 10000) (scatter .1 .2 .3) (absorb 0 0 0))"}) {
                parametric::SceneData loaded;
                check(parametric::SceneLoader::loadString(prefix + "(sea 1)" + air + ") " + solid, loaded, base)
                      && loaded.planetSpec.name() == "1-plates-sea1-r500000" && loaded.localSolid.has_value(),
                      "explicit sea datum and local material", 0);
                for (bool facets : {false, true}) {
                    parametric::SceneData frozen;
                    const auto scene = prefix + "(sea 1) (ice .6 .7 .8)" + air +
                        (facets ? "(solid-facets 1.309 .06))" : ")");
                    check(parametric::SceneLoader::loadString(scene, frozen, base) &&
                          frozen.planetSpec.name() == "1-plates-sea1-r500000" && frozen.planetSpec.ice &&
                          frozen.planetSpec.solidFacets.has_value() == facets,
                          "complete frozen sea with an explicit datum", 0);
                }
            }
            for (const auto& bad : {"(sea .4) (air 0)", "(sea 1) (air .7)", "(sea .95) (ice 1 1 1) (air 0)",
                                   "(sea 1) (ice 1 1 1) (air .7)", "(sea 1) (air 0) (solid-facets 1.309 .06)",
                                   "(sea 1) (ice 1 1 1) (gas (height 10001) (scatter .1 .2 .3) (absorb 0 0 0))",
                                   "(sea 1) (gas (height 10001) (scatter .1 .2 .3) (absorb 0 0 0))"}) {
                parametric::SceneData rejected;
                check(!parametric::SceneLoader::loadString(prefix + bad + ")", rejected, base),
                      "unsupported ocean calibration",0);
            }
            const std::string ice = "(obj-mesh covers \"covers.obj\") (planet (sea 1) (ice 1 1 1) (radius 500000) (air 0) ";
            for (const auto& bad : {"(cover 0))", "(bare .3 .3 .3) (cover .1))", "(bare .3 .3 .3) (cover 0) (ground off))",
                                   "(bare .3 .3 .3) (cover 0)) (sea-wind (at 4 -20) (toward 65) (speed 2))",
                                   "(bare .3 .3 .3) (cover 0)) (lake (at 0 0) (r 100) water)"}) {
                parametric::SceneData rejected;
                check(!parametric::SceneLoader::loadString(ice + bad, rejected, base),
                      "unsupported frozen sea calibration", 0);
            }
        }
        for (const auto field : {"at", "offset", "toward", "speed"})
            check(seaWindFields.count(field), std::string("missing sea-wind field ") + field, 0);
        {
            const std::string sea = "(planet (seed 5) (sea 1)) (obj-mesh covers \"covers.obj\")";
            const std::string wind = "(sea-wind (at 4 -20) (offset 300 -10) (toward 65) (speed 0))";
            parametric::SceneData scene;
            check(parametric::SceneLoader::loadString(wind + sea, scene, base) &&
                  scene.planetSpec.seaWind && scene.planetSpec.seaWind->north == -10 &&
                  scene.planetSpec.seaWind->speed == 0, "explicit sea wind", 0);
            for (const auto& bad : {wind, sea + wind + wind, sea + "(sea-wind (at 91 0) (speed 1) (toward 0))",
                                    sea + "(sea-wind (at 0 0) (speed 1) (toward 360))",
                                    sea + "(sea-wind (at 0 0) (speed 61) (toward 0))",
                                    sea + "(sea-wind (at 0 0) (speed 1) (speed 4) (toward 0))",
                                    sea + "(sea-wind (at 0 0) (speed 4))"}) {
                parametric::SceneData rejected;
                check(!parametric::SceneLoader::loadString(bad, rejected, base), "invalid sea-wind accepted", 0);
            }
        }
        for (const auto field : {"speed", "azimuth", "speed-zero"})
            check(windFields.count(field), std::string("missing wind field ") + field, 0);
        {
            parametric::SceneData calm;
            check(parametric::SceneLoader::loadString("(wind (speed 9) (azimuth 0)) (wind (speed 0) (azimuth 90))", calm, base) &&
                  calm.windSpeedSet && calm.wind[0] == 0 && calm.wind[1] == 0, "explicit calm replaces wind", 0);
        }
        for (const auto field : {"liquid", "density", "tension", "ior"})
            check(materialFields.count(field), std::string("missing material field ") + field, 0);
        {
            parametric::SceneData sea;
            const auto text = "(material sample (type liquid) (density 450) (tension 0.02) (ior 1.27))"
                              " (surface-gravity 1.6) (planet (seed 5) (sea 1 sample)) (obj-mesh covers \"covers.obj\")";
            const bool read = parametric::SceneLoader::loadString(text, sea, base);
            check(read && !sea.windSpeedSet && sea.surfaceGravity && sea.liquids.count(sea.planetSpec.seaOf), "a registered liquid surface", 0);
            if (read && sea.surfaceGravity && sea.liquids.count(sea.planetSpec.seaOf)) {
                const auto& fluid = sea.liquids.at(sea.planetSpec.seaOf);
                const auto material = sea.materials.find(sea.planetSpec.seaOf);
                check(fluid.density == 450 && fluid.tension == .02f &&
                      sea.materials.materials().at(material).ior == 1.27f, "optical and wave inputs", 0);
                const parametric::Waves waves(6, 0, 5e5, *sea.surfaceGravity, fluid);
                check(!waves.list.empty(), "resolved waves", 0);
                for (const auto& wave : waves.list) {
                    const auto k = std::hypot(wave.kx, wave.kz);
                    const auto dispersion = 1.6 * k + (.02 / 450.) * k * k * k;
                    check(std::abs(wave.speed * wave.speed / dispersion - 1) < 1e-6, "liquid dispersion", k);
                }
            }
        }
        check(seaRadius, "ray --forms advertises explicit radius on full seas", 0);
        check(iceRadius, "ray --forms advertises explicit radius on frozen seas", 0);
        check(fullSea, "ray --forms advertises continuous sea coverage", 0);
        check(coverZero, "ray --forms advertises explicit zero cloud cover", 0);
        std::ifstream loader(count > 1 ? argument[1] : "src/parametric/scene/scene_loader.h");
        const std::string source{std::istreambuf_iterator<char>(loader), {}};
        const std::regex asks("cmd == \"([a-z-]+)\"");
        int found = 0;
        for (std::sregex_iterator i(source.begin(), source.end(), asks), end; i != end; ++i, ++found) check(listed.count((*i)[1]) == 1, "ray --forms leaves out " + (*i)[1].str(), 0);
        check(found > 30, "the source of the loader is there", found);
        check(refused(planet + "(far-lights \"bad.lights\")", base, "line 2: a light takes seven numbers"), "too few numbers", 0);
        check(refused(planet + "(far-lights \"word.lights\")", base, "seven numbers"), "a word after the numbers", 0);
        check(refused(planet + "(far-lights \"some.lights\" (gain 300))", base, "nothing else"), "lights are as bright as the file says", 0);
        check(refused(planet + "(far-lights \"none.lights\")", base, "needs a direction"), "no direction", 0);
        check(refused(planet + "(far-lights \"blinding.lights\")", base, "line 1: a far light has at most"), "more lux than a float holds", 0);
        check(refused(planet + "(far-lights \"black.lights\")", base, "line 1: a color needs a part"), "a color that a float takes for black", 0);
        check(refused(planet + "(far-lights \"glaring.lights\")", base, "line 1: a color goes up to"), "a color that no float holds", 0);
        std::filesystem::remove_all(folder);
    }
    if (failures) printf("%d checks failed\n", failures);
    return failures != 0;
}
