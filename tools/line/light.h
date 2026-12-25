#pragma once
#include "panes.h"
#include <optional>
#include <utility>

// How the light of a star becomes the picture on the screen, at the body that
// one looks at. tools/navigator/spectrum.py draws it and says what lies where.
// A click is a word of the line, as in the figure, and Ray hears of it there.
class LightPane : public QWidget {
  public:
    LightPane(Link& link, const Look& look, const QString& program);
    std::function<void(QMenu&)> more;
    std::function<void(const QString&)> trouble;
    void front(bool is); // Qt calls a pane behind another one visible, too

  private:
    struct Page;
    Link& link;
    const Look& look;
    QString program;
    Page* page;
    QScrollArea* scroll;
    QTemporaryDir folder;
    QProcess drawing;
    QTimer soon;
    bool busy = false, stale = false, seen = false, written = false; // written: its data are those of now
    std::optional<double> held; // stops, while somebody drags along the scale
    QString chosen(const QString& name, const QString& otherwise) const; // a setting
    std::pair<QString, double> exposure() const;                         // the mode, and stops from it
    QStringList mappings();  // all of them as files in one folder
    void draw();
    void take(const QString& error);
    void resizeEvent(QResizeEvent*) override { soon.start(); }
    void contextMenuEvent(QContextMenuEvent*) override;
};
