// The display with a prompt, driven through a pseudo-terminal: typing, the ways
// out, Ctrl+Z and fg, and a start in the background. Needs no window.
#include "../src/apps/ray/console.h"
#include "screen.h"
#include <QCoreApplication>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <functional>
#include <poll.h>
#include <pty.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>
using namespace stats;

#define CHECK(expr)                                                              \
    do {                                                                         \
        if (!(expr)) return fprintf(stderr, "Failed at line %d: %s\n", __LINE__, #expr), 1; \
    } while (0)

namespace {
Figures some() {
    Figures f;
    f.fps = 58.9, f.frameMs = 16.7, f.gpuMs = 9.8, f.ram = 1 << 30, f.cpu = 214, f.threads = 61;
    return f;
}
// A landscape has the most to show.
Figures many() {
    auto f = some();
    f.slowestMs = 24.1, f.passes = {{"trees", .31}, {"field", 1.2}, {"air", .44}, {"camera", 3.05}, {"edges", .01}, {"sunrays", 1.12}, {"find", .52}, {"light", .9}, {"draw", 1.61}, {"resolve", .24}, {"smooth", .4}};
    f.splats = 1234567, f.splatPixels = .61, f.splatPlants = 8421, f.treePlants = 5120, f.treeMeshes = 5640;
    f.ground = 412, f.forest = 388, f.sky = 96, f.waiting = 12, f.busy = 3, f.workers = 24;
    f.pixelRays = 212004, f.splatRays = 400120, f.rayBudget = 524288, f.vram = 3328599654, f.vramBudget = 16320875724;
    f.spot = Spot{43.6907387, -10.0435876, 500.06, 336.21};
    return f;
}
commands::Here scene(bool walking = false) {
    commands::Here here;
    here.landscape = here.land = here.levels = true, here.walking = walking;
    return here;
}

// ---- The program in the terminal, as main() runs it but without a window

int program(bool typing) {
    int count = 1;
    char name[] = "terminal_test", *arguments[] = {name, nullptr};
    QCoreApplication app(count, arguments);
    Console console(true, typing);
    console.figures = [](Figures& to) { to = some(); };
    console.here = [] { return scene(); };
    bool away = false; // after a goto, until the camera is there
    console.waiting = [&] { return away; };
    console.run = [&](const QString& line) -> QString {
        if (line == "end") { // once the display is back
            QTimer::singleShot(700, [] { QCoreApplication::exit(7); });
            return {};
        }
        const auto [args, error] = commands::parse(line);
        if (!error.isEmpty()) return error;
        if (args[0] == "fly") std::exit(3);
        if (args[0] == "reset") std::abort();
        if (args[0] == "clear") fprintf(stderr, "somebody has to read this\n");
        printf("ran %s\n", qPrintable(line));
        if (args[0] == "goto") {
            away = true;
            QTimer::singleShot(300, [&] { printf("arrived\n"), away = false, console.work(); });
        }
        return {};
    };
    printf("Scene loaded\n");
    return app.exec();
}

// ---- A shell with one job

pid_t start(bool front) {
    const pid_t job = fork();
    if (!job) {
        setpgid(0, 0);
        if (front) tcsetpgrp(STDIN_FILENO, getpgrp()); // the signal for that is ignored here
        signal(SIGTTOU, SIG_DFL);
        signal(SIGTTIN, SIG_DFL);
        _exit(program(true));
    }
    setpgid(job, job);
    return job;
}
void say(const char* text) { (void)!write(STDOUT_FILENO, text, strlen(text)); }
bool cooked() {
    termios now{};
    return !tcgetattr(STDIN_FILENO, &now) && (now.c_lflag & (ICANON | ECHO)) == (ICANON | ECHO);
}
int shell(bool background) {
    signal(SIGTTOU, SIG_IGN);
    termios strict{};
    tcgetattr(STDIN_FILENO, &strict);
    strict.c_lflag |= TOSTOP; // even writing stops a job in the background now
    tcsetattr(STDIN_FILENO, TCSANOW, &strict);
    const auto front = [&](pid_t group) { tcsetpgrp(STDIN_FILENO, group); };
    int status = 0;
    const pid_t job = start(!background);
    if (background) {
        usleep(700000);
        if (waitpid(job, &status, WUNTRACED | WNOHANG)) return say("job stopped\n"), 1;
        say(cooked() ? "shell still has its terminal\n" : "job took the terminal\n");
        front(job);
    }
    // Ctrl+Z, then the shell has the terminal, then fg
    waitpid(job, &status, WUNTRACED);
    if (WIFSTOPPED(status)) {
        front(getpgrp());
        say(cooked() ? "stopped, all well\n" : "stopped, terminal broken\n");
        usleep(300000);
        front(job);
        kill(-job, SIGCONT);
        waitpid(job, &status, WUNTRACED);
    }
    front(getpgrp());
    say(cooked() ? "over, all well\n" : "over, terminal broken\n");
    usleep(200000);
    return WIFEXITED(status) ? WEXITSTATUS(status) : 100 + WTERMSIG(status);
}

// ---- The person in front of it

struct Person {
    int master = -1;
    pid_t child = 0;
    std::string received;
    Screen screen;
    Person(int width, int height, const std::function<int()>& run) : screen(size_t(width), size_t(height)) {
        winsize size{};
        size.ws_col = static_cast<unsigned short>(width), size.ws_row = static_cast<unsigned short>(height);
        child = forkpty(&master, nullptr, nullptr, &size);
        if (!child) {
            prctl(PR_SET_DUMPABLE, 0); // the crashes are meant, so nobody needs to keep them
            setenv("TERM", "xterm", 1);
            unsetenv("NO_COLOR");
            _exit(run());
        }
    }
    ~Person() {
        if (child > 0) kill(child, SIGKILL), waitpid(child, nullptr, 0);
        close(master);
    }
    bool more(int ms) {
        pollfd output{master, POLLIN, 0};
        if (poll(&output, 1, ms) != 1) return false;
        char bytes[4096];
        const auto n = ::read(master, bytes, sizeof(bytes));
        if (n <= 0) return false;
        received.append(bytes, size_t(n));
        screen.write({bytes, size_t(n)});
        return true;
    }
    bool until(const std::function<bool()>& there, int ms = 5000) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        while (!there()) {
            if (std::chrono::steady_clock::now() > end) return fprintf(stderr, "Waited in vain. The screen:\n%s", screen.all().c_str()), false;
            more(20);
        }
        return true;
    }
    bool shows(const std::string& text) const { return screen.all().find(text) != std::string::npos; }
    bool sees(const std::string& text) {
        return until([&] { return shows(text); }) || (fprintf(stderr, "Expected: %s\n", text.c_str()), false);
    }
    void type(const std::string& text) { (void)!::write(master, text.data(), text.size()); }
    bool raw() const {
        termios now{};
        return !tcgetattr(master, &now) && !(now.c_lflag & (ICANON | ECHO));
    }
    // How it ended: the exit code, or 100 and the signal.
    int ended() {
        int status = 0;
        for (int i = 0; i < 1000; ++i) {
            if (!more(10)) usleep(10000); // which returns at once when the other side is gone
            if (waitpid(child, &status, WNOHANG) == child) {
                while (more(20)) {}
                child = 0;
                return WIFEXITED(status) ? WEXITSTATUS(status) : 100 + WTERMSIG(status);
            }
        }
        return -1;
    }
    // The prompt is the last thing on the screen, below keys and figures.
    bool complete(const std::string& prompt) {
        return until([&] {
            size_t last = screen.height;
            while (last && screen.line(last - 1).empty()) --last;
            return last > 2 && screen.line(last - 1) == prompt && shows("58.9 fps") && !screen.cursor && !screen.strange && !screen.wide;
        });
    }
};

std::string type(Prompt& p, const std::string& bytes) {
    std::string done;
    for (const auto& line : p.type(bytes)) done += line + "|";
    return done;
}
} // namespace

int main(int argc, char** argv) {
    signal(SIGPIPE, SIG_IGN);

    // The line itself, without a terminal.
    {
        Prompt p;
        p.complete = commands::complete;
        CHECK(type(p, "wolk\x7f\x7f\x7f" "alk on").empty() && p.text() == "walk on");
        CHECK(type(p, "\n") == "walk on|" && p.text().empty());
        CHECK(type(p, "help\nfly\nfly\nunfinished").size() == 13 && p.type("\x1b[A").empty() && p.text() == "fly");
        type(p, "\x1b[A\x1b[A\x1b[A\x1b[A"); // the oldest stays
        CHECK(p.text() == "walk on");
        type(p, "\x1b[B\x1bOB\x1b[B\x1b[B");
        CHECK(p.text() == "unfinished");
        type(p, "\x15" "ac\x1b[Db\x1b[C\x1b[Cd\x01" "0\x05" "9");
        CHECK(p.text() == "0abcd9");
        type(p, "\x1b"), type(p, "["), type(p, "D"), type(p, "\x1b[3~"); // a sequence in pieces
        CHECK(p.text() == "0abcd");
        type(p, "\x1b[D\x1b[D\x15");
        CHECK(p.text() == "cd");
        type(p, "\x05\x15" "a\u00e4\u00f6\x7f\x1b[D\x1b[Db\x1b[1;5Cx"); // letters of two bytes, and a key with Ctrl
        CHECK(p.text() == "baxä");
        type(p, "\x05\x15" "expo\t");
        CHECK(p.text() == "expo" && p.offers == (std::vector<std::string>{"exposure", "export-ply"}));
        // Esc alone does nothing, and the key after it counts.
        CHECK(type(p, "\x1b" "s").empty() && p.text() == "expos");
        CHECK(type(p, "\x1b\x1b[D\x1b\x7f").empty() && p.text() == "exps");
        CHECK(type(p, "\x05\x15" "fly\x1b\n") == "fly|" && p.text().empty());
        type(p, "expo");
        type(p, "s\t-1");
        CHECK(p.text() == "exposure -1" && p.offers.empty());
        // Control characters of two bytes stay out too, also in pieces.
        type(p, "\x05\x15" "fly\u009b2J\xc2"), type(p, "\x85" "\u00a0\u00c2");
        CHECK(p.text() == "fly2J\u00a0\u00c2");
        // Wide letters take two columns, and accents of their own none.
        for (int width = 5; width < 60; ++width)
            for (int steps = 0; steps < 32; ++steps) {
                Prompt q;
                for (int i = 0; i < 15; ++i) q.type("\u5c71e\u0301");
                for (int i = 0; i < steps; ++i) q.type("\x1b[D");
                const auto shown = plain(q.show(width, true));
                size_t taken = 0;
                for (size_t i = 0; i < shown.size(); ++i) taken += shown.compare(i, 3, "\u5c71") == 0 ? 2 : (shown[i] & 0x80) ? 0 : 1;
                CHECK(taken <= size_t(width) && taken + 3 >= std::min<size_t>(width, 47 - (steps ? 1 : 0)));
            }
        for (int width = 1; width < 60; ++width)
            for (int steps = 0; steps < 45; ++steps) {
                Prompt q;
                q.type("save-image a-long-name-for-a-picture.png");
                for (int i = 0; i < steps; ++i) q.type("\x1b[D");
                CHECK(plain(q.show(width, true)).size() <= size_t(width) && plain(Prompt().show(width, true)).size() <= size_t(width));
                CHECK(width < 5 || q.show(width, true).find("\x1b[7m") != std::string::npos);
            }
    }

    // Who gets the display without asking: a person at a terminal, and no script.
    CHECK(Console::mode("", true, false) == "live" && Console::mode("", true, true) == "off" && Console::mode("", false, false) == "off");
    for (const char* asked : {"live", "log", "off"})
        for (int i = 0; i < 4; ++i) CHECK(Console::mode(asked, i & 1, i & 2) == asked);

    // Everything together fits any terminal, and the prompt is there from two lines on.
    {
        const Keys keys = [](int width, int height, bool color) { return commands::keyBlock(scene(), width, height, color); };
        Prompt p;
        for (int width : {20, 80, 200})
            for (int height = 1; height < 60; ++height) {
                const auto lines = display(height % 2 ? some() : many(), keys, &p, width, height, false);
                CHECK(lines.size() < size_t(std::max(2, height)) && (height < 2 || plain(lines.back()).rfind("> t", 0) == 0));
                for (const auto& l : lines) CHECK(plain(l).size() <= size_t(width));
            }
        CHECK(display(some(), keys, nullptr, 80, 40, false).back().rfind("window", 0) == 0);
        if (argc > 3 && !strcmp(argv[1], "--show")) { // for people: terminal_test --show 80 24 [walking]
            const Keys here = [&](int width, int height, bool color) { return commands::keyBlock(scene(argc > 4), width, height, color); };
            for (const auto& l : display(many(), here, &p, atoi(argv[2]), atoi(argv[3]), false)) printf("%s\n", plain(l).c_str());
            return 0;
        }
    }

    // On a planet the display says where the camera is, and offers its address.
    {
        auto here = scene();
        const auto all = [&](const Figures& f) {
            const Keys keys = [&](int width, int height, bool color) { return commands::keyBlock(here, width, height, color); };
            std::string text;
            for (const auto& l : display(f, keys, nullptr, 80, 60, false)) text += l + "\n";
            return text;
        };
        CHECK(all(some()).find("place ") == std::string::npos && all(some()).find("F3 copy address") == std::string::npos);
        here.planet = true;
        CHECK(all(many()).find("\nplace    lat 43.69074    lon -10.04359   height 500.1 m  336.2 m above ground\n") != std::string::npos);
        CHECK(all(many()).find("F3 copy address") != std::string::npos);
    }

    // Type, and see the answer above the display.
    {
        Person p(80, 24, [] { return program(true); });
        CHECK(p.complete("> type a command, or help") && p.raw() && p.shows("Scene loaded") && p.shows("F10 automatic exposure"));
        p.type("exposure -1");
        CHECK(p.complete("> exposure -1"));
        p.type("\r");
        CHECK(p.sees("> exposure -1\nran exposure -1") && p.complete("> type a command, or help"));
        p.type("exposure 99\n");
        CHECK(p.sees("STOPS must be a number from -10 to 16.") && p.complete("> type a command, or help"));
        p.type("\x1b[A\x7f\x7f" "2");
        CHECK(p.complete("> exposure 2"));
        p.type("\n");
        CHECK(p.sees("ran exposure 2"));
        p.type("spla\t\t");
        CHECK(p.sees("splat-count  splat-size  splat-geometry") && p.complete("> splat-"));
        p.type("\x15scene meadow\t");
        CHECK(p.complete("> scene cornell-meadow"));
        p.type("\x15help walk\n");
        CHECK(p.sees("Example: walk on") && p.complete("> type a command, or help"));
        p.type("goto 1,2,3\nwalk on\nwalk off\n"); // pasted, so what follows waits
        CHECK(p.sees("ran goto 1,2,3\narrived\n> walk on\nran walk on\n> walk off\nran walk off") && p.complete("> type a command, or help"));
        p.type("end\n");
        CHECK(p.ended() == 7 && !p.raw() && p.screen.cursor && p.shows(" threads") && !p.shows("> type"));
    }

    // Every way out gives the terminal back: the end, exit(), a crash, Ctrl+C and signals.
    {
        struct Way {
            const char* typed;
            int signal, code;
        };
        for (const auto& [typed, sent, code] : {Way{"fly\n", 0, 3}, {"reset\n", 0, 100 + SIGABRT}, {"\x03", 0, 100 + SIGINT}, {"\x1c", 0, 100 + SIGQUIT}, {"", SIGTERM, 100 + SIGTERM}, {"", SIGHUP, 100 + SIGHUP}, {"", SIGSEGV, 100 + SIGSEGV}, {"", SIGBUS, 100 + SIGBUS}}) {
            Person p(80, 30, [] { return program(true); });
            CHECK(p.complete("> type a command, or help") && p.raw());
            p.type(typed);
            if (sent) kill(p.child, sent);
            const int how = p.ended();
            if (how != code || p.raw() || !p.screen.cursor) return fprintf(stderr, "After signal %d or \"%s\": ended with %d, raw %d, cursor %d\n", sent, typed, how, p.raw(), p.screen.cursor), 1;
        }
    }

    // Messages may go to a program that has ended, as in `ray 2> >(head -1)`.
    {
        Person p(80, 30, [] {
            signal(SIGPIPE, SIG_DFL);
            int ends[2];
            if (pipe(ends) || dup2(ends[1], STDERR_FILENO) < 0) return 1;
            close(ends[0]), close(ends[1]);
            return program(true);
        });
        CHECK(p.complete("> type a command, or help") && p.raw());
        p.type("clear\n");
        CHECK(p.ended() == 100 + SIGPIPE && !p.raw() && p.screen.cursor);
    }

    // Ctrl+Z gives the terminal to the shell, and fg takes it back.
    {
        Person p(80, 30, [] { return shell(false); });
        CHECK(p.complete("> type a command, or help") && p.raw());
        p.type("walk");
        CHECK(p.complete("> walk"));
        p.type("\x1a");
        CHECK(p.sees("stopped, all well") && p.screen.cursor);
        CHECK(p.complete("> walk") && p.raw()); // the line is still there
        p.type(" on\n");
        CHECK(p.sees("ran walk on"));
        p.type("\x03");
        CHECK(p.sees("over, all well") && p.ended() == 100 + SIGINT && p.screen.cursor);
    }

    // In the background it only passes messages on, and is not stopped.
    {
        Person p(80, 30, [] { return shell(true); });
        CHECK(p.sees("shell still has its terminal") && p.shows("Scene loaded"));
        CHECK(p.received.substr(0, p.received.find("shell still")).find('\x1b') == std::string::npos);
        CHECK(p.complete("> type a command, or help") && p.raw());
        p.type("end\n");
        CHECK(p.sees("over, all well") && p.ended() == 7);
    }

    // Without a prompt, as with --control-stdin, the keyboard stays as it was.
    {
        Person p(80, 40, [] { return program(false); });
        CHECK(p.sees("Esc quit") && !p.raw() && !p.shows("type a command"));
        kill(p.child, SIGTERM);
        CHECK(p.ended() == 100 + SIGTERM);
    }

    // A pipe gets figures as lines, without any codes.
    {
        int ends[2];
        CHECK(!pipe(ends));
        const pid_t child = fork();
        if (!child) {
            dup2(ends[1], STDOUT_FILENO);
            Terminal terminal(true, true);
            terminal.show(some());
            _exit(terminal.listening() || Terminal::possible());
        }
        close(ends[1]);
        std::string text;
        char bytes[1000];
        for (ssize_t n; (n = ::read(ends[0], bytes, sizeof(bytes))) > 0;) text.append(bytes, size_t(n));
        int status = 1;
        waitpid(child, &status, 0);
        CHECK(!status && text.rfind("stats time 0.0 fps 58.9 ", 0) == 0 && text.find('\x1b') == std::string::npos && text.back() == '\n');
    }
    return 0;
}
