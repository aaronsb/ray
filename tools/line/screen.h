#pragma once
#include "../../src/apps/ray/terminal.h" // for the prompt alone
#include <QString>
#include <termios.h>

// Standard output, with the line that somebody types always below it. In a
// terminal that knows the graphics protocol of kitty, a picture can stand
// between the lines (https://sw.kovidgoyal.net/kitty/graphics-protocol/).
class Screen {
  public:
    Screen();
    ~Screen();
    bool typing = false;    // somebody sits at a terminal
    bool pictures = false;  // which can show them. It is asked, since its name says nothing
    stats::Prompt prompt;
    QString where;          // stands before the sign of the prompt
    QByteArray early;       // what was typed while the terminal answered

    void say(QString text);
    void draw(); // the line at the bottom
    void show(const QString& png);
    // Pixels for a figure as wide as the terminal, before each becomes `scale`
    // pixels wide and high, so that its letters are about as large as the others.
    int width() const;

  private:
    int scale() const;
    termios usual{};
};
