#include "active.h"
#include <QApplication>
#include <QDockWidget>
#include <QMainWindow>
#include <QPainter>
#include <QStyle>
#include <QTabBar>
#include <algorithm>

namespace {
constexpr int thick = 2;
struct Rule : QWidget {
    const Look& look;
    Rule(QWidget* on, const Look& look) : QWidget(on), look(look) { setAttribute(Qt::WA_TransparentForMouseEvents), hide(); }
    void paintEvent(QPaintEvent*) override { QPainter(this).fillRect(rect(), QColor(look.accent)); }
};
} // namespace

void Active::add(QDockWidget* dock, std::function<void(bool)> show) {
    if (panes.empty()) {
        qApp->installEventFilter(this);
        // A pane that floats is a window of its own, and the desktop can go there without a click.
        connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget* now) { if (const auto k = of(now); k < panes.size()) go(k); });
    }
    auto* rule = new Rule(dock->widget(), look);
    dock->widget()->installEventFilter(this);
    panes.push_back({dock, std::move(show), rule});
    panes.back().show(false);
    connect(dock, &QDockWidget::visibilityChanged, this, [this, k = panes.size() - 1](bool is) {
        panes[k].seen = is;
        QTimer::singleShot(0, this, [this] { left(); });
    });
}

size_t Active::of(const QWidget* w) const {
    if (!w) return panes.size();
    return size_t(std::find_if(panes.begin(), panes.end(), [w](const Pane& p) { return p.dock == w || p.dock->isAncestorOf(w); }) - panes.begin());
}

void Active::to(const QDockWidget* dock) {
    if (const auto k = of(dock); k < panes.size()) go(k);
}

void Active::go(size_t to) {
    const bool other = at != to;
    if (other) {
        if (at < panes.size() && at) before = at;
        at = to;
        for (size_t k = 0; k < panes.size(); ++k) {
            panes[k].show(k == at), panes[k].rule->setVisible(k == at);
            if (k == at) panes[k].rule->setGeometry(0, 0, panes[k].dock->widget()->width(), thick), panes[k].rule->raise();
        }
        tabs();
    }
    // What has the keys inside of the pane keeps them.
    auto* dock = panes[at].dock;
    if (of(QApplication::focusWidget()) != at) {
        if (dock->isFloating()) dock->activateWindow();
        else if (!window.isActiveWindow() && QApplication::activeWindow()) window.activateWindow();
        dock->widget()->setFocus();
    }
    if (other && told) told(dock->objectName());
}

void Active::over() {
    if (at) return go(0);
    if (before && panes[before].seen) return go(before);
    for (size_t k = 1; k < panes.size(); ++k)
        if (panes[k].seen) return go(k);
}

void Active::left() {
    tabs();
    if (at >= panes.size() || panes[at].seen || !window.isVisible() || window.isMinimized()) return;
    // Another tab in its place, or the line.
    const auto beside = window.tabifiedDockWidgets(panes[at].dock);
    for (size_t k = 1; k < panes.size(); ++k)
        if (panes[k].seen && beside.contains(panes[k].dock)) return go(k);
    go(0);
}

void Active::tabs() {
    for (auto* bar : window.findChildren<QTabBar*>()) {
        const bool is = at < panes.size() && bar->tabText(bar->currentIndex()) == panes[at].dock->windowTitle();
        if (bar->property("active").toBool() == is) continue;
        bar->setProperty("active", is);
        bar->style()->unpolish(bar), bar->style()->polish(bar), bar->update();
    }
}

bool Active::eventFilter(QObject* o, QEvent* e) {
    if (!o->isWidgetType()) return false;
    auto* w = static_cast<QWidget*>(o);
    if (e->type() == QEvent::MouseButtonPress) {
        if (const auto k = of(w); k < panes.size()) go(k);
        // The tab changes first, then its pane is the active one.
        else if (auto* bar = qobject_cast<QTabBar*>(w))
            QTimer::singleShot(0, bar, [this, bar] {
                for (size_t k = 0; k < panes.size(); ++k)
                    if (panes[k].dock->windowTitle() == bar->tabText(bar->currentIndex())) return go(k);
            });
    } else if (e->type() == QEvent::Resize)
        for (const auto& p : panes)
            if (p.dock->widget() == w) p.rule->setGeometry(0, 0, w->width(), thick);
    return false;
}
