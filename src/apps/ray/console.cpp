#include "console.h"
#include <cstdio>

Console::Console(bool live, bool typing) : terminal(live, typing), keyboard(0, QSocketNotifier::Read) {
    terminal.prompt.complete = commands::complete;
    terminal.keys = [this](int width, int height, bool color) {
        return here ? commands::keyBlock(here(), width, height, color) : std::vector<std::string>();
    };
    keyboard.setEnabled(false);
    QObject::connect(&keyboard, &QSocketNotifier::activated, &sampling, [this] { typed(); });
    uptime.start();
    sampling.setSingleShot(true); // a late one does not hurry the next
    sampling.setInterval(500);
    sampling.callOnTimeout([this] { show(); });
    sampling.start();
}

QString Console::mode(const QString& asked, bool terminal, bool unattended) {
    return !asked.isEmpty() ? asked : terminal && !unattended ? "live" : "off";
}

void Console::show() {
    stats::Figures now;
    now.seconds = uptime.elapsed() * 1e-3;
    if (figures) figures(now);
    process.read(now);
    terminal.show(now);
    listen();
    sampling.start();
}

// In the background the keys belong to the shell, and nobody waits for them.
void Console::listen() { keyboard.setEnabled(terminal.listening()); }

void Console::typed() {
    for (auto& line : terminal.read()) lines.push_back(std::move(line));
    work();
    listen();
}

void Console::work() {
    while (!lines.empty() && !(waiting && waiting())) {
        const auto line = std::move(lines.front());
        lines.pop_front();
        printf("> %s\n", line.c_str());
        const auto answer = commands::answer(QString::fromStdString(line), stats::Terminal::width(),
                                             [this](const QString& command) { return run ? run(command) : QString(); });
        printf("%s", qPrintable(answer));
    }
}
