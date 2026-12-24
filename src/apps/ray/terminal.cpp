// A terminal with figures, keys and a prompt below the usual messages.
#include "terminal.h"
#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

namespace stats {

// ---- The line

namespace {
bool inside(char c) { return (static_cast<unsigned char>(c) & 0xc0) == 0x80; } // a letter that began before
size_t before(const std::string& s, size_t at) {
    if (at) --at;
    while (at && inside(s[at])) --at;
    return at;
}
size_t after(const std::string& s, size_t at) {
    if (at < s.size()) ++at;
    while (at < s.size() && inside(s[at])) ++at;
    return at;
}
// The columns that the letter at a place takes. The C library would need the
// language of the terminal for this. Rare scripts can still be off by one.
size_t columnsAt(const std::string& s, size_t at) {
    const auto lead = static_cast<unsigned char>(s[at]);
    if (lead < 0xc0) return 1;
    char32_t letter = lead & (lead < 0xe0 ? 0x1f : lead < 0xf0 ? 0x0f : 0x07);
    for (size_t i = at + 1; i < after(s, at); ++i) letter = letter << 6 | (s[i] & 0x3f);
    const auto in = [&](std::initializer_list<std::pair<char32_t, char32_t>> ranges) {
        return std::any_of(ranges.begin(), ranges.end(), [&](const auto& r) { return letter >= r.first && letter <= r.second; });
    };
    // Accents and joiners sit on the letter before them.
    if (in({{0x300, 0x36f}, {0x483, 0x489}, {0x591, 0x5bd}, {0x64b, 0x65f}, {0x1ab0, 0x1aff}, {0x1dc0, 0x1dff}, {0x200b, 0x200f}, {0x20d0, 0x20ff}, {0xfe00, 0xfe0f}, {0xfe20, 0xfe2f}}))
        return 0;
    return in({{0x1100, 0x115f}, {0x231a, 0x231b}, {0x2e80, 0x303e}, {0x3041, 0xa4cf}, {0xa960, 0xa97c}, {0xac00, 0xd7a3}, {0xf900, 0xfaff}, {0xfe30, 0xfe6f}, {0xff00, 0xff60}, {0xffe0, 0xffe6}, {0x1f300, 0x1f64f}, {0x1f680, 0x1f6ff}, {0x1f900, 0x1f9ff}, {0x20000, 0x3fffd}}) ? 2 : 1;
}
constexpr size_t longest = 4096;
} // namespace

void Prompt::recall(int step) {
    if (step > 0 ? back >= history.size() : !back) return;
    if (!back) draft = line;
    back = step > 0 ? back + 1 : back - 1;
    line = back ? history[history.size() - back] : draft;
    at = line.size();
}

void Prompt::key(char final, const std::string& number) {
    if (final == 'A') recall(1);
    if (final == 'B') recall(-1);
    if (final == 'C') at = after(line, at);
    if (final == 'D') at = before(line, at);
    if (final == 'H' || (final == '~' && (number == "1" || number == "7"))) at = 0;
    if (final == 'F' || (final == '~' && (number == "4" || number == "8"))) at = line.size();
    if (final == '~' && number == "3") line.erase(at, after(line, at) - at);
}

std::vector<std::string> Prompt::type(const std::string& bytes) {
    std::vector<std::string> done;
    offers.clear();
    for (const char c : bytes) {
        if (!escape.empty()) {
            const bool begun = escape.size() > 1;
            if (begun || c == '[' || c == 'O') {
                escape += c;
                // Numbers and marks come first, then one letter ends it.
                if (!begun || (c >= 0x20 && c < 0x40 && escape.size() < 32)) continue;
                key(c, escape.substr(2, escape.find_first_of(";~", 2) - 2));
                escape.clear();
                continue;
            }
            escape.clear(); // that was the Esc key alone, and this is the next key
        }
        switch (c) {
        case 0x1b: escape = c; break;
        case '\r':
        case '\n':
            if (!line.empty() && (history.empty() || history.back() != line)) history.push_back(line);
            done.push_back(std::move(line));
            line.clear(), draft.clear(), at = back = 0;
            break;
        case 0x7f:
        case '\b': {
            const auto start = before(line, at);
            line.erase(start, at - start), at = start;
            break;
        }
        case '\t':
            if (complete && at == line.size()) std::tie(line, offers) = complete(line), at = line.size();
            break;
        case 0x01: at = 0; break;                    // Ctrl+A
        case 0x05: at = line.size(); break;          // Ctrl+E
        case 0x15: line.erase(0, at), at = 0; break; // Ctrl+U
        default: {
            const auto byte = static_cast<unsigned char>(c);
            // Control characters can also come as two bytes, c2 80 to c2 9f.
            if (byte >= 0x80 && byte < 0xa0 && at && line[at - 1] == '\xc2') line.erase(--at, 1);
            else if (byte >= 0x20 && line.size() < longest) line.insert(at++, 1, c);
        }
        }
    }
    return done;
}

std::string Prompt::show(int width, bool color) const {
    const std::string sign = "> ", hint = "type a command, or help";
    const size_t most = size_t(std::max(1, width));
    if (most < 5) return "";
    if (line.empty()) {
        const auto rest = hint.substr(1, most - sign.size() - 1);
        return sign + "\x1b[7m" + hint[0] + "\x1b[0m" + (color ? "\x1b[2m" + rest + "\x1b[0m" : rest);
    }
    // The part around the cursor, which has a place of its own behind the line.
    const size_t room = most - sign.size();
    size_t start = at, end = after(line, at), used = at < line.size() ? std::max<size_t>(1, columnsAt(line, at)) : 1;
    if (used > room) return sign;
    while (start && used + columnsAt(line, before(line, start)) <= room) start = before(line, start), used += columnsAt(line, start);
    while (end < line.size() && used + columnsAt(line, end) <= room) used += columnsAt(line, end), end = after(line, end);
    const auto under = at < line.size() ? line.substr(at, after(line, at) - at) : std::string(" ");
    const auto rest = at < line.size() ? after(line, at) : line.size();
    return sign + line.substr(start, at - start) + "\x1b[7m" + under + "\x1b[0m" + line.substr(rest, end - rest);
}

std::vector<std::string> display(const Figures& f, const Keys& keys, const Prompt* prompt, int width, int height, bool color) {
    // The cursor cannot go back up to a line that has scrolled away.
    const size_t most = size_t(std::max(0, height - 1)), below = prompt && most ? 1 : 0;
    auto lines = layout(f, width, color);
    lines.resize(std::min(lines.size(), most - below));
    // Some messages stay in sight above.
    constexpr size_t messages = 4;
    const size_t taken = lines.size() + below + messages;
    if (keys && taken < most)
        for (auto& line : keys(width, int(most - taken), color)) lines.push_back(std::move(line));
    if (below) lines.push_back(prompt->show(width, color));
    return lines;
}

// ---- The terminal

namespace {
std::mutex writing;
volatile std::sig_atomic_t standing = 0; // whether there is a Terminal to clean up after
volatile std::sig_atomic_t drawn = 0;    // lines from the cursor down that are the display
volatile std::sig_atomic_t asking = 0;   // whether the last of them is the prompt
volatile std::sig_atomic_t raw = 0;      // whether keys arrive one by one
termios usual{};                         // how the terminal was before
bool midLine = false;                    // other output has not ended its line yet

void put(int fd, const char* text, size_t size) {
    while (size) {
        const auto n = write(fd, text, size);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return;
        text += n, size -= size_t(n);
    }
}

// Another program, mostly the shell, has the terminal when it is in the
// foreground. A terminal that is not ours to begin with has no foreground.
bool foreground() {
    const auto group = tcgetpgrp(STDOUT_FILENO);
    return group < 0 || group == getpgrp();
}

// Leave the last figures standing, and the cursor below them. Only calls that
// are safe in a signal handler.
void leave() {
    if (!standing) return;
    if (raw && tcgetpgrp(STDIN_FILENO) == getpgrp()) tcsetattr(STDIN_FILENO, TCSANOW, &usual);
    raw = 0;
    if (!foreground()) {
        drawn = 0;
        return;
    }
    for (int left = drawn - asking; left > 0; --left) put(STDOUT_FILENO, "\n", 1);
    if (drawn && asking) put(STDOUT_FILENO, "\r\x1b[J", 4);
    drawn = 0;
    put(STDOUT_FILENO, "\x1b[?25h", 6);
}

constexpr int endings[] = {SIGINT, SIGTERM, SIGHUP, SIGPIPE, SIGQUIT, SIGABRT, SIGSEGV, SIGBUS, SIGFPE, SIGILL};
void ended(int signal) {
    leave();
    raise(signal); // which is back to what it does by default
}

void handle(int signal, void (*handler)(int), int flags) {
    struct sigaction now{};
    now.sa_handler = handler;
    now.sa_flags = flags;
    sigaction(signal, &now, nullptr);
}

// Ctrl+Z. The next figures after fg draw the display again.
void suspended(int signal) {
    const int error = errno;
    leave();
    handle(signal, SIG_DFL, 0);
    raise(signal);
    sigset_t this_one, others;
    sigemptyset(&this_one);
    sigaddset(&this_one, signal);
    pthread_sigmask(SIG_UNBLOCK, &this_one, &others); // stops here
    pthread_sigmask(SIG_SETMASK, &others, nullptr);
    handle(signal, suspended, SA_RESTART);
    errno = error;
}

// Take over a signal that nobody handles, and give it back.
void take(int signal, void (*handler)(int), int flags) {
    struct sigaction now{};
    sigaction(signal, nullptr, &now);
    if (now.sa_handler == SIG_DFL) handle(signal, handler, flags);
}
void release(int signal, void (*handler)(int)) {
    struct sigaction now{};
    sigaction(signal, nullptr, &now);
    if (now.sa_handler == handler) handle(signal, SIG_DFL, 0);
}

#ifdef __GLIBC__
FILE *plainOut = nullptr, *plainErr = nullptr;
int descriptors[2] = {STDOUT_FILENO, STDERR_FILENO};

// Other output takes the place of the display, which comes back below it.
ssize_t passOn(void* to, const char* text, size_t size) {
    std::lock_guard hold(writing);
    if (drawn && foreground()) put(STDOUT_FILENO, "\r\x1b[J", 4);
    drawn = 0;
    put(*static_cast<int*>(to), text, size);
    if (size) midLine = text[size - 1] != '\n';
    return ssize_t(size);
}
FILE* watched(FILE* plain, int which, int buffering) {
    if (!isatty(descriptors[which])) return plain;
    FILE* file = fopencookie(&descriptors[which], "w", {nullptr, passOn, nullptr, nullptr});
    if (!file) return plain;
    std::fflush(plain);
    std::setvbuf(file, nullptr, buffering, BUFSIZ);
    return file;
}
#endif

winsize measure() {
    winsize size{};
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) || !size.ws_col || !size.ws_row) size.ws_col = 80, size.ws_row = 24;
    return size;
}
} // namespace

bool Terminal::possible() {
    const char* term = std::getenv("TERM");
    return isatty(STDOUT_FILENO) && term && std::strcmp(term, "dumb");
}
int Terminal::width() { return isatty(STDOUT_FILENO) ? measure().ws_col : 80; }

Terminal::Terminal(bool wanted, bool typed) : live(wanted && possible()), typing(live && typed && isatty(STDIN_FILENO)) {
    if (!live) return;
#ifdef __GLIBC__
    plainOut = stdout, plainErr = stderr;
    stdout = watched(plainOut, 0, _IOLBF);
    stderr = watched(plainErr, 1, _IONBF);
#endif
    standing = 1;
    for (int signal : endings) take(signal, ended, SA_RESETHAND);
    take(SIGTSTP, suspended, SA_RESTART);
    // In the background a read fails and a write goes through, instead of a stop.
    for (int signal : {SIGTTIN, SIGTTOU}) take(signal, SIG_IGN, 0);
    static const int once = std::atexit(leave);
    (void)once;
}

Terminal::~Terminal() {
    if (!live) return;
#ifdef __GLIBC__
    // The other files stay open, in case somebody still holds on to them.
    std::fflush(stdout);
    std::fflush(stderr);
    stdout = plainOut, stderr = plainErr;
#endif
    std::lock_guard hold(writing);
    leave();
    standing = 0;
    for (int signal : endings) release(signal, ended);
    release(SIGTSTP, suspended);
    for (int signal : {SIGTTIN, SIGTTOU}) release(signal, SIG_IGN);
}

void Terminal::show(const Figures& f) {
    if (!live) {
        std::printf("%s\n", logLine(f).c_str());
        std::fflush(stdout);
        return;
    }
    last = f;
    draw();
}

// Get keys one by one, without the terminal writing them too. Ctrl+C and
// Ctrl+Z stay signals. A shell resets this when it had the terminal meanwhile.
void Terminal::listen() {
    termios now{};
    if (!typing || tcgetpgrp(STDIN_FILENO) != getpgrp() || tcgetattr(STDIN_FILENO, &now)) return;
    if (now.c_lflag & (ICANON | ECHO)) {
        usual = now;
        now.c_lflag &= ~tcflag_t(ICANON | ECHO);
        now.c_cc[VMIN] = 1, now.c_cc[VTIME] = 0;
        raw = !tcsetattr(STDIN_FILENO, TCSANOW, &now);
    }
}

bool Terminal::listening() const { return raw && tcgetpgrp(STDIN_FILENO) == getpgrp(); }

std::vector<std::string> Terminal::read() {
    if (!listening()) return {};
    char bytes[4096];
    const auto n = ::read(STDIN_FILENO, bytes, sizeof(bytes));
    if (!n) typing = false, raw = 0; // nobody is there any more
    if (n <= 0) return {};
    auto lines = prompt.type({bytes, size_t(n)});
    if (!prompt.offers.empty()) {
        std::string names;
        for (const auto& name : prompt.offers) names += (names.empty() ? "" : "  ") + name;
        std::printf("%s\n", names.c_str());
    }
    draw();
    return lines;
}

void Terminal::draw() {
    std::lock_guard hold(writing);
    if (!foreground()) {
        drawn = 0;
        return;
    }
    listen();
    const char* plain = std::getenv("NO_COLOR");
    const auto size = measure();
    const bool ask = listening();
    const auto lines = display(last, keys, ask ? &prompt : nullptr, size.ws_col, size.ws_row, !(plain && *plain));
    const auto text = (midLine ? "\n\x1b[?25l" : "\x1b[?25l") + redraw(lines);
    midLine = false;
    put(STDOUT_FILENO, text.data(), text.size());
    drawn = int(lines.size());
    asking = ask && drawn;
}
} // namespace stats
