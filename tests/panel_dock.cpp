// The dock around a panel from elsewhere: a closed one is asked nothing, an
// open one no more often than its timer says, and an answer that comes late
// never takes the place of what one looks at by then.
#include "apps/ray/panel_dock.h"
#include "parametric/land/panel.h"
#include <QApplication>
#include <QDockWidget>
#include <QLabel>
#include <QMainWindow>
#include <QMenu>
#include <QTimer>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <stdexcept>
#include <thread>

using parametric::Panel;
using parametric::PanelPlace;
static int failures = 0;
static void check(bool ok, const char* what) {
    if (!ok) ++failures, printf("FAILED: %s\n", what);
}
static std::atomic<int> questions = 0, waiting = 0;
static std::atomic<bool> hold = false; // the answer about tufts takes until somebody lets go
static Panel cloudAt(const PanelPlace& place) {
    ++questions;
    if (place.body == "broken") throw std::runtime_error("no such cloud");
    if (place.body == "tuft") {
        ++waiting;
        while (hold) std::this_thread::sleep_for(std::chrono::milliseconds(2));
        --waiting;
    }
    Panel panel;
    panel.title = place.body, panel.rows = {{"model", "29", "a test"}};
    return panel;
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    check(parametric::addPanel({"clouds", "Clouds", cloudAt}).empty(), "a panel from elsewhere can be added");
    QMainWindow window;
    QMenu menu;
    QString where;
    int steps = 0;
    bool moves = true;
    addPanels(&window, &menu, [&] { return moves ? QString("wing@%1,-10.04,500,0,0").arg(43 + 1e-5 * ++steps, 0, 'f', 7) : where; });
    auto* dock = window.findChild<QDockWidget*>("cloudsDock");
    check(dock && window.findChild<QDockWidget*>("navigatorDock") && menu.actions().size() == 2, "each panel has a dock and a line in the menu");
    if (!dock) return 1;
    auto* title = dock->findChild<QLabel*>("cloudsTitle");
    window.show();
    const auto wait = [](int ms) {
        QEventLoop loop;
        QTimer::singleShot(ms, &loop, &QEventLoop::quit);
        loop.exec();
    };
    const auto within = [&](int ms) { return questions = 0, wait(ms), questions.load(); };
    // Until it is so, and no longer than ten seconds: a busy computer is slow.
    const auto until = [&](auto so) {
        for (int k = 0; k < 500 && !so(); ++k) wait(20);
        return so();
    };
    check(within(600) == 0, "a closed panel is asked nothing");
    dock->show();
    const int open = within(1500);
    printf("%d questions in 1.5 s\n", open);
    check(open > 0 && open <= 8, "an open one is asked four times a second while the camera moves");
    check(title->text() == "wing", "and shows what comes back");

    // One opens the tuft, and picks the wing while the tuft still loads.
    moves = false, hold = true, where = "tuft@0,0,0,0,0";
    check(until([] { return waiting > 0; }), "the tuft is on its way");
    where = "wing@0,0,0,0,0", questions = 0;
    const bool asked = until([] { return questions > 0; });
    check(asked, "the wing does not wait for the tuft");
    hold = false;
    check(until([] { return waiting == 0; }), "the tuft arrives last");
    bool only = true;
    for (int k = 0; k < 40; ++k) wait(20), only &= title->text() == "wing";
    check(only, "and never shows, since one looks at the wing");

    // Closed while something is on its way.
    hold = true, where = "tuft@0,0,0,0,0";
    check(until([] { return waiting > 0; }), "the tuft is on its way again");
    dock->hide(), where = "wing@0,0,0,0,0", hold = false;
    check(until([] { return waiting == 0; }), "and arrives behind a closed dock");
    dock->show();
    only = true;
    for (int k = 0; k < 40; ++k) wait(20), only &= title->text() == "wing";
    check(only, "it does not show when the dock opens for the wing");

    where = "broken@0,0,0,0,0";
    check(until([&] { for (auto* l : dock->findChildren<QLabel*>()) if (l->text().contains("no such cloud")) return true; return false; }), "a panel that fails says why");
    dock->hide();
    wait(100);
    where = "wing@1,1,1,1,1";
    check(within(600) == 0, "and is asked nothing when it is closed again");
    if (failures) return printf("%d failed\n", failures), 1;
    printf("panel dock ok\n");
}
