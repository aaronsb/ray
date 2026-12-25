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
    ~LightPane() override;
    std::function<void(QMenu&)> more;
    std::function<void(const QString&)> trouble;
    std::function<void(const QSize&)> drawn; // the size of a new figure
    void draw();
    void active(bool is); // of all panes the one that gets the keys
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
    QJsonObject asked; // for the picture that comes next
    bool busy = false, stale = false, seen = false;
    std::optional<double> held; // stops, while somebody drags along the scale
    QJsonObject began;                 // the mapping before somebody took hold of one of its pins
    std::optional<QJsonObject> edited; // as the hand has it, until the line has answered
    QTimer waits;
    QJsonObject mapping() const;
    std::pair<QString, QString> changed(const QJsonObject& pin, double by);
    QString chosen(const QString& name, const QString& otherwise) const; // a setting
    std::pair<QString, double> exposure() const;                         // the mode, and stops from it
    QJsonObject question() const; // what the program has to know
    void take(const QString& error);
    void resizeEvent(QResizeEvent*) override { soon.start(); }
    void contextMenuEvent(QContextMenuEvent*) override;
};
