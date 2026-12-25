#pragma once
#include "letters.h"
#include <QBoxLayout>
#include <QJsonArray>
#include <QJsonObject>
#include <QLocalSocket>
#include <QPixmap>
#include <QProcess>
#include <QTemporaryDir>
#include <QTimer>
#include <QWidget>
#include <functional>
#include <vector>

class QLabel;
class QMenu;
class QScrollArea;
class Past;
class QTreeWidget;

// The colors of the figure (tools/navigator/painters.py).
struct Look {
    QString mode, page, ink, thin, faint, accent;
    int small = 1, large = 2; // pixels for a pixel of a letter: of all text, and of a heading
    double scale = 1;         // of the screen
};

// The connection to the command line, which is the program. All that the panes
// know comes through here, and all that they can do is to send a line.
class Link {
  public:
    QLocalSocket socket;
    QJsonObject now;      // the last that is known of everything
    QJsonObject first;    // the same when it opened, before anybody listens
    QStringList history;
    std::vector<std::function<void(const QJsonObject& change)>> listeners;
    std::function<void(const QString&)> tell; // for tests

    bool open(const QString& path);
    // pane: the name of the one that sends it, since nobody typed it.
    void send(const QString& text, const QString& pane = {}) { socket.write(((pane.isEmpty() ? pane : "@" + pane + " ") + text).toUtf8() + "\n"); }
    void hear();
    // What one can do with a body, each as a word of the line.
    void menu(QMenu& menu, const QString& id);
};

// The figure of the body that one looks at. Another program draws it and says
// what lies where. A click is a word, or the answer if the line asks for a body.
class FigurePane : public QWidget {
  public:
    FigurePane(Link& link, const Look& look, const QString& program);
    ~FigurePane() override;
    std::function<void(QMenu&)> more;              // for a menu beside a body
    std::function<void(const QSize&)> drawn;       // the size of a new figure
    bool valued = false;                           // the values stand beside it, so a single body does without them
    std::function<void(const QString&)> trouble;
    void draw();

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
    bool busy = false, stale = false, written = false; // written: its data are those of now
    QString title;       // in these data
    // While somebody moves along the strip, only this pane knows where it is.
    bool moving = false;
    double from = 0, begun = 0;
    QTimer settle;
    void move(double to, bool over);
    void wheelEvent(QWheelEvent*) override;
    void take(const QString& error);
    void ask(const QPoint& at, const QString& id);
    void resizeEvent(QResizeEvent*) override { soon.start(); }
};

// The line, as the terminal has it: the history of everybody, the question of
// a word that lacks something with its answers, and what one types.
class LinePane : public QWidget {
  public:
    LinePane(Link& link, const Look& look, const QString& program);
    std::function<void()> grow; // the first snapshot asks for room
    std::function<void(QMenu&)> more; // for the menu of the history
    void note(const QString& text);
    void resized(); // the letters have another size
    std::function<void(int)> sized; // somebody wants them larger, or smaller below 0
    int lowest() const; // the height for a short answer

  private:
    struct Entry;
    Link& link;
    const Look& look;
    QString program;
    Past* past;
    QLabel *prompt, *choices;
    QHBoxLayout* bottom = new QHBoxLayout; // the prompt and the entry
    Entry* entry;
    QTemporaryDir folder;
    int pictures = 0;
    bool inside = false; // a command speaks, and its entry will say the same
    void hear(const QJsonObject& change);
    void ask();
    void offer(const QJsonArray& options);
    void put(const QString& body); // a snapshot
    int turned = 0;
    void wheelEvent(QWheelEvent*) override;
};

// All values of the body that one looks at. A click asks why.
class ValuesPane : public QWidget {
  public:
    ValuesPane(Link& link, const Look& look);
    void resized();

  private:
    Link& link;
    const Look& look;
    QLabel* title;
    QTreeWidget* rows;
    bool whole = false; // all of them, or only those that one asks for first
    void show();
};
