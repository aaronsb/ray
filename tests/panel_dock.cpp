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
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <thread>

using parametric::Panel;
using parametric::PanelPlace;
static int failures = 0;
static void check(bool ok, const char* what) {
    if (!ok) ++failures, printf("FAILED: %s\n", what);
}
static std::atomic<bool> nowhere = false; // whether anybody asked about no place
static std::atomic<int> questions = 0, waiting = 0, atWork = 0, most = 0;
static std::atomic<bool> hold = false; // the answer about tufts takes until somebody lets go
struct Working {
    Working() { for (int now = ++atWork, seen = most; now > seen && !most.compare_exchange_weak(seen, now);) {} }
    ~Working() { --atWork; }
};
static Panel cloudAt(const PanelPlace& place) {
    ++questions;
    if (place.body.empty()) nowhere = true;
    const Working working;
    if (!place.chosen.empty()) { // two clouds at one place, told apart by what is chosen
        if (place.chosen == "slow") while (place.wanted()) std::this_thread::sleep_for(std::chrono::milliseconds(2));
        if (place.chosen == "deaf") std::this_thread::sleep_for(std::chrono::milliseconds(1200)); // never asks whether anybody waits
        if (place.chosen == "tuft") {
            ++waiting;
            while (hold) std::this_thread::sleep_for(std::chrono::milliseconds(2));
            --waiting;
        }
        Panel panel;
        panel.title = place.chosen;
        return panel;
    }
    if (place.body == "broken") throw std::runtime_error("no such cloud");
    if (place.body == "odd") throw 7;
    if (place.body == "html" || place.body == "axis" || place.body == "nan") {
        Panel panel;
        panel.title = "<b>bold</b>", panel.rows = {{"<i>name</i>", "<u>value</u>", "<s>from</s>"}};
        if (place.body != "html") panel.chart = Panel::Chart{"x", "y", {0, 0}, {place.body == "nan" ? NAN : 2e10, 1}, {}, {}, {}};
        return panel;
    }
    if (place.body == "rows" || place.body == "letters") { // as many as the height says
        Panel panel;
        panel.title = place.body;
        if (place.body == "rows") panel.rows.assign(size_t(place.height), {"name", "value", "from"});
        else panel.words.assign(size_t(place.height), 'a'), panel.rows = {{panel.words, panel.words, panel.words}};
        return panel;
    }
    if (place.body == "areas" || place.body == "lines") { // each small enough by itself
        Panel panel;
        panel.title = place.body, panel.chart = Panel::Chart{"x", "y", {0, 0}, {1, 1}, {}, {}, {}};
        if (place.body == "areas") panel.chart->areas.assign(size_t(place.height), {"", {.5, .5}, 0, {{0, 0}, {1, 0}, {1, 1}}});
        else panel.chart->lines.assign(size_t(place.height), {"", 0, {{0, 0}, {1, 1}}});
        return panel;
    }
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
    QString where, chosen;
    int steps = 0;
    bool moves = true;
    addPanels(&window, &menu, [&] { return moves ? QString("wing@%1,-10.04,500,0,0").arg(43 + 1e-5 * ++steps, 0, 'f', 7) : where; }, [&](const QString& panel) { return panel == "clouds" ? chosen : QString(); });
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

    // The same with both at one place and one camera: only the choice differs.
    where = "1@0,0,0,0,0", chosen = "tuft", hold = true;
    check(until([] { return waiting > 0; }), "the tuft at one place is on its way");
    chosen = "wing", questions = 0;
    check(until([] { return questions > 0; }), "the wing at the same place is asked for");
    hold = false;
    check(until([] { return waiting == 0; }), "and the tuft arrives last there too");
    only = true;
    for (int k = 0; k < 40; ++k) wait(20), only &= title->text() == "wing";
    check(only, "only the wing shows");

    // Many choices in a row, each of which would take for ever.
    most = 0;
    for (int k = 0; k < 12; ++k) chosen = "slow", where = QString("%1@0,0,0,0,0").arg(k), wait(120);
    chosen = "wing";
    check(until([&] { return title->text() == "wing"; }) && until([] { return atWork == 0; }), "the last of many choices shows, and the others stop when nobody waits for them");
    for (int k = 0; k < 10; ++k) chosen = "deaf", where = QString("%1@0,0,0,0,0").arg(k), wait(260);
    check(most == 2, "no more than two are worked on at once, also by panels that never look up");
    chosen = "wing";
    check(until([&] { return title->text() == "wing"; }), "and the last choice shows after them");
    chosen.clear();

    const auto says = [&](const char* what) { return until([&] { for (auto* l : dock->findChildren<QLabel*>()) if (l->text().contains(what)) return true; return false; }); };
    where = "broken@0,0,0,0,0";
    check(says("no such cloud"), "a panel that fails says why");
    where = "odd@0,0,0,0,0";
    check(says("Clouds could not answer."), "also one that throws something odd");
    where = "html@0,0,0,0,0";
    check(until([&] { return title->text() == "<b>bold</b>"; }), "text from elsewhere arrives as it is");
    for (auto* l : dock->findChildren<QLabel*>())
        check(l->textFormat() == Qt::PlainText || (l->textFormat() == Qt::RichText && !l->text().contains("<u>") && !l->text().contains("<s>")), "and is never read as HTML");
    where = "nan@0,0,0,0,0";
    check(says("cannot be drawn"), "a chart without real numbers says so");
    where = "axis@0,0,0,0,0";
    const auto begun = std::chrono::steady_clock::now();
    wait(700), dock->grab();
    check(std::chrono::steady_clock::now() - begun < std::chrono::seconds(8), "an axis up to 2e10 does not hold up the window");
    // An export, or a viewer that has no place yet: no address for a while.
    where = "wing@5,6,7,0,0";
    check(until([&] { return title->text() == "wing" && says("wing@5,6,7,0,0"); }), "a place shows with its address");
    where.clear(), questions = 0;
    check(says("No place right now. The last one was wing@5,6,7,0,0"), "without an address the dock says so");
    wait(600);
    check(questions == 0 && !nowhere && title->text() == "wing", "asks nothing, and keeps the last answer");
    where = "wing@5,6,7,0,0";
    check(until([&] { for (auto* l : dock->findChildren<QLabel*>()) if (l->text() == where) return true; return false; }), "and comes back to the same place");
    hold = true, where = "tuft@0,0,0,0,0";
    check(until([] { return waiting > 0; }), "an answer is on its way when the address goes");
    where.clear(), wait(300), hold = false;
    check(until([&] { return title->text() == "tuft"; }), "and still shows");

    // More rows and letters than anybody reads.
    const auto quick = [&](const char* at, auto so, const char* what) {
        const auto begun = std::chrono::steady_clock::now();
        where = at;
        const bool shows = until(so);
        dock->grab();
        check(shows && std::chrono::steady_clock::now() - begun < std::chrono::seconds(8), what);
    };
    const auto labels = [&] { return dock->findChildren<QLabel*>().size(); };
    const auto last = [&](const QString& what) { for (auto* l : dock->findChildren<QLabel*>()) if (l->text() == what) return true; return false; };
    const auto none = [&] { for (auto* l : dock->findChildren<QLabel*>()) if (l->text().contains("left out")) return false; return true; };
    quick("rows@0,0,200000,0,0", [&] { return last("199,800 more rows are left out"); }, "200,000 rows do not hold up the window, and it says how many are left out");
    check(labels() <= 4 + 2 * 201, "only the first 200 have labels");
    quick("rows@0,0,201,0,0", [&] { return last("1 more row is left out"); }, "one row too many is one line");
    quick("rows@0,0,200,0,0", [&] { return none() && labels() == 4 + 2 * 200; }, "200 rows show, and nothing is left out");
    quick("letters@0,0,20000000,0,0", [&] { return title->text() == "letters"; }, "a text of twenty million letters does not hold up the window");
    const auto refused = [&] { for (auto* l : dock->findChildren<QLabel*>()) if (l->text().contains("cannot be drawn")) return true; return false; };
    quick("areas@0,0,60000,0,0", [&] { return says("cannot be drawn"); }, "60,000 small areas do not hold up the window");
    quick("lines@0,0,201,0,0", [&] { return title->text() == "lines" && says("cannot be drawn"); }, "201 lines are one too many");
    quick("lines@0,0,200,0,0", [&] { return title->text() == "lines" && !refused(); }, "200 are not");
    quick("rows@0,0,3,0,0", [&] { return none() && labels() == 4 + 2 * 3; }, "a short table comes back whole");
    dock->hide();
    wait(100);
    where = "wing@1,1,1,1,1";
    check(within(600) == 0, "and is asked nothing when it is closed again");
    if (failures) return printf("%d failed\n", failures), 1;
    printf("panel dock ok\n");
}
