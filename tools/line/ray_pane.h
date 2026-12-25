#pragma once
#include <rbc/rbc.h>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QLocalServer>
#include <QLocalSocket>
#include <QPointer>
#include <QTimer>
#include <QWidget>
#include <deque>

class QLabel;

// A trial: Ray inside the navigator's window. The command line believes that it
// has started Ray, but it runs ray_bridge.py, which brings its commands here and
// the answers back. So neither the line nor Ray's library knows of the other.
class RayPane : public QWidget {
  public:
    explicit RayPane(const QString& socket);

  private:
    rbc::View view;
    QLabel* title;
    QLocalServer server;
    QPointer<QLocalSocket> line;
    std::deque<QJsonArray> waiting; // commands, until Ray can take them
    bool loading = false;
    QElapsedTimer since;
    QTimer beat; // to see how long the window stands still
    QElapsedTimer last;
    qint64 longest = 0;
    void work();
    void answer(const rbc::Answer& a);
};
