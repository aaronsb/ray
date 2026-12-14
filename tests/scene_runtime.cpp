#include "../src/apps/ray/frame_policy.h"
#include "../src/apps/ray/scene_session.h"
#include <QApplication>
#include <QKeyEvent>
#include <QTreeWidget>
#include <cstdio>

#define CHECK(expr)                                                                                          \
    do {                                                                                                     \
        if (!(expr)) {                                                                                       \
            fprintf(stderr, "Failed at line %d: %s\n", __LINE__, #expr);                                     \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (0)

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    FramePolicy frames;
    frames.motion(10);
    CHECK(frames.begin(10, true, 0));
    CHECK(frames.immediate && frames.dimension(800) == 600);
    for (int i = 0; i < 4; i++)
        frames.begin(20 + i, true, 25);
    CHECK(frames.dimension(800) == 400);
    CHECK(frames.begin(260, false, 12));
    CHECK(!frames.immediate && frames.dimension(801) == 801);
    CHECK(frames.refine(5259, 10) && !frames.refine(5260, 100));
    frames.budgetMs = 0;
    CHECK(frames.refine(90000, 1000));
    frames.mode = RenderMode::Immediate;
    CHECK(frames.begin(90001, false, 0));
    CHECK(frames.refine(90002, 15) && !frames.refine(90003, 16));

    for (auto src :
         {"(on start (call missing))", "(action cycle (call cycle))", "(emitter bad (bodies undefined))",
          "(var x 10 0 1)", "(physics (gravity 0 $missing 0))", "(view close) (sun (azimuth 0))"}) {
        parametric::SceneData data;
        CHECK(!parametric::SceneLoader::loadString(src, data));
    }

    SceneSession session(true, false);
    int loads = 0;
    double radius = 0;
    QJsonArray last;
    session.createWindow = [&](std::unique_ptr<SceneSession::Scene> scene) {
        loads++;
        if (scene->variables.count("radius"))
            radius = scene->variables.at("radius").value;
        session.dispatch = [&](const QJsonArray& args) {
            last = args;
            return true;
        };
        session.ready();
        return std::make_unique<QObject>();
    };
    CHECK(session.open("scenes/lens-study.scene"));
    CHECK(radius == 1);
    CHECK(session.command({"set", "radius", 1.25}));
    CHECK(radius == 1.25 && loads == 2);
    CHECK(!session.command({"set", "radius", 20}));
    CHECK(loads == 2 && radius == 1.25);
    CHECK(!session.command({"move", -1, 0, 0, 0}));
    CHECK(session.command({"move", 0, 1, 2, 3}));
    CHECK(last[0] == "move");
    QKeyEvent next(QEvent::KeyPress, Qt::Key_F7, Qt::NoModifier);
    QApplication::sendEvent(&app, &next);
    app.processEvents();
    CHECK(loads == 3 && session.path.endsWith("lighting.scene"));
#ifdef RAY_DISPENSER
    CHECK(session.open("scenes/gumballs.scene"));
    CHECK(session.command({"call", "batch"}));
    CHECK(last[1] == "batch");
#endif
    return 0;
}
