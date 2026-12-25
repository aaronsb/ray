// A closed panel asks for nothing, and an open one no more often than its timer
// says, also while the camera moves all the time.
#include "apps/ray/panel_dock.h"
#include <QApplication>
#include <QDockWidget>
#include <QMainWindow>
#include <QMenu>
#include <QTimer>
#include <cstdio>

static int failures = 0;
static void check(bool ok, const char* what) {
    if (!ok) ++failures, printf("FAILED: %s\n", what);
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QMainWindow window;
    QMenu menu;
    int asked = 0, steps = 0;
    addPanels(&window, &menu, [&] { return ++asked, QString("1@%1,-10.04,500,0,0").arg(43 + 1e-5 * ++steps, 0, 'f', 7); });
    auto* dock = window.findChild<QDockWidget*>("navigatorDock");
    check(dock && menu.actions().size() == 1, "the panel has a dock and a line in the menu");
    if (!dock) return 1;
    window.show();
    const auto within = [&](int ms) {
        asked = 0;
        QEventLoop loop;
        QTimer::singleShot(ms, &loop, &QEventLoop::quit);
        loop.exec();
        return asked;
    };
    check(within(600) == 0, "a closed panel asks for nothing");
    dock->show();
    const int open = within(1500);
    printf("%d questions in 1.5 s\n", open);
    check(open > 0 && open <= 8, "an open one asks four times a second while the camera moves");
    dock->hide();
    within(100);
    check(within(600) == 0, "and stops when it is closed again");
    if (failures) return printf("%d failed\n", failures), 1;
    printf("panel dock ok\n");
}
