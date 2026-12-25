#pragma once
#include "panes.h"
#include <QElapsedTimer>

// One quiet line while Ray loads, since its own window says nothing then. It is
// empty once Ray shows, and says for a while when that went wrong. Its room is
// always there, so nothing moves.
class LoadingStrip : public QWidget {
  public:
    LoadingStrip(Link& link, const Look& look);
    void resized();

  private:
    Link& link;
    const Look& look;
    QElapsedTimer since;
    qint64 before = 0; // milliseconds that Ray had loaded when this window opened
    bool busy = false;
    QString of, wrong; // the scene, and what happened to it
    QTimer steps, leave;
    void take(const QJsonObject& loading);
    QString text() const;
    void paintEvent(QPaintEvent*) override;
};
