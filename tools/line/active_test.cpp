// Clicks and keys, sent through the application as the desktop does, and which
// pane gets them.
#include "active.h"
#include <QApplication>
#include <QDockWidget>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMainWindow>
#include <QMouseEvent>
#include <QTabBar>
#include <QTest>
#include <cstdio>

static int wrong = 0;
static void check(bool is, const char* what) {
    if (!is) printf("wrong: %s\n", what), ++wrong;
}
struct Pane : QWidget {
    QString typed;
    bool active = false;
    void keyPressEvent(QKeyEvent* e) override { typed += e->text(); }
};

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    const Look look{"dark", "#07090d", "#d6d6cc", "#8b939e", "#3d4653", "#ff6b4a"};
    QMainWindow window;
    Active active(window, look);
    const auto dock = [&](const char* name, QWidget* widget, Qt::DockWidgetArea area) {
        auto* d = new QDockWidget(name);
        d->setObjectName(name), d->setWidget(widget), window.addDockWidget(area, d);
        return d;
    };
    bool typing = false;
    auto *room = new QWidget, *line = new QWidget;
    auto* entry = new QLineEdit(line);
    entry->move(0, 40), line->setFocusProxy(entry);
    auto *one = new Pane, *two = new Pane;
    for (QWidget* w : {static_cast<QWidget*>(one), static_cast<QWidget*>(two), line, room}) w->setMinimumSize(200, 100);
    auto *below = dock("line", line, Qt::BottomDockWidgetArea), *left = dock("one", one, Qt::TopDockWidgetArea), *right = dock("two", two, Qt::TopDockWidgetArea), *side = dock("side", room, Qt::RightDockWidgetArea);
    active.add(below, [&](bool is) { typing = is; });
    active.add(left, [&](bool is) { one->active = is; });
    active.add(right, [&](bool is) { two->active = is; });
    active.add(side, [](bool) {});
    window.tabifyDockWidget(left, right), left->raise();
    window.show();
    active.to(below);
    if (!QTest::qWaitForWindowActive(&window)) return printf("the window never becomes active\n"), 1;
    QTest::qWait(20);
    const auto type = [&](const char* text) { QTest::keyClicks(QApplication::focusWidget(), text); };
    const auto rules = [&] { // how many panes have a rule at their top, and the color of the first
        int count = 0;
        for (QWidget* w : {static_cast<QWidget*>(one), static_cast<QWidget*>(two), line, room})
            if (w->isVisible() && !w->visibleRegion().isEmpty() && w->grab().toImage().pixelColor(100, 1) == QColor(look.accent)) ++count;
        return count;
    };

    type("go");
    check(typing && entry->text() == "go" && rules() == 1, "the line gets the keys at first, and only it has the rule");
    QTest::mouseClick(one, Qt::LeftButton, {}, {50, 50});
    type("abc");
    check(one->active && !typing && one->typed == "abc" && entry->text() == "go", "after a click into a pane it gets the keys, and nothing lands in the line");
    check(active.now() == left && rules() == 1, "one rule, after a click");
    QTest::mouseClick(line, Qt::LeftButton, {}, {150, 10});
    type(" p12");
    check(typing && !one->active && entry->text() == "go p12", "a click anywhere into the pane of the line brings the keys back");

    active.over();
    check(one->active, "the key goes to the pane that was active before");
    active.over();
    check(typing, "and back to the line");

    auto* bar = window.findChild<QTabBar*>();
    app.setStyleSheet("QTabBar[active=\"true\"]::tab:selected { color: red }");
    auto large = app.font();
    large.setPointSizeF(31), bar->setFont(large);
    check(bar && !bar->property("active").toBool(), "the tab is gray while the line is active");
    if (bar) QTest::mouseClick(bar, Qt::LeftButton, {}, bar->tabRect(1).center());
    QTest::qWait(50);
    type("x");
    check(two->active && two->typed == "x" && bar->property("active").toBool(), "a click on a tab makes its pane the active one");
    check(bar->font().pointSizeF() == 31, "the tab keeps its letters");
    if (bar) QTest::mouseClick(bar, Qt::LeftButton, {}, bar->tabRect(1).center());
    QTest::qWait(50);
    check(two->active, "also a second one");
    left->raise();
    QTest::qWait(50);
    check(one->active && !two->active, "the pane that comes in front of the active one takes its place");

    QTest::mouseClick(room, Qt::RightButton, {}, {50, 50});
    check(active.now() == side, "the right button counts too");
    side->hide();
    QTest::qWait(50);
    type("!");
    check(typing && entry->text() == "go p12!", "the line takes the keys of a pane that is closed");
    active.over();
    check(one->active, "the key passes over a pane that is closed");
    window.hide();
    QTest::qWait(50);
    check(one->active, "a window that hides changes nothing");
    return wrong ? 1 : (puts("passed"), 0);
}
