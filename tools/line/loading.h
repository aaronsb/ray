#pragma once
#include "panes.h"
#include <QElapsedTimer>

// One quiet line while Ray loads, since its own window says nothing then. It
// comes when Ray begins, and goes soon after Ray shows, refuses or ends.
class LoadingStrip : public QWidget {
  public:
    LoadingStrip(Link& link, const Look& look);

  private:
    Link& link;
    const Look& look;
    QElapsedTimer since;
    qint64 before = 0; // milliseconds that Ray had loaded when this window opened
    bool busy = false;
    QString of, end; // the scene, and how it went
    QTimer steps, leave;
    void take(const QJsonObject& loading);
    QString text() const;
    void paintEvent(QPaintEvent*) override;
};
