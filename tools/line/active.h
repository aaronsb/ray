#pragma once
#include "panes.h"
#include <QObject>

class QDockWidget;
class QMainWindow;

// One pane is the active one, and it gets the keys. A click into a pane makes
// it so. A rule along its top edge shows it, and in the others the accent is
// gray.
class Active : public QObject {
  public:
    Active(QMainWindow& window, const Look& look) : window(window), look(look) {}
    // show: tells the pane whether it is the active one. The first pane is the line.
    void add(QDockWidget* dock, std::function<void(bool)> show);
    void to(const QDockWidget* dock);
    void over(); // from the line to the pane that was active before it, and back
    const QDockWidget* now() const { return at < panes.size() ? panes[at].dock : nullptr; }
    std::function<void(const QString& name)> told; // for tests

  private:
    struct Pane { QDockWidget* dock; std::function<void(bool)> show; QWidget* rule; bool seen = false; };
    QMainWindow& window;
    const Look& look;
    std::vector<Pane> panes;
    size_t at = size_t(-1), before = 0;
    void go(size_t to);
    void left(); // the active pane may have gone, or lies behind another one
    void tabs();
    size_t of(const QWidget* w) const;
    bool eventFilter(QObject* o, QEvent* e) override;
};
