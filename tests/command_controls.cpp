// Developer controls, menus and the command line of the editor take their words,
// keys and checks from the table of commands. Needs no display.
#include "../src/apps/ray/scene_session.h"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QSlider>
#include <QStatusBar>
#include <QThread>
#include <cstdio>

#define CHECK(expr)                                                              \
    do {                                                                         \
        if (!(expr)) return fprintf(stderr, "Failed at line %d: %s\n", __LINE__, #expr), 1; \
    } while (0)

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    SceneSession session(false, false);
    QJsonArray last;
    bool willing = true;
    commands::Here here;
    QString reason;
    session.createWindow = [&](std::unique_ptr<SceneSession::Scene>) {
        session.dispatch = [&](const QJsonArray& args) { return last = args, session.reason = reason, willing; };
        session.here = [&] { return here; };
        session.ready();
        return std::make_unique<QWidget>();
    };
    CHECK(session.run("walk on").contains("not ready"));
    CHECK(session.open("scenes/optics/lens-study.scene"));
    session.show();
    app.processEvents();

    // Each switch has the words and the key of its command, and sends it.
    for (const char* name : {"antialias", "shadow-cache", "light-memory", "show-splats", "walk"}) {
        auto* box = session.findChild<QCheckBox*>(name);
        CHECK(box && box->text() == commands::title(name) && box->toolTip() == commands::tooltip(name));
        box->click();
        CHECK(last[0] == name && last[1] == box->isChecked() && commands::refusal(last).isEmpty());
    }
    CHECK(session.findChild<QCheckBox*>("walk")->text() == "Walk through the scene (F7)");
    CHECK(session.findChild<QComboBox*>("splat-count")->toolTip() == commands::tooltip("splat-count"));
    CHECK(session.findChild<QSlider*>("splat-size")->toolTip() == commands::tooltip("splat-size"));

    // Every key in a menu is in the table, where it means this entry. Editing
    // text has the keys that it has everywhere.
    const QStringList text{"Undo", "Redo", "Cut", "Copy", "Paste", "Select all"};
    here.editor = true;
    int keys = 0;
    for (auto* group : session.menuBar()->actions())
        for (auto* action : group->menu()->actions())
            for (const auto& key : action->shortcuts()) {
                if (text.contains(action->text())) continue;
                const auto press = commands::pressed(key, here);
                CHECK(press);
                auto name = action->text().remove('&').remove(QString::fromUtf8("…"));
                if (name != press.command->label) return fprintf(stderr, "%s is %s in the menu and %s in the table\n", qPrintable(key.toString()), qPrintable(name), press.command->label), 1;
                ++keys;
            }
    CHECK(keys >= 20);

    // A typed line runs the same way, and says why it did nothing.
    CHECK(session.run("exposure -1").isEmpty() && (last == QJsonArray{"exposure", -1}));
    last = {};
    CHECK(session.run("exposure 11").contains("-10 to 10") && session.run("expsure 1").contains("exposure") && last.isEmpty());
    CHECK(session.run("set nothing 1").contains("radius") && session.run("set radius 1.25").isEmpty());
    CHECK(session.run("").contains("starts with its name"));
    willing = false;
    CHECK(session.run("exposure 1").contains("only in a landscape"));
    reason = "Too far."; // the viewer knows better
    CHECK(session.run("goto 1@1,2,3") == "Too far.");
    reason.clear();
    CHECK(session.run("goto 1@1,2,3") == "goto works only on a planet.");
    willing = true;

    // So does the command line of the editor.
    auto* line = session.findChild<QLineEdit*>("commandLine");
    auto* list = session.findChild<QListWidget*>("commandMatches");
    const auto press = [&](int key) {
        QKeyEvent event(QEvent::KeyPress, key, Qt::NoModifier);
        QApplication::sendEvent(line, &event);
    };
    session.activateWindow();
    for (int i = 0; i < 500 && !session.isActiveWindow(); ++i) app.processEvents(QEventLoop::AllEvents, 10), QThread::msleep(10);
    session.findChild<QAction*>("commandPalette")->trigger();
    app.processEvents();
    CHECK(line->hasFocus());
    line->setText("splat-si");
    CHECK(list->count() == 1 && list->item(0)->text().startsWith("splat-size"));
    press(Qt::Key_Tab);
    CHECK(line->text() == "splat-size");
    last = {};
    press(Qt::Key_Return); // what lacks a value waits for it
    CHECK(line->text() == "splat-size " && last.isEmpty() && list->isVisible() && list->item(0)->text().contains("needs more"));
    line->setText("splat-size 7");
    CHECK(list->item(0)->text().contains("from 0.05 to 1"));
    press(Qt::Key_Return);
    CHECK(line->text() == "splat-size 7" && last.isEmpty());
    line->setText("splat-size 0.5");
    press(Qt::Key_Return);
    CHECK((last == QJsonArray{"splat-size", .5}) && !list->isVisible());
    willing = false;
    session.findChild<QAction*>("commandPalette")->trigger();
    line->setText("fly");
    press(Qt::Key_Return);
    CHECK(session.statusBar()->currentMessage().contains("only while walking on a land"));
    return 0;
}
