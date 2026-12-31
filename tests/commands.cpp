// The table of commands: it accepts what the program always accepted, keys mean
// one thing at a time, typed lines become commands, and the document agrees.
//   commands_test docs/scene-controls.md           compares
//   commands_test docs/scene-controls.md --write   puts the tables in
#include "../src/apps/ray/commands.h"
#include "../src/apps/ray/view_resolution.h"
#include "../src/apps/ray/display_optics.h"
#include "../src/apps/ray/wet_lens.h"
#include "../src/apps/ray/windscreen.h"
#include "../src/apps/ray/epoch_blend.h"
#include "../src/apps/ray/scene_files.h"
#include <QTemporaryDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <cmath>
#include <cstdio>
#include <map>
#include <random>
#include <set>
using namespace commands;

#define CHECK(expr)                                                              \
    do {                                                                         \
        if (!(expr)) return fprintf(stderr, "Failed at line %d: %s\n", __LINE__, #expr), 1; \
    } while (0)

namespace {
// How commands were checked before there was a table, word for word. Scripts
// rely on it, so what it knows stays as it is. Do not extend it.
bool accepted(const QJsonArray& args) {
    if (args.isEmpty() || !args[0].isString()) return false;
    const auto op = args[0].toString();
    if (op == "set") return args.size() == 3 && args[1].isString() && args[2].isDouble();
    if (op == "reload") return args.size() == 1;
    if (op == "call" || op == "spawn" || op == "emit" || op == "repeat") {
        if (args.size() != 2 || !args[1].isString())
            return false;
    } else if (op == "pause-tracks" || op == "restart-tracks" || op == "screenshot" || op == "clear" || op == "pause" || op == "restart" || op == "reset") {
        if (args.size() != 1)
            return false;
    } else if (op == "save-image" || op == "export-ply") {
        if (args.size() == 4 && op == "export-ply") {
            if (args[2].toInt() < 2 || args[2].toInt() > 64 ||
                args[3].toInt() < 1 || args[3].toInt() > 4096) return false;
        } else if (args.size() != 2) return false;
        if (!args[1].toString().endsWith(op == "save-image" ? ".png" : ".ply", Qt::CaseInsensitive))
            return false;
    } else if (op == "cancel-export") {
        if (args.size() != 1) return false;
    } else if (op == "viewpoint") {
        if (args.size() != 2 || args[1].toString().isEmpty()) return false;
    } else if (op == "seek-tracks") {
        if (args.size() != 2 || !(args[1].toDouble(-1) >= 0 && args[1].toDouble() < 1e9)) return false;
    } else if (op == "splat-count") {
        if (args.size() != 2 || args[1].toInt() < 1000 || args[1].toInt() > 4000000) return false;
    } else if (op == "level-pixels") {
        if (args.size() < 3 || args.size() > 6 || args[1].toDouble() < 0 || !(args[2].toDouble() > 0)) return false;
        if (args.size() == 6 && !(args[5].toDouble() > 0 && args[5].toDouble() <= 1)) return false;
    } else if (op == "exposure") {
        // These have words since then, which the old rules did not know.
        if (args.size() == 1 || (args[1].isString() && QStringList{"eye", "camera", "fixed"}.contains(args[1].toString()))) return refusal(args).isEmpty();
        if (args.size() < 2 || args.size() > 3 || !args[1].isDouble() || !(args[1].toDouble() >= -10 && args[1].toDouble() <= 16) || (args.size() == 3 && !args[2].isBool())) return false;
    } else if (op == "splat-size") {
        if (args.size() != 2 || !(args[1].toDouble() >= .05 && args[1].toDouble() <= 1)) return false;
    } else if (op == "walk" || op == "splat-geometry" || op == "splat-caustics" || op == "show-splats" || op == "light-memory" || op == "shadow-cache" || op == "splat-levels") {
        if (args.size() != 2 || !args[1].isBool()) return false;
    } else if (op == "fly") {
        if (args.size() != 1) return false;
    } else if (op == "stride") {
        if (args.size() != 5 || !args[4].isBool()) return false;
        for (int i = 1; i < 4; ++i)
            if (!args[i].isDouble() || std::abs(args[i].toDouble()) > 1) return false;
    } else if (op == "antialias") {
        if (args.size() != 2 || !args[1].isBool()) return false;
        return true;
    } else if (op == "orbit" || op == "distance" || op == "turn") {
        if (args.size() != 2 || !args[1].isDouble())
            return false;
        const double value = args[1].toDouble();
        if (!std::isfinite(value) || (op == "orbit" || op == "turn" ? std::abs(value) > 360 : value < .001 || value > 1e6))
            return false;
    } else if (op == "select") {
        if (args.size() != 2 || args[1].toInt(-2) < -1)
            return false;
    } else if (op == "move" || op == "impulse" || op == "target") {
        if (op != "target" && (args.size() != 5 || args[1].toInt(-1) < 0))
            return false;
        if (op == "target" && args.size() != 4)
            return false;
        for (int i = args.size() - 3; i < args.size(); i++)
            if (!args[i].isDouble() || std::abs(args[i].toDouble()) > 1e8) // a planet from far away
                return false;
    } else
        return false;
    return true;
}
const char* const before[] = {"set", "reload", "call", "spawn", "emit", "repeat", "pause-tracks", "restart-tracks", "screenshot", "clear", "pause", "restart", "reset", "save-image", "export-ply", "cancel-export",
                              "viewpoint", "seek-tracks", "splat-count", "level-pixels", "exposure", "splat-size", "walk", "splat-geometry", "splat-caustics", "show-splats", "light-memory", "shadow-cache",
                              "splat-levels", "fly", "stride", "antialias", "orbit", "distance", "turn", "select", "move", "impulse", "target", "mode", "", "Walk"};

std::string show(const QJsonArray& args) { return QJsonDocument(args).toJson(QJsonDocument::Compact).toStdString(); }
bool typedAs(const char* line, const QJsonArray& args) {
    const auto got = parse(line);
    if (got.error.isEmpty() && got.args == args) return true;
    fprintf(stderr, "%s became %s %s\n", line, show(got.args).c_str(), qPrintable(got.error));
    return false;
}
bool refusedWith(const char* line, const char* part) {
    const auto got = parse(line);
    if (got.args.isEmpty() && got.error.contains(part) && !got.error.contains('\n')) return true;
    fprintf(stderr, "%s: %s\n", line, qPrintable(got.error));
    return false;
}
QJsonArray press(const char* key, const Here& here, const QJsonArray& now = {}) {
    const auto p = pressed(QKeySequence(key), here);
    return p ? pressArguments(p, now) : QJsonArray();
}

constexpr char begins[] = "<!-- The table in src/apps/ray/commands.cpp writes this part. -->\n", ends[] = "<!-- End of that part. -->\n";
int document(const QString& path, bool write) {
    QFile file(path);
    CHECK(file.open(QIODevice::ReadOnly));
    auto text = QString::fromUtf8(file.readAll());
    file.close();
    const auto start = text.indexOf(begins), end = text.indexOf(ends);
    CHECK(start >= 0 && end > start);
    const auto from = start + qsizetype(qstrlen(begins));
    const auto there = text.mid(from, end - from).split('\n'), wanted = ("\n" + markdown() + "\n").split('\n');
    if (write) {
        text.replace(from, end - from, wanted.join('\n'));
        CHECK(file.open(QIODevice::WriteOnly) && file.write(text.toUtf8()) > 0);
        return 0;
    }
    int wrong = 0;
    for (const auto& line : wanted)
        if (!there.contains(line)) fprintf(stderr, "Missing in %s:\n  %s\n", qPrintable(path), qPrintable(line)), ++wrong;
    for (const auto& line : there)
        if (!wanted.contains(line)) fprintf(stderr, "Not in the table of commands:\n  %s\n", qPrintable(line)), ++wrong;
    if (wrong || there != wanted) return fprintf(stderr, "Run commands_test %s --write\n", qPrintable(path)), 1;
    return 0;
}
} // namespace

int main(int argc, char** argv) {
    if (argc > 2) return document(argv[1], true);

    const QJsonArray epoch{"epoch-sun", 9007199254740991LL, 4294967297LL, -1e12, 1e12, 0, 0, 1, 1, .8, .7, 2, 0, 90};
    CHECK(refusal(epoch).isEmpty());
    for (const auto& [i,bad] : std::map<int,double>{{1,1.25},{2,0},{3,-1e12-1},{4,1e12+1},{8,-.01},{11,1e6+1},{12,-1},{13,90.01}}) {
        auto args = epoch;
        args[i] = bad;
        CHECK(!refusal(args).isEmpty());
    }
    auto pair = epoch;
    pair[0] = "epoch-lights";
    CHECK(!refusal(pair).isEmpty());
    pair << 1.000001 << 0 << 0 << .3 << .5 << 1 << 1000;
    CHECK(refusal(pair).isEmpty());
    for (const auto& [i,bad] : std::map<int,double>{{1,1.25},{2,0},{4,-1e12-1},{8,1e6+1},
                                                    {17,-.1},{18,1.01},{19,-1},{20,1000.01}}) {
        auto args = pair;
        args[i] = bad;
        CHECK(!refusal(args).isEmpty());
    }
    QString reason;
    parametric::LightList loaded;
    CHECK(EpochLighting::read(epoch,loaded,reason));
    const auto withSky = [&](QJsonArray args) {
        args << -1e12 << 0 << 0 << -1 << 0 << 1 << 0 << 1 << 0 << 0;
        CHECK(refusal(args).isEmpty());
        const auto result = EpochLighting::read(args,loaded,reason);
        CHECK(result && result->sky && result->sky->base == -1e12);
        CHECK(result->sky->transform({1,0,0}) == (EpochSky::Vec{0,0,-1}));
        parametric::Distant body;
        body.name = "one";
        body.radius = 10;
        body.light.emplace();
        body.track.emplace();
        QJsonArray lighting;
        for (qsizetype i=5;i<args.size();++i) lighting.append(args[i]);
        const QJsonArray x{1,0,0}, y{0,1,0}, z{0,0,1};
        const QJsonObject path{{"center",x},{"u",y},{"v",z}};
        QJsonObject row{{"id","one"},{"center",QJsonArray{1000,0,0}},{"radius",10},{"axis",y},
                        {"turnDeg",45},{"lightTowardWorld",z},{"lightStrength",1.},{"track",path}};
        QJsonObject frame{{"epochSeconds",args[4]},{"spheres",QJsonArray{row}},{"lighting",lighting}};
        const auto parseFrame = [&]() {
            const auto packet = QJsonDocument(frame).toJson(QJsonDocument::Compact).toBase64(QByteArray::Base64UrlEncoding);
            const QJsonArray request{"epoch-spheres",args[1],args[2],args[3],args[4],QString::fromLatin1(packet)};
            return EpochLighting::frame(request,loaded,{body},100.,reason);
        };
        auto motion = parseFrame();
        CHECK(motion && motion->sky && motion->sky->spheres.size() == 1);
        frame["blendMs"] = 201;
        CHECK(!parseFrame());
        frame["blendMs"] = 140;
        CHECK(parseFrame()->blendMs == 140);
        auto next = *motion;
        auto& neighbor = next.sky->spheres[0];
        neighbor.center = {1000*std::cos(.04),1000*std::sin(.04),0};
        neighbor.turn -= 2*M_PI-.1;
        neighbor.track->center = {std::cos(.04),std::sin(.04),0};
        next.sky->columns[0] = {std::sin(.04),0,-std::cos(.04)};
        next.sky->columns[2] = {std::cos(.04),0,std::sin(.04)};
        CHECK(epoch_blend::compatible(*motion,next));
        auto half = epoch_blend::between(*motion,next,.5);
        const auto& point = half.sky->spheres[0];
        CHECK(half.sky->valid() && std::abs(point.center[1]-1000*std::sin(.02)) < 1e-9);
        CHECK(std::abs(point.turn - M_PI/4 - .05) < 1.e-10);
        CHECK(std::abs(epoch_blend::length(point.track->center) - 1.) < 1.e-12);
        CHECK(epoch_blend::between(next,*motion,.5).sky->spheres[0].center == point.center);
        neighbor.center = {-1000,0,0};
        CHECK(!epoch_blend::compatible(*motion,next));
        motion->sky->spheres[0].apply(body);
        CHECK(body.at[0] == 1000 && body.track->v[2] == 1 && body.light->toward[2] == 1);
        frame["epochSeconds"] = 0;
        CHECK(!parseFrame());
        frame["epochSeconds"] = args[4];
        frame["spheres"] = QJsonArray{};
        CHECK(!parseFrame());
        for (const auto field : {"id","radius","center","axis","turnDeg","lightTowardWorld","lightStrength","track"}) {
            auto incomplete = row;
            incomplete.remove(field);
            frame["spheres"] = QJsonArray{incomplete};
            CHECK(!parseFrame());
        }
        row["center"] = QJsonArray{110,0,0};
        frame["spheres"] = QJsonArray{row};
        CHECK(!parseFrame()); // touches local ground
        args[args.size()-3] = -1;
        CHECK(!EpochLighting::read(args,loaded,reason)); // reflection
        args[args.size()-3] = .5;
        CHECK(!EpochLighting::read(args,loaded,reason)); // non-unit
        args.removeLast();
        CHECK(!refusal(args).isEmpty() && !EpochLighting::read(args,loaded,reason));
        return 0;
    };
    CHECK(withSky(epoch) == 0);
    CHECK(!EpochLighting::read(pair,loaded,reason));
    loaded.directional.emplace().shadow = true;
    CHECK(!EpochLighting::read(epoch,loaded,reason));
    const auto lights = EpochLighting::read(pair,loaded,reason);
    CHECK(withSky(pair) == 0);
    CHECK(lights && !lights->sky && lights->extra && lights->extra->shadow && lights->extra->enabled());
    CHECK(lights->extra->toward[0] == 1. && lights->extra->local.r == .3f);
    for (const auto& [i,bad] : std::map<int,double>{{7,0},{14,-2},{17,1e-100},{20,1e-100}}) {
        auto args = pair;
        args[i] = bad;
        CHECK(!EpochLighting::read(args,loaded,reason));
        CHECK(loaded.sun.intensity == 0 && !loaded.directional->enabled());
    }
    loaded.sun = lights->sun;
    loaded.directional = lights->extra;
    CHECK(lights->matches(loaded));
    pair[14] = -1;
    const auto turned = EpochLighting::read(pair,loaded,reason);
    CHECK(turned && !turned->matches(loaded));
    pair[14] = 1;
    pair[20] = 0;
    const auto off = EpochLighting::read(pair,loaded,reason);
    CHECK(off && !off->matches(loaded) && !off->extra->enabled() && off->extra->shadow);
    const QJsonArray focus{"epoch-focus",1,1,0,60,"globe",0,0,1e16,500,1000,0,1,0,90,3,4,0,1e9};
    CHECK(refusal(focus).isEmpty());
    auto optical = focus;
    optical.append("eyJzaGVldCI6bnVsbH0");
    CHECK(refusal(optical).isEmpty());
    optical.append("extra");
    CHECK(!refusal(optical).isEmpty());
    optical.removeLast();
    optical[19] = false;
    CHECK(!refusal(optical).isEmpty());
    auto incomplete = focus;
    incomplete[18] = 0;
    CHECK(refusal(incomplete).isEmpty());
    for (int count = 0; count < 4; ++count) {
        incomplete.removeLast();
        CHECK(!refusal(incomplete).isEmpty());
    }
    for (const auto& [i,bad] : std::map<int,QJsonValue>{{1,1.5},{2,0},{3,1e12+1},{4,-1e12-1},
            {5,""},{6,-1e17},{8,1e17},{9,0},{10,0},{11,3},{14,1e6+1},{15,"0"},{18,1e9+1}}) {
        auto args = focus;
        args[i] = bad;
        CHECK(!refusal(args).isEmpty());
    }
    auto shortEpoch = epoch;
    shortEpoch.removeLast();
    CHECK(!refusal(shortEpoch).isEmpty());
    // Accepted and refused as ever. All short forms of these values, then long
    // ones by chance, made of values that some command takes.
    {
        const QJsonArray values{QJsonValue(), true, false, "", "x", "a.png", "B.PNG", "a.ply", "b.Ply", ".png", -1e9, -1e8, -361, -360, -11, -10, -2, -1, -.5, 0, 1e-300, .001, .0009, .05, .049, .5, 1, 1.5, 2, 10, 10.01, 12, 16, 16.01,
                                64, 65, 360, 361, 999, 1000, 4096, 4097, 4e6, 4000001, 1e6, 1000001, 1e8, 1.1e8, 999999999.5, 1e9, 3e9, 1e300, QJsonArray{1}, QJsonObject{}};
        const QJsonArray likely{true, "a.ply", -1, 0, .5, 1, 2, 64, 1e9};
        size_t yes = 0, no = 0;
        const auto same = [&](const QJsonArray& args) {
            const bool ever = accepted(args), now = refusal(args).isEmpty();
            ++(ever ? yes : no);
            if (ever != now) fprintf(stderr, "%s was %s\n", show(args).c_str(), ever ? "accepted" : "refused");
            return ever == now;
        };
        std::map<QString, size_t> taken;
        for (const char* name : before) {
            CHECK(same({name}));
            for (const auto& a : values) {
                CHECK(same({name, a}));
                for (const auto& b : values) {
                    CHECK(same({name, a, b}));
                    for (const auto& c : likely) CHECK(same({name, a, b, c}));
                }
            }
        }
        std::mt19937 luck(1);
        for (int i = 0; i < 1000000; ++i) {
            QJsonArray args{before[luck() % std::size(before)]};
            for (size_t n = 3 + luck() % 4; n; --n) args.append(luck() % 4 ? likely[int(luck() % size_t(likely.size()))] : values[int(luck() % size_t(values.size()))]);
            CHECK(same(args));
            if (accepted(args)) ++taken[args[0].toString()];
        }
        for (const char* name : {"stride", "move", "impulse", "level-pixels", "export-ply", "target"}) CHECK(taken[name] > 10);
        CHECK(yes > 1000 && no > 1000);
        CHECK(!refusal({}).isEmpty() && !refusal({1}).isEmpty() && !refusal({"open"}).isEmpty());
    }

    // Addresses are checked like any other value, and the answer says what is wrong.
    {
        const QString valley = "1@43.6907387,-10.0435876,500.06,7.59,-5.67";
        for (const QString& good : {valley, QString("43.7,-10.04,500"), QString("1@-90,360,1e6"), QString(" +1, 2 ,3;time=5")}) CHECK(refusal({"goto", good}).isEmpty());
        CHECK(typedAs(("goto " + valley).toUtf8(), {"goto", valley}) && typedAs("goto '43.7, -10.04, 500'", {"goto", "43.7, -10.04, 500"}));
        CHECK(refusedWith("goto 43.7,-10.04", "needs latitude, longitude and height") && refusedWith("goto 91,0,0", "Latitude goes from -90 to 90"));
        CHECK(refusedWith("goto 0,0,x", "\"x\" is not a number") && refusedWith("goto 0,0,0,0,91", "Pitch goes from") && refusedWith("goto 1@1,2,3;!time=5", "time"));
        CHECK(refusedWith("goto", "goto needs more: goto ADDRESS") && refusedWith("goto \"\"", "is not a number") && refusedWith("goto 1 2 3", "no more than 2 values"));
        CHECK(!refusal({"goto", 5}).isEmpty() && !refusal({"goto", QJsonValue()}).isEmpty() && !refusal({"goto", QJsonArray{43.7, -10, 500}}).isEmpty());
        Here h;
        CHECK(refusal({"goto", "1-map-ice@12,24,-5500", "surface"}).isEmpty());
        CHECK(noEffect({"goto", valley}, h) == "goto works only on a planet.");
    }

    // Things to drop have names, or follow each other.
    for (const char* thing : {"ball", "box", "teapot", "lamp", "nothing"}) CHECK(refusal({"drop", thing}).isEmpty());
    for (const char* thing : {"ball", "box", "teapot", "lamp"}) CHECK(refusal({"toss", thing}).isEmpty());
    CHECK(typedAs("pose 1e9 2 3 0 0 -1 0 1 0 30", {"pose", 1e9, 2, 3, 0, 0, -1, 0, 1, 0, 30}));
    CHECK(refusedWith("pose 0 1 2 0 0 -1 0 1 0 30 -1", "SECONDS must be"));
    CHECK(typedAs("drop", {"drop"}) && typedAs("drop box", {"drop", "box"}) && typedAs("throw", {"throw"}));
    CHECK(refusedWith("drop moon", "ball, box, teapot, lamp or nothing") && refusedWith("toss nothing", "ball, box, teapot or lamp") && typedAs("toss", {"toss"}) && refusedWith("drop ball box", "no more than 1 value") && refusedWith("throw ball", "takes no values"));
    CHECK(noEffect({"drop"}, {}) == "drop works only on a land." && noEffect({"throw"}, {}) == "throw works only on a land." && noEffect({"bodies"}, {}) == "bodies works only on a land.");

    // Only Developer controls could set the lens before.
    for (const QJsonArray& good : {QJsonArray{"lens", 35, 6, .05}, {"lens", 5, .001, 0}, {"lens", 500, 1e6, 100}}) CHECK(refusal(good).isEmpty());
    for (const QJsonArray& bad : {QJsonArray{"lens"}, {"lens", 35, 6}, {"lens", 35, 6, 0, 0}, {"lens", 4.9, 6, 0}, {"lens", 35, 0, 0}, {"lens", 35, 6, -1}, {"lens", 35, 6, true}, {"lens", "35", 6, 0}}) CHECK(!refusal(bad).isEmpty());

    // The table itself.
    {
        std::set<QString> names;
        for (const auto& c : table()) {
            CHECK(names.insert(c.name).second && *c.label && QString(c.help).endsWith('.'));
            CHECK(c.example || !c.keys.empty()); // otherwise nobody can use it
            if (!c.example) continue;
            const auto [args, error] = parse(c.example);
            CHECK(error.isEmpty() && args[0] == c.name);
            for (const auto& k : c.keys) {
                CHECK(k.held || !QKeySequence(k.key).isEmpty());
                // What a key sends would also be accepted when typed.
                if (k.held) continue;
                QJsonArray now;
                for (const auto& a : c.arguments) now.append(a.type == Type::Switch ? QJsonValue(true) : a.type == Type::Word ? QJsonValue("x") : QJsonValue(a.most));
                const auto sent = pressArguments({&c, &k}, now);
                CHECK(refusal(sent).isEmpty());
            }
        }
        // In any scene a key means one thing.
        for (int bits = 0; bits < 1 << 14; ++bits) {
            const auto on = [&](int i) { return bool(bits >> i & 1); };
            Here h;
            h.editor = on(0), h.walking = on(1), h.viewpoints = on(2), h.land = on(3), h.landscape = on(4), h.levels = on(5), h.room = on(6), h.physics = on(7), h.tracks = on(8), h.lampMemory = on(9);
            h.capture = on(10), h.surface = on(11), h.addedCaustics = on(12), h.planet = on(13);
            if ((h.room && h.capture) || (h.surface && !h.capture)) continue; // there is no such scene
            std::map<QString, int> uses;
            const auto finds = [&](const Command& c, const Key& k, QKeyCombination key) { const auto p = pressedInView(key, h); return p.command == &c && p.key == &k; };
            for (const auto& c : table())
                for (const auto& k : c.keys)
                    if (!k.held && (!c.where || c.where->here(h)) && (!k.where || k.where->here(h))) {
                        CHECK(++uses[QKeySequence(k.key).toString()] == 1);
                        // The window finds each key without Ctrl and Alt, and on
                        // foot also while Shift is held to run. Others go elsewhere.
                        const auto key = QKeySequence(k.key)[0];
                        const bool own = !(key.keyboardModifiers() & ~Qt::ShiftModifier) && c.example;
                        CHECK(finds(c, k, key) == own);
                        const QKeyCombination running(key.keyboardModifiers() | Qt::ShiftModifier, key.key());
                        const bool taken = key != running && pressed(QKeySequence(running), h);
                        if (own && !taken) CHECK(finds(c, k, running) == (key == running || h.walking));
                    }
        }
    }

    // Keys do what they did.
    {
        const Here plain;
        Here walking, room, park, bench, dispenser, land, ball;
        ball.land = ball.landscape = ball.planet = true;
        CHECK(press("F3", ball) == QJsonArray{"copy-address"} && press("F3", plain).isEmpty() && press("F3", land).isEmpty());
        CHECK(press("B", ball) == QJsonArray{"toss"} && press("Shift+B", ball) == QJsonArray({"toss", "lamp"}) && press("T", ball) == QJsonArray{"throw"} && press("B", plain).isEmpty() && press("T", dispenser).isEmpty());
        // The keys of viewpoints follow the same rule.
        Here flying = ball;
        flying.walking = true;
        CHECK(meansPlain(Qt::Key_K, Qt::Key_K, ball) && !meansPlain(Qt::SHIFT | Qt::Key_K, Qt::Key_K, ball) && meansPlain(Qt::SHIFT | Qt::Key_K, Qt::Key_K, flying));
        CHECK(!meansPlain(Qt::SHIFT | Qt::Key_B, Qt::Key_B, flying) && !meansPlain(Qt::CTRL | Qt::Key_K, Qt::Key_K, flying) && !meansPlain(Qt::Key_L, Qt::Key_K, flying));
        const auto inView = [](QKeyCombination key, const Here& here) {
            const auto p = pressedInView(key, here);
            return p ? pressArguments(p, {}) : QJsonArray();
        };
        CHECK(inView(Qt::Key_B, ball) == QJsonArray{"toss"} && inView(Qt::SHIFT | Qt::Key_B, ball) == QJsonArray({"toss", "lamp"}));
        CHECK(inView(Qt::CTRL | Qt::Key_R, ball).isEmpty() && inView(Qt::CTRL | Qt::SHIFT | Qt::Key_B, ball).isEmpty() && inView(Qt::Key_Escape, plain).isEmpty());
        walking.walking = true, room.room = true, dispenser.physics = true, land.landscape = true;
        park.capture = park.physics = true, bench = park, bench.surface = bench.addedCaustics = true;
        CHECK((press("F7", plain, {false}) == QJsonArray{"walk", true}) && (press("F7", walking, {true}) == QJsonArray{"walk", false}));
        CHECK(press("Esc", walking, {true}).isEmpty() && press("Esc", plain) == QJsonArray{"quit"});
        CHECK((press("[", land, {0, true}) == QJsonArray{"exposure", -.5, true}) && (press("]", land, {15.8, false}) == QJsonArray{"exposure", 16, false}));
        CHECK((press("F10", land, {1.5, true}) == QJsonArray{"exposure", 1.5, false}) && press("F10", plain).isEmpty());
        CHECK((press("G", plain, {false}) == QJsonArray{"field-coverage", true}) && (press("G", bench, {true}) == QJsonArray{"splat-geometry", false}));
        CHECK(press("G", dispenser).isEmpty() && press("C", dispenser).isEmpty() && press("Space", dispenser).isEmpty() && press("R", dispenser).isEmpty());
        CHECK(press("C", plain) == QJsonArray{"clear-field"} && press("R", park) == QJsonArray{"restart"} && press("Space", park) == QJsonArray{"pause"});
        CHECK((press("V", bench, {false}) == QJsonArray{"splat-caustics", true}) && press("V", park).isEmpty() && (press("V", room, {false}) == QJsonArray{"room-caustics", true}));
        CHECK((press("Home", room) == QJsonArray{"viewpoint", "home"}) && press("Home", plain).isEmpty());
        CHECK(press("F8", dispenser, {}).isEmpty()); // nobody knows yet whether it is on
        for (const char* key : {"F4", "F5", "F6", "F8", "F9"}) {
            Here lamps;
            lamps.lampMemory = true;
            CHECK(press(key, lamps, {true})[1] == false);
        }
        CHECK(shortcuts("command-line").contains(QKeySequence(Qt::CTRL | Qt::Key_Return)) && shortcuts("command-line").contains(QKeySequence(Qt::CTRL | Qt::Key_Enter)));
        CHECK(title("walk") == "Walk through the scene (F7)" && title("exposure", 1) == "Automatic exposure (F10)" && title("exposure", 0) == "Exposure in stops");
        CHECK(tooltip("exposure", 0).endsWith(" Keys [ and ]."));
    }

    CHECK((press("F2", {}, {false}) == QJsonArray{"stats", true}) && (press("F2", {}, {true}) == QJsonArray{"stats", false}));
    CHECK(typedAs("stats", {"stats"}) && typedAs("stats off", {"stats", false}) && refusedWith("stats maybe", "on or off"));

    CHECK(typedAs("optics clear on", {"optics","clear",true}) && typedAs("optics eye off", {"optics","eye",false}) &&
          typedAs("optics lens off", {"optics","lens",false}));
    CHECK(refusedWith("optics fog off","Choose clear, eye, lens") && refusedWith("optics eye","needs more") &&
          refusedWith("optics eye wet","on or off") && !refusal({"optics","lens","off"}).isEmpty());
    CHECK(complete("optics le").first == "optics lens");
    const auto clear = DisplayOptics{}.report(true);
    CHECK(clear["profile"] == "clear" && clear["wetLens"] == false && clear["supported"] == true);
    const DisplayOptics wet{2,true};
    const auto fallback = wet.report(false);
    CHECK(fallback["requestedProfile"] == "lens" && fallback["requestedWetLens"] == true &&
          fallback["profile"] == "clear" && fallback["wetLens"] == false && fallback["supported"] == false);
    CHECK(wet.report(true)["profile"] == "lens" && wet.report(true)["wetLens"] == true);

    {
        float flow[2][4]{};
        WetLens lens;
        lens.advance(.1f,0,100,flow);
        CHECK(flow[0][3] == 0 && flow[1][3] == 0);
        auto second = [&](float speed, int frames = 60) {
            lens = {};
            for (int i = 0; i < frames; ++i) lens.advance(1.f/frames,1,speed,flow);
            return 9.f/flow[0][2]; // radial scale applied by smooth.comp
        };
        CHECK(second(0) == 1 && std::abs(flow[0][1]-.035f) < .0001f);
        CHECK(flow[1][1] > 0 && flow[1][1] < flow[0][1]);
        CHECK(lens.runoff == 0 && lens.travel == 0);
        const float walk = second(1);
        CHECK(walk > 1 && walk < 1.02f && flow[0][1] > 0 && flow[0][1] < .035f);
        const float brisk = second(10);
        CHECK(brisk > 1.1f && flow[0][1] == 0 && flow[1][1] == 0);
        const float fast = second(100);
        CHECK(fast > brisk && flow[0][0] == 1 && flow[0][1] == 0);
        const float release = lens.runoff, travel = lens.travel;
        CHECK(release > .6f && release < .8f && travel > 0);
        CHECK(std::abs(second(100,20)-fast) < .0001f);
        CHECK(std::abs(lens.runoff-release)<.0001f && std::abs(lens.travel-travel)<.0001f);
        for (int i=0;i<300;++i) lens.advance(.1f,1,100,flow);
        CHECK(lens.travel >= 0 && lens.travel < 16 && lens.runoff > .99f);
        for (int i=0;i<40;++i) lens.advance(.1f,0,100,flow);
        CHECK(lens.wetness == 0 && lens.travel == 0 && lens.runoff == 0);
        second(100);
        // Continuous radial motion through the old spread limit, with
        // staggered renewals so both sheets never vanish at the same time.
        for (int i = 0; i < 600; ++i) {
            const float before = flow[0][2];
            lens.advance(1.f/60,1,100,flow);
            CHECK(flow[0][2] < before || flow[0][3] < .1f);
            CHECK(flow[0][2] >= 9.f/1.84f && flow[0][2] <= 9.f);
            CHECK(flow[0][3] > .9f || flow[1][3] > .9f);
        }
        second(0);
        const float centre = flow[0][1]*flow[0][2];
        lens.advance(.1f,1,100,flow);
        CHECK(std::abs(flow[0][1]*flow[0][2]-centre) < .0001f);
    }

    CHECK(typedAs("windscreen on", {"windscreen",true}) && typedAs("windscreen off", {"windscreen",false}));
    CHECK(refusedWith("windscreen","needs more") && refusedWith("windscreen maybe","on or off") &&
          !refusal({"windscreen","on"}).isEmpty());
    CHECK(WindscreenSample{}.report()["enabled"] == false);
    WindscreenSample sound{true,false,.5f,8.f};
    const auto silent = sound.report();
    CHECK(silent["requested"] == true && silent["enabled"] == false && silent["supported"] == false);
    sound.supported = true;
    const auto active = sound.report();
    CHECK(active["enabled"] == true && active["liquidContact"] == .5 && active["airSpeedMps"] == 8);
    sound.requested = false;
    CHECK(sound.report()["enabled"] == false);

    CHECK(typedAs("resolution", {"resolution"}) && typedAs("resolution 1280", {"resolution",1280}) &&
          typedAs("resolution 1280 800", {"resolution",1280,800}));
    CHECK(!refusal({"resolution",0}).isEmpty() && !refusal({"resolution",1280,-1}).isEmpty() &&
          !refusal({"resolution",1280.5}).isEmpty() && !refusal({"resolution",8193}).isEmpty() &&
          !refusal({"resolution",1280,800,.5}).isEmpty() && !refusal({"resolution",1280,800,9}).isEmpty());
    CHECK(view_resolution::requested({1600,1000},{"resolution",1280}) == QSize(1280,800));
    CHECK(view_resolution::requested({1600,1000},{"resolution",1281,801}) == QSize(1281,801));
    CHECK(!view_resolution::supported(view_resolution::requested({100,200},{"resolution",8192}),16384));
    CHECK(!view_resolution::supported({4096,2160},2048));
    CHECK(typedAs("resolution 1280 1024 1.5", {"resolution",1280,1024,1.5}) &&
          typedAs("resolution 1280 1024 2x", {"resolution",1280,1024,2}));
    CHECK(view_resolution::requested({1600,900},{"resolution",1280,1024,2}) == QSize(1280,1024));
    CHECK(view_resolution::renderSize({1920,1536},1.5) == QSize(1280,1024));
    CHECK(view_resolution::renderSize({1,1},2) == QSize(1,1));
    const auto aligned = view_resolution::choices({1600,1000});
    CHECK(aligned.contains(QJsonArray({1280,800})));
    for (const auto option : aligned)
        CHECK(option.toArray()[0].toInt()%16==0 && option.toArray()[1].toInt()%16==0);
    CHECK(typedAs("pointer-ease", {"pointer-ease"}) && typedAs("pointer-ease 0", {"pointer-ease",0}) &&
          typedAs("pointer-ease 20", {"pointer-ease",20}));
    CHECK(refusedWith("pointer-ease -1","whole number") && refusedWith("pointer-ease 21","whole number") &&
          refusedWith("pointer-ease 2.5","whole number") && !refusal({"pointer-ease",true}).isEmpty());

    // Typed lines.
    CHECK(typedAs("exposure -1", {"exposure", -1}) && typedAs("  exposure +1.5   off ", {"exposure", 1.5, false}));
    CHECK(typedAs("walk on", {"walk", true}) && typedAs("walk FALSE", {"walk", false}) && typedAs("fly", {"fly"}));
    CHECK(typedAs("save-image view.png", {"save-image", "view.png"}) && typedAs("save-image \"my view.png\"", {"save-image", "my view.png"}));
    CHECK(typedAs("save-image 'a \"b\".png'", {"save-image", "a \"b\".png"}) && typedAs("splat-count 3e6", {"splat-count", 3000000}));
    CHECK(typedAs("call 7", {"call", "7"}) && typedAs("set radius 1.2", {"set", "radius", 1.2}));
    CHECK(parse("").args.isEmpty() && parse("  ").error.isEmpty());
    CHECK(typedAs("exposure", {"exposure"}) && typedAs("exposure eye", {"exposure", "eye"}) && typedAs("exposure camera -1", {"exposure", "camera", -1}) && typedAs("exposure fixed 1.5", {"exposure", "fixed", 1.5}));
    CHECK(refusedWith("exposure camera 17", "STOPS must be a number from -10 to 16.") && refusedWith("exposure eye 1 on", "no more than the stops") && !refusal({"exposure", "spot"}).isEmpty() && !refusal({"exposure", "eye", "1"}).isEmpty());
    CHECK(refusedWith("exposure 17", "STOPS must be a number from -10 to 16."));
    CHECK(refusedWith("exposure bright", "STOPS must be") && refusedWith("exposure nan", "STOPS must be") && refusedWith("exposure 0 1", "ADAPTS must be on or off"));
    CHECK(refusedWith("walk", "walk needs more: walk on/off") && refusedWith("walk maybe", "The value must be on or off.") && refusedWith("walk on off", "no more than 1 value") && refusedWith("fly high", "takes no values"));
    CHECK(refusedWith("save-image view.jpg", "ends in .png") && refusedWith("export-ply a.ply 24", "FRAMES") && refusedWith("save-image \"a.png", "quote"));
    CHECK(refusedWith("splat-count 1000.5", "a whole number from 1000 to 4000000") && refusedWith("splat-size 0", "from 0.05 to 1"));
    CHECK(refusedWith("expsure 1", "Did you mean exposure?") && refusedWith("wlak on", "Did you mean walk?") && refusedWith("zzzzzz", "help lists them"));
    CHECK(refusedWith("save", "Ctrl+S"));

    // Tab
    CHECK(complete("exp").first == "expo" && complete("exp").second.empty() && complete("expo").second == (std::vector<std::string>{"exposure", "export-ply"}));
    CHECK(complete("expos").first == "exposure " && complete("spl").first == "splat-" && complete("spl").second.empty());
    CHECK(complete("help expos").first == "help exposure" && complete("hel").first == "help " && complete("walk o").first == "walk o" && complete("zz").first == "zz");

    // of the names of scenes, from their start or else from any part
    CHECK(complete("scen").first == "scene" && complete("scene").second == (std::vector<std::string>{"scene", "scene-view"}));
    CHECK(typedAs("scene-view 'orbital view.scene' YmE", {"scene-view","orbital view.scene","YmE"}));
    CHECK(complete("scene pendant-").first == "scene pendant-tour" && complete("scene pendant-").second.empty());
    CHECK(complete("scene pendant").first == "scene pendant" && complete("scene pendant").second == (std::vector<std::string>{"pendant", "pendant-tour"}));
    CHECK(complete("scene meadow").first == "scene cornell-meadow" && complete("scene zzz").first == "scene zzz" && complete("scene pendant x").first == "scene pendant x");
    CHECK(complete("scene -drop").first == "scene -drop" && complete("scene -drop").second == (std::vector<std::string>{"dragon-drop", "gem-drop"}));
    CHECK(complete("scene ").second.size() > 40 && complete("help scen").first == "help scene");
    CHECK(typedAs("scene", {"scene"}) && typedAs("scene lake", {"scene", "lake"}) && refusedWith("scene \"\"", "NAME must be a name") && refusedWith("scene a b", "no more than 1 value"));

    // Why something had no effect
    {
        Here h;
        CHECK(noEffect({"exposure", 1}, h) == "exposure works only in a landscape." && noEffect({"viewpoint", "wide"}, h).contains("nothing named wide"));
        CHECK(noEffect({"save-image", "/no/a.png"}, h) == "Could not write /no/a.png.");
        h.exporting = true;
        CHECK(noEffect({"walk", true}, h).contains("cancel-export"));
    }

    // Help
    {
        std::vector<QString> asked;
        const auto run = [&](const QString& line) { return asked.push_back(line), line == "bad" ? QString("No.") : QString(); };
        CHECK(help("help", 200).split('\n').size() < 16); // a line for each group
        CHECK(help("help", 80).startsWith("scene lists the scenes") && help("help scene", 80).startsWith("scene [NAME]\n") && help("help open", 80).contains("scene NAME opens one"));
        CHECK(answer("  ", 80, run).isEmpty() && answer("help", 80, run).contains("exposure") && asked.empty());
        CHECK(answer("help exposure", 80, run).contains("STOPS is a number from -10 to 16.") && answer("help exposre", 80, run).contains("Did you mean exposure?"));
        CHECK(answer("help exposure", 80, run).contains("Key F10: automatic exposure.\n") && asked.empty());
        CHECK(answer(" fly ", 80, run).isEmpty() && asked.back() == "fly" && answer("bad", 80, run) == "No.\n");
        // What the help says about values is what the checks do.
        const auto exports = help("help export-ply", 300);
        CHECK(exports.contains("export-ply FILE [VIEWS FRAMES]\n") && exports.contains("VIEWS and FRAMES may be left out, but only together.") && !exports.contains(", and may be left out"));
        CHECK(!refusal({"export-ply", "a.ply", 24}).isEmpty() && refusal({"export-ply", "a.ply", 24, 64}).isEmpty() && refusal({"export-ply", "a.ply"}).isEmpty());
        CHECK(help("help seek-tracks", 300).contains("SECONDS is a number from 0 to less than 1000000000.") && !refusal({"seek-tracks", 1e9}).isEmpty());
        CHECK(help("help level-pixels", 300).contains("[MARGIN] [SHARP] [EDGE]") && help("help turn", 300).contains("from -360 to 360."));
        const auto all = everything(80);
        for (const auto& c : table()) {
            CHECK(all.contains(c.example ? usage(c) : QString(c.label)));
            for (const auto& k : c.keys) CHECK(all.contains(QString("Key %1:").arg(k.key)));
        }
        for (int width : {40, 80, 100})
            for (const auto& text : {everything(width), help("help", width), help("help exposure", width)})
                for (const auto& line : text.split('\n')) CHECK(line.size() <= width || !line.trimmed().contains(' ') || line.startsWith("  export-ply") || line.startsWith("  level-pixels") || line.startsWith("  stride") || line == "  " + usage(get("pose")) || line == "  " + usage(get("epoch-sun")) || line == "  " + usage(get("epoch-lights")) || line == "  " + usage(get("epoch-focus")));
    }

    // The block of keys
    {
        Here h;
        h.physics = true, h.own = {{"Space", "call batch"}, {"C", "clear"}};
        size_t most = 0;
        for (int width : {1, 20, 40, 80, 120, 200})
            for (int height = 0; height < 30; ++height)
                for (bool color : {false, true}) {
                    const auto lines = keyBlock(h, width, height, color);
                    CHECK(int(lines.size()) <= height);
                    for (const auto& l : lines) CHECK(color || l.size() <= size_t(width));
                    most = std::max(most, lines.size());
                }
        const auto text = [](const Here& h, int height) {
            std::string all;
            for (const auto& l : keyBlock(h, 80, height, false)) all += l + "\n";
            return all;
        };
        CHECK(text(h, 30).find("Space call batch") != std::string::npos && text(h, 30).find("clear field") == std::string::npos);
        CHECK(text(h, 30).find("Esc quit") != std::string::npos && text(h, 3).find("Esc quit") == std::string::npos && !text(h, 3).empty());
        h.own.push_back({"H", QString::fromUtf8("h\u00f6he \u5c71\n.")});
        CHECK(text(h, 30).find("H h?he ??.") != std::string::npos);
        for (const char c : text(h, 30)) CHECK(c == '\n' || (c >= ' ' && c <= '~'));
        h.walking = true;
        CHECK(text(h, 30).rfind("walking  Esc free pointer", 0) == 0 && text(h, 30).find("W A S D or arrows walk") != std::string::npos && text(h, 30).find("Esc free pointer") != std::string::npos && text(h, 30).find("Esc quit") == std::string::npos);
        CHECK(keyLine({}).contains("F4 shared shadows, ") && keyLine({}).count('\n') == 2);
    }

    // A scene by name
    {
        const QDir root(QStringLiteral(RAY_SCENE_DIR));
        const auto pendant = root.absoluteFilePath("physics/pendant.scene");
        for (const char* name : {"pendant", "pendant.scene", "physics/pendant", "physics/pendant.scene", "Pendant"}) CHECK(findScene(name, root).file == pendant);
        CHECK(findScene(pendant, root).file == pendant);
        const auto wrong = findScene("pendnat", root), none = findScene("qqqqqqqqqq", root);
        CHECK(wrong.file.isEmpty() && wrong.problem.contains("Did you mean pendant") && none.file.isEmpty() && none.problem.contains("cornell"));
        // A whole name wins over a part, and a part does when it fits one scene.
        CHECK(findScene("qqqqqqqqqq", root, "See there.").problem.endsWith(". See there."));
        CHECK(findScene("gumbal", root).problem.startsWith("gumbal could be gumballs or gumballs-outdoors.") && findScene("gumballs", root).file == root.absoluteFilePath("physics/gumballs.scene"));
        CHECK(findScene("Meadow", root).file == root.absoluteFilePath("planet/cornell-meadow.scene") && findScene("", root).file.isEmpty());
        CHECK(findScene("teapot-patches", root).file.isEmpty()); // only data
        const auto list = sceneList(root, pendant, 80);
        CHECK(list.contains("\nplanet\n") && list.contains("\n* pendant                  A slow swing for inspecting") && list.count("\n* ") == 1 && !list.contains("Open: ") && !list.contains("teapot-patches"));
        for (const auto& line : list.split('\n')) CHECK(line.size() <= 80 && !line.endsWith(' '));
        CHECK(list.contains("\n  collision\n")); // its file begins without a comment
        CHECK(sceneList(root, "/elsewhere/mine.scene", 80).endsWith("\nOpen: /elsewhere/mine.scene\n"));
        QTemporaryDir folder;
        for (const char* name : {"a", "b"}) CHECK(QDir(folder.path()).mkdir(name));
        for (const char* name : {"a/same", "b/same", "a/sameness", "a/other"}) {
            QFile file(folder.filePath(QString(name) + ".scene"));
            CHECK(file.open(QIODevice::WriteOnly) && file.write("; It.\n") > 0);
        }
        const QDir twice(folder.path());
        CHECK(sceneNames(twice) == (QStringList{"other", "a/same", "b/same", "sameness"}));
        CHECK(findScene("same", twice).problem.contains("Use one of a/same.scene, b/same.scene") && findScene("b/same", twice).file.endsWith("b/same.scene"));
        CHECK(findScene("sam", twice).problem.startsWith("sam could be a/same or b/same or sameness."));
    }

    CHECK(argc > 1);
    return document(argv[1], false);
}
