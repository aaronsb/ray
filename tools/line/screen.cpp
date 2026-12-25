#include "screen.h"
#include <QBuffer>
#include <QElapsedTimer>
#include <QImage>
#include <algorithm>
#include <cstdio>
#include <poll.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace {
constexpr int lineOfFigure = 17; // pixels from one line of its text to the next
winsize measure() {
    winsize size{};
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) || !size.ws_col || !size.ws_row) size.ws_col = 80, size.ws_row = 24;
    return size;
}
} // namespace

Screen::Screen() {
    typing = isatty(STDIN_FILENO) && isatty(STDOUT_FILENO) && !tcgetattr(STDIN_FILENO, &usual);
    if (!typing) return;
    auto now = usual;
    now.c_lflag &= ~tcflag_t(ICANON | ECHO);
    tcsetattr(STDIN_FILENO, TCSANOW, &now);
    // Ask for one pixel without showing it, and then what every terminal
    // answers. If only the second answer comes, there are no pictures.
    printf("\x1b_Gi=31,s=1,v=1,a=q,t=d,f=24;AAAA\x1b\\\x1b[c"), fflush(stdout);
    QElapsedTimer waited;
    waited.start();
    for (pollfd in{STDIN_FILENO, POLLIN, 0}; waited.elapsed() < 1000 && poll(&in, 1, int(1000 - waited.elapsed())) > 0;) {
        char bytes[256];
        const auto n = read(STDIN_FILENO, bytes, sizeof bytes);
        if (n <= 0) break;
        early.append(bytes, n);
        const auto from = early.indexOf("\x1b[?"), to = from < 0 ? -1 : early.indexOf('c', from);
        if (to < 0) continue;
        early.remove(from, to - from + 1);
        break;
    }
    if (const auto from = early.indexOf("\x1b_G"), to = early.indexOf("\x1b\\"); from >= 0 && to > from) {
        pictures = early.mid(from, to - from).endsWith(";OK");
        early.remove(from, to - from + 2);
    }
}

Screen::~Screen() {
    if (typing) printf("\r\x1b[J"), fflush(stdout), tcsetattr(STDIN_FILENO, TCSANOW, &usual);
}

void Screen::say(QString text) {
    while (text.endsWith('\n')) text.chop(1);
    printf("%s%s\n", typing ? "\r\x1b[J" : "", qPrintable(text));
    draw();
}

void Screen::draw() {
    const auto before = where.isEmpty() ? QString() : where + " ";
    if (typing) printf("\r\x1b[J%s%s", qPrintable(before), prompt.show(std::max<int>(20, measure().ws_col - int(before.size())), true).c_str());
    fflush(stdout);
}

int Screen::scale() const {
    const auto size = measure();
    return std::max(1, qRound(double(size.ws_ypixel) / size.ws_row / lineOfFigure));
}
int Screen::width() const { return measure().ws_xpixel / scale(); }

void Screen::show(const QString& png) {
    QImage picture(png);
    if (!pictures || picture.isNull()) return;
    // Whole pixels stay whole ones.
    const int by = scale();
    if (by > 1) picture = picture.scaled(picture.size() * by, Qt::IgnoreAspectRatio, Qt::FastTransformation);
    QBuffer file;
    file.open(QIODevice::WriteOnly);
    picture.save(&file, "PNG");
    const auto data = file.data().toBase64();
    const auto size = measure();
    // Too wide for a narrow terminal: the terminal makes it fit.
    const auto fit = size.ws_xpixel && picture.width() > size.ws_xpixel ? ",c=" + QByteArray::number(size.ws_col) : QByteArray();
    constexpr int part = 4096;
    printf("\r\x1b[J");
    for (qsizetype at = 0; at < data.size(); at += part)
        printf("\x1b_G%s%sm=%d;%s\x1b\\", at ? "" : "a=T,f=100,q=2", at ? "" : (fit + ",").constData(), at + part < data.size(), data.mid(at, part).constData());
    printf("\n");
    draw();
}
