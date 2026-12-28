// Developer controls, menus and the command line of the editor take their words,
// keys and checks from the table of commands. Needs no display.
#include "../src/apps/ray/scene_session.h"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QKeyEvent>
#include <QJsonObject>
#include <QLineEdit>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QPushButton>
#include <QSlider>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <cstdio>
#include <unistd.h>

// Why commands from standard input were refused.
static QStringList rejected;
static void note(QtMsgType, const QMessageLogContext&, const QString& text) {
    if (text.startsWith("Rejected")) rejected.append(text);
    else fprintf(stderr, "%s\n", qPrintable(text));
}

#define CHECK(expr)                                                              \
    do {                                                                         \
        if (!(expr)) return fprintf(stderr, "Failed at line %d: %s\n", __LINE__, #expr), 1; \
    } while (0)

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    SceneSession session(false, false);
    QJsonArray last;
    bool willing = true, holdFrame = false; // the first frame, which makes a scene ready
    commands::Here here;
    QString remark;
    session.createWindow = [&](std::unique_ptr<SceneSession::Scene>) {
        session.dispatch = [&](const QJsonArray& args) { return last = args, session.remark = remark, willing; };
        session.here = [&] { return here; };
        if (!holdFrame) session.ready();
        return std::make_unique<QWidget>();
    };
    CHECK(session.run("walk on").contains("not ready"));
    CHECK(session.open("scenes/optics/lens-study.scene"));
    session.show();
    app.processEvents();

    // Each switch has the words and the key of its command, and sends it.
    for (const char* name : {"antialias", "stats", "shadow-cache", "light-memory", "show-splats", "walk"}) {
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
    CHECK(session.run("exposure 17").contains("-10 to 16") && session.run("expsure 1").contains("exposure") && last.isEmpty());
    CHECK(session.run("set nothing 1").contains("radius") && session.run("set radius 1.25").isEmpty());
    CHECK(session.run("").contains("starts with its name"));
    willing = false;
    CHECK(session.run("exposure 1").contains("only in a landscape"));
    remark = "Too far."; // the viewer knows better
    CHECK(session.run("goto 1@1,2,3") == "Too far.");
    // A key in the window says so, too. What the table knows is no news there.
    session.statusBar()->clearMessage();
    CHECK(!session.press({"goto", "1@1,2,3"}) && session.statusBar()->currentMessage() == remark);
    remark.clear();
    session.statusBar()->clearMessage();
    CHECK(!session.press({"goto", "1@1,2,3"}) && session.statusBar()->currentMessage().isEmpty());
    CHECK(session.run("goto 1@1,2,3") == "goto works only on a planet.");
    willing = true;
    remark = "Below the ground."; // which is no reason to refuse
    CHECK(session.run("goto 1@1,2,3").isEmpty() && session.statusBar()->currentMessage() == remark);
    remark.clear();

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

    // A word that begins a command can also mean a menu entry or a control.
    // Enter takes that, and what the command lacks stands below.
    willing = true;
    CHECK(session.open("scenes/physics/pendant.scene"));
    const auto lookUp = [&](const char* text) {
        session.findChild<QAction*>("commandPalette")->trigger();
        app.processEvents();
        line->setText(text);
        last = {};
        return list->count();
    };
    const auto row = [&](const char* start) {
        for (int i = 0; i < list->count(); ++i)
            if (list->item(i)->text().startsWith(start)) return i;
        return -1;
    };
    CHECK(lookUp("walk") > 1 && row("Walk through the scene") == 0 && list->item(list->count() - 1)->text().contains("walk needs more"));
    press(Qt::Key_Return);
    CHECK(last[0] == "walk" && last[1].isBool());
    CHECK(lookUp("reset l") > 1 && row("Reset lens") == 0 && list->item(list->count() - 1)->text().contains("reset takes no values"));
    // A command that is complete still comes first.
    CHECK(lookUp("walk on") && list->item(0)->text().startsWith("walk on/off"));
    press(Qt::Key_Return);
    CHECK((last == QJsonArray{"walk", true}));
    CHECK(session.open("scenes/materials/tracks.scene"));
    CHECK(lookUp("pause tr") > 1 && row("Pause / resume tracks") == 0 && list->item(list->count() - 1)->text().contains("pause takes no values"));
    press(Qt::Key_Return);
    CHECK(last == QJsonArray{"pause-tracks"});
    // The bare word is a command for physics, which this scene does not have.
    session.here = [] {
        commands::Here here;
        here.editor = here.tracks = true;
        return here;
    };
    for (const auto& [word, start, sent] : {std::tuple{"pause", "Pause / resume tracks", "pause-tracks"}, std::tuple{"restart", "Restart tracks", "restart-tracks"}}) {
        CHECK(lookUp(word) > 1 && row(start) == 0 && list->item(list->count() - 1)->text().contains("works only"));
        press(Qt::Key_Return);
        CHECK(last == QJsonArray{sent});
    }
    session.here = {};

    // Only a scene on a planet shows where the camera is and copies its address.
    willing = true;
    CHECK(!session.findChild<QLabel*>("spot") && !session.findChild<QDoubleSpinBox*>("exposure"));
    Spot place{1, 2, 3, 4};
    int asked = 0;
    session.spot = [&] { return ++asked, std::optional(place); };
    session.moved(); // which nobody shows here
    QApplication::clipboard()->setText("before");
    CHECK(session.run("copy-address") == "copy-address works only on a planet." && QApplication::clipboard()->text() == "before");
    QTemporaryDir folder;
    const auto put = [&](const char* name, const char* text) {
        QFile file(folder.filePath(name));
        return file.open(QIODevice::WriteOnly) && file.write(text) > 0;
    };
    CHECK(put("covers.mtl", "newmtl soil\nKd .1 .1 .1\n") && put("covers.obj", "mtllib covers.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\nusemtl soil\nf 1 2 3\n"));
    CHECK(put("ball.scene", "(obj-mesh covers \"covers.obj\") (planet (seed 1)) (sun (haze 0.000025)) (render (caustics off))"));
    CHECK(session.open(folder.filePath("ball.scene")));
    auto* spot = session.findChild<QLabel*>("spot");
    CHECK(spot);
    // Nobody sees the panel yet, so the label waits, and catches up when it shows.
    place = {43.6907387, -10.0435876, 500.06, 336.21};
    session.moved();
    CHECK(spot->text().isEmpty() && !asked); // the height of the ground takes time
    auto* dock = session.findChild<QDockWidget*>("developerDock");
    dock->show();
    app.processEvents();
    for (const char* part : {"Latitude 43.69074", "Longitude -10.04359", "Height 500.1 m", "336.2 m above ground"}) CHECK(spot->text().contains(part));
    // A moving camera sends one for every frame. Most are left out, the last is not.
    asked = 0;
    for (int i = 1; i <= 50; ++i) place = {double(i), 0, 0, 0}, session.moved();
    CHECK(!spot->text().contains("Latitude 50.00000") && asked <= 1);
    for (int i = 0; i < 200 && !spot->text().contains("Latitude 50.00000"); ++i) app.processEvents(QEventLoop::AllEvents, 10), QThread::msleep(10);
    CHECK(spot->text().contains("Latitude 50.00000"));
    for (int i = 0; i < 20; ++i) app.processEvents(QEventLoop::AllEvents, 10), QThread::msleep(10);
    place = {51, 0, 0, 0}, session.moved(); // after a rest at once
    CHECK(spot->text().contains("Latitude 51.00000"));
    dock->hide();
    const QString valley = "1@43.6907387,-10.0435876,500.06,7.59,-5.67";
    session.address = [&] { return valley; };
    QPushButton* copy = nullptr;
    for (auto* button : session.findChildren<QPushButton*>())
        if (button->text() == commands::title("copy-address")) copy = button;
    CHECK(copy && copy->text().contains("F3"));
    copy->click();
    CHECK(QApplication::clipboard()->text() == valley && session.statusBar()->currentMessage().contains(valley));
    // What was copied is what goto takes. The prompt waits for its end too.
    int resumed = 0;
    session.resumed = [&] { ++resumed; };
    CHECK(session.run("goto " + QApplication::clipboard()->text()).isEmpty() && (last == QJsonArray{"goto", valley}));
    CHECK(session.waiting() && !resumed);
    session.arrived();
    CHECK(!session.waiting() && resumed == 1);
    // What is pasted after reload waits until the scene shows, as in a script.
    holdFrame = true;
    CHECK(session.run("reload").isEmpty() && session.waiting() && resumed == 1);
    session.arrived(); // of an older goto, which ends nothing
    CHECK(session.waiting() && resumed == 1);
    holdFrame = false;
    session.ready();
    CHECK(!session.waiting() && resumed == 2);
    session.resumed = {};
    // It has air as well, so the exposure is there too.
    CHECK(session.findChild<QDoubleSpinBox*>("exposure") && session.findChild<QCheckBox*>("eye-adapts"));

    // Scripts send the same commands as JSON lines on standard input. The
    // fields of the lens follow, and do not send it once more.
    int ends[2];
    CHECK(!pipe(ends) && dup2(ends[0], STDIN_FILENO) == STDIN_FILENO);
    SceneSession scripted(false, true);
    std::vector<QJsonArray> sent;
    bool refusing = false;
    scripted.createWindow = [&](std::unique_ptr<SceneSession::Scene>) {
        scripted.dispatch = [&](const QJsonArray& args) { return sent.push_back(args), !refusing; };
        QTimer::singleShot(0, &scripted, [&] { scripted.ready(); });
        return std::make_unique<QWidget>();
    };
    CHECK(scripted.open("scenes/physics/pendant.scene"));
    qInstallMessageHandler(note);
    const QByteArray lines = "[\"lens\",50,7,0.25]\n[\"lens\",50,7]\n[\"goto\",\"91,0,0\"]\n[\"goto\",\"1@43.7,-10.04,500\"]\n";
    CHECK(write(ends[1], lines.constData(), size_t(lines.size())) == lines.size());
    for (int i = 0; i < 300 && sent.size() + size_t(rejected.size()) < 4; ++i) app.processEvents(QEventLoop::AllEvents, 10), QThread::msleep(10);
    qInstallMessageHandler(nullptr);
    CHECK(sent.size() == 2 && (sent[0] == QJsonArray{"lens", 50, 7, .25}) && (sent[1] == QJsonArray{"goto", "1@43.7,-10.04,500"}));
    CHECK(rejected.size() == 2 && rejected[0].contains("lens needs more") && rejected[1].contains("Latitude goes from"));
    CHECK(scripted.findChild<QDoubleSpinBox*>("focal-length")->value() == 50 && scripted.findChild<QDoubleSpinBox*>("focus-distance")->value() == 7 && scripted.findChild<QDoubleSpinBox*>("aperture")->value() == .25);

    // What follows a goto waits until the camera is there, also what arrives
    // in the meantime. The goto above still holds the line.
    const auto tell = [&](const QByteArray& text) { return write(ends[1], text.constData(), size_t(text.size())) == text.size(); };
    const auto until = [&](size_t count, int ms) {
        for (int i = 0; i < ms / 10 && sent.size() < count; ++i) app.processEvents(QEventLoop::AllEvents, 10), QThread::msleep(10);
        return sent.size();
    };
    scripted.patience = 60000;
    scripted.arrived();
    sent.clear();
    CHECK(tell("[\"goto\",\"1,2,3\"]\n[\"turn\",90]\n") && until(2, 300) == 1);
    CHECK(tell("[\"turn\",80]\n[\"goto\",\"4,5,6\"]\n[\"turn\",70]\n") && until(2, 300) == 1);
    scripted.arrived();
    CHECK(until(5, 1000) == 4 && (sent[1] == QJsonArray{"turn", 90}) && (sent[2] == QJsonArray{"turn", 80}) && sent[3][0] == "goto");
    scripted.arrived();
    CHECK(until(5, 1000) == 5 && (sent[4] == QJsonArray{"turn", 70}));
    scripted.arrived(); // nobody waits for this one
    // One that is refused holds nothing up, and nor does one that never arrives.
    sent.clear();
    refusing = true;
    CHECK(tell("[\"goto\",\"1,2,3\"]\n[\"turn\",60]\n") && until(2, 1000) == 2);
    sent.clear();
    refusing = false, scripted.patience = 50;
    CHECK(tell("[\"goto\",\"1,2,3\"]\n[\"turn\",50]\n") && until(2, 2000) == 2);
    // A preview waits for its exact request. A move, a different fence
    // or a late receipt after timeout cannot drain the pipe twice.
    QStringList replies;
    scripted.told = [&](const QString& text) { replies << text; };
    sent.clear();
    scripted.patience = 3000;
    scripted.awaitEpoch(19);
    CHECK(tell("[\"turn\",30]\n") && until(1, 50) == 0);
    scripted.arrived();
    scripted.epochApplied(18, {});
    CHECK(scripted.waiting() && replies.isEmpty() && sent.empty());
    scripted.epochApplied(19, {{"epochSeconds", 23}});
    CHECK(until(1, 1000) == 1 && !scripted.waiting());
    CHECK(replies.size() == 1 && replies[0].startsWith("Ray epoch ") && replies[0].contains("\"epochSeconds\":23"));
    scripted.patience = 30;
    scripted.awaitEpoch(20);
    CHECK(tell("[\"turn\",60]\n") && until(2, 1000) == 2);
    scripted.epochApplied(20, {{"epochSeconds", 40}});
    CHECK(replies.size() == 2 && replies[1].contains("\"ok\":false") && replies[1].contains("\"requestId\":20"));
    return 0;
}
