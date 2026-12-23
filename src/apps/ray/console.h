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
