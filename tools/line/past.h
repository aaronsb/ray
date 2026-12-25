#pragma once
#include "panes.h"
#include <QAbstractScrollArea>
#include <QImage>
#include <QMouseEvent>

// The history as the window draws it: what somebody typed after the sign of the
// prompt, what a pane did after its name, and a caret in a square where an entry
// holds more. The whole row opens it.
class Past : public QAbstractScrollArea {
  public:
    explicit Past(const Look& look);
    // quiet: what was typed, and faults. all: also what only changed the view.
    void showing(const QString& amount);
    void entry(const QJsonObject& e);                // a new one, or one that has changed
    int note(const QString& text);                   // from nobody's command. Returns its place
    void picture(int place, const QImage& of);       // in the place of a note
    void clear() { items.clear(), arrange(); }
    void resized(); // the letters have another size
    std::pair<int, int> begins() const; // where the sign of the prompt stands, and the words after it
    void active(bool is) { if (resting == is) resting = !is, arrange(); } // gray signs, while another pane gets the keys
    int lines(int count) const { return count * u(17); }
    int room() const;                                // for a picture, in Qt's pixels
    int sight() const { return viewport()->height() - lines(2); } // and how high one shows whole, with its note
    std::function<void(const QString& text)> copy;   // takes a command
    std::function<void(const QString& text)> send;   // a row was clicked that stands for one
    std::function<void(const QString&)> tell;        // for tests: what shows, once it changes
    QString text() const;                            // all that shows
    QRect find(const QString& word, int which = 0) const; // for tests: where a text begins like this

  private:
    struct Item {
        QJsonObject entry; // or nothing, and a note or a picture
        QString note;
        QImage picture;
        bool open = false, rest = false; // rest: also the rows that matter less
        int top = 0, bottom = 0;
    };
    struct Piece { // what stands where
        enum Kind { Words, Line, Caret, Swatch, Picture } kind;
        QRect at;
        QString text;
        QColor color;
        bool open = false;
        int item = 0;
    };
    struct Spot { QRect at; int item, what; QString text; }; // what: 0 opens it, 1 the rest, 2 copies the text, 3 sends it
    const Look& look;
    QString amount = "summary";
    bool resting = false;
    std::vector<Item> items;
    std::vector<Piece> pieces;
    std::vector<Spot> spots;
    int tall = 0;
    int hover = -1;
    // The end shows until somebody scrolls away from it by hand, and again with the next
    // command that is typed. A long answer holds its beginning in view until another entry comes.
    bool follows = true, holds = false, own = false; // own: the bar moves, and no hand did it

    double unit() const;                  // Qt's pixels for one of the figure
    int u(double figure) const { return int(std::lround(figure * unit())); }
    bool shows(const Item& item) const;
    void arrange();
    void to(int value);                   // moves the bar
    void reveal(const Item& item);        // as much of it as there is room for, its beginning first
    void wheelEvent(QWheelEvent* e) override { e->modifiers() & Qt::ControlModifier ? e->ignore() : QAbstractScrollArea::wheelEvent(e); }
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override { arrange(); }
    void changeEvent(QEvent* e) override { QAbstractScrollArea::changeEvent(e), e->type() == QEvent::StyleChange ? arrange() : void(); } // other colors
    void scrollContentsBy(int, int) override;
    void mousePressEvent(QMouseEvent* e) override { e->accept(); } // or the release goes elsewhere
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void leaveEvent(QEvent*) override { hover = -1, viewport()->update(); }
    const Spot* spot(const QPoint& at) const;
};
