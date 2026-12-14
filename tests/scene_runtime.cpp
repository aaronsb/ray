#include "../src/apps/ray/frame_policy.h"
#include "../src/apps/ray/scene_session.h"
#include <QApplication>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QTemporaryDir>
#include <QSplitter>
#include <QMessageBox>
#include <QTimer>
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
    QPointer<QWidget> viewer;
    session.createWindow = [&](std::unique_ptr<SceneSession::Scene> scene) {
        loads++;
        if (scene->variables.count("radius"))
            radius = scene->variables.at("radius").value;
        session.dispatch = [&](const QJsonArray& args) {
            last = args;
            return true;
        };
        session.ready();
        auto widget = std::make_unique<QWidget>();
        viewer = widget.get();
        return widget;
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
    QTemporaryDir temp;
    CHECK(temp.isValid());
    const auto file = temp.filePath("test.scene");
    QFile source(file);
    CHECK(source.open(QIODevice::WriteOnly));
    source.write("(var radius 1 0.1 4)\n");
    source.close();
    CHECK(session.open(file));
    session.show();
    app.processEvents();
    auto* editor = session.findChild<QPlainTextEdit*>("sceneEditor");
    auto* run = session.findChild<QPushButton*>("preview");
    auto* split = session.findChild<QSplitter*>();
    CHECK(split && split->count() == 2 && run && editor && viewer->isVisible());
    CHECK(!editor->document()->isModified());
    auto* original = viewer.data();
    editor->moveCursor(QTextCursor::End);
    editor->insertPlainText("(unfinished");
    run->click();
    CHECK(viewer == original && editor->document()->isModified());
    CHECK(session.findChild<QLabel*>("diagnostics")->isVisible());
    editor->undo();
    editor->selectAll();
    editor->insertPlainText("(var radius 2 0.1 4)\n");
    run->click();
    CHECK(radius == 2 && viewer != original);
    CHECK(editor->document()->isModified());
    CHECK(source.open(QIODevice::ReadOnly));
    CHECK(source.readAll().contains("radius 1"));
    source.close();
    CHECK(session.save() && !editor->document()->isModified());
    CHECK(source.open(QIODevice::ReadOnly));
    CHECK(source.readAll().contains("radius 2"));
    source.close();
    editor->insertPlainText("; draft");
    QTimer::singleShot(0, [] {
        if (auto* dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))
            dialog->button(QMessageBox::Cancel)->click();
    });
    CHECK(!session.open("scenes/lens-study.scene"));
    CHECK(session.path == file && editor->toPlainText().contains("draft"));
    editor->undo();
    CHECK(session.open("scenes/lens-study.scene"));
    CHECK(session.findChild<QPlainTextEdit*>("sceneEditor") == editor);
    CHECK(session.findChild<QSplitter*>() == split);
    CHECK(editor->toPlainText().contains("material lens"));
    SceneSession direct(false, false, true);
    direct.createWindow = [](auto) { return std::make_unique<QObject>(); };
    CHECK(direct.open(file) && !direct.findChild<QPlainTextEdit*>());
    return 0;
}
