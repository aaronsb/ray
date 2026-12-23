#pragma once
#include "commands.h"
#include "terminal.h"
#include <QElapsedTimer>
#include <QSocketNotifier>
#include <QTimer>
#include <functional>

// The terminal of the running program. It renews the figures and keys twice a
// second at most, and runs the commands that somebody types.
class Console {
  public:
    Console(bool live, bool typing);
    // "live", "log" or "off". What somebody asks for comes first. Otherwise a
    // terminal has the display, unless a script or a capture is at work.
    static QString mode(const QString& asked, bool terminal, bool unattended);
    std::function<void(stats::Figures&)> figures; // adds those of the viewer
    std::function<commands::Here()> here;
    std::function<QString(const QString&)> run; // returns why a command did nothing

  private:
    void show();
    void typed();
    void listen();
    stats::Terminal terminal;
    stats::Process process;
    QElapsedTimer uptime;
    QTimer sampling;
    QSocketNotifier keyboard;
};
