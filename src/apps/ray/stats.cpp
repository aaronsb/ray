// Figures of performance as text, and the terminal that shows them.
#include "stats.h"
#include <algorithm>
#include <cerrno>
#include <charconv>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <sstream>
#include <sys/ioctl.h>
#include <unistd.h>

namespace stats {
namespace {
// Always with a point, whatever the language of the desktop.
std::string fixed(double v, int digits) {
    char text[64];
    const auto end = std::to_chars(text, text + sizeof(text), v, std::chars_format::fixed, digits);
    return end.ec == std::errc() ? std::string(text, end.ptr) : "-";
}
std::string grouped(uint64_t v) {
    auto text = std::to_string(v);
    for (int at = int(text.size()) - 3; at > 0; at -= 3) text.insert(size_t(at), ",");
    return text;
}
std::string gib(uint64_t bytes) { return fixed(double(bytes) / (1 << 30), 1); }

std::string whole(const char* path) {
    std::ifstream file(path);
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}
} // namespace

// ---- What a frame notes

void Frames::pass(const char* name, double ms) {
    const auto found = std::find_if(passes.begin(), passes.end(), [&](const auto& p) { return !std::strcmp(p.first, name); });
    if (found == passes.end()) passes.push_back({name, ms});
    else found->second += ms;
}

void Frames::rays(std::optional<uint64_t> pixels, uint64_t splats) {
    pixelRays = std::max(pixelRays, pixels); // nothing is less than any number
    splatRays = std::max(splatRays, std::optional(splats));
}

void Frames::take(Figures& to) {
    const auto now = Clock::now();
    const double seconds = std::chrono::duration<double>(now - since).count();
    since = now;
    to.fps = seconds > 0 ? count / seconds : 0;
    if (!times.empty()) {
        std::sort(times.begin(), times.end());
        const auto half = times.size() / 2;
        to.frameMs = times.size() % 2 ? times[half] : (times[half - 1] + times[half]) / 2;
        to.slowestMs = times.back();
    }
    if (gpuCount) {
        to.gpuMs = gpuSum / gpuCount;
        for (const auto& [name, ms] : passes) to.passes.push_back({name, ms / gpuCount});
    }
    to.pixelRays = pixelRays, to.splatRays = splatRays;
    count = gpuCount = 0, gpuSum = 0;
    times.clear(), passes.clear(), pixelRays.reset(), splatRays.reset();
}

// ---- The process

void Process::status(const std::string& text, Figures& to) {
    std::istringstream lines(text);
    for (std::string line; std::getline(lines, line);) {
        unsigned long long n;
        if (std::sscanf(line.c_str(), "VmRSS: %llu kB", &n) == 1) to.ram = n * 1024;
        if (std::sscanf(line.c_str(), "Threads: %llu", &n) == 1) to.threads = n;
    }
}

std::optional<uint64_t> Process::ticks(const std::string& text) {
    // The name of the program may hold spaces and brackets itself.
    const auto name = text.rfind(')');
    unsigned long long user, system;
    if (name == std::string::npos ||
        std::sscanf(text.c_str() + name + 1, " %*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %llu %llu", &user, &system) != 2) return {};
    return user + system;
}

void Process::read(Figures& to) {
    status(whole("/proc/self/status"), to);
    const auto used = ticks(whole("/proc/self/stat"));
    const auto now = std::chrono::steady_clock::now();
    const double seconds = std::chrono::duration<double>(now - at).count();
    if (used && before && seconds > 0) to.cpu = 100. * double(*used - *before) / double(sysconf(_SC_CLK_TCK)) / seconds;
    before = used, at = now;
}

// ---- As text

std::string logLine(const Figures& f) {
    std::string line = "stats time " + fixed(f.seconds, 1);
    const auto real = [&](const std::string& key, const std::optional<double>& v, int digits) {
        if (v) line += " " + key + " " + fixed(*v, digits);
    };
    const auto count = [&](const char* key, const std::optional<uint64_t>& v, uint64_t unit = 1) {
        if (v) line += std::string(" ") + key + " " + std::to_string(*v / unit);
    };
    real("fps", f.fps, 1), real("frame-ms", f.frameMs, 2), real("slowest-ms", f.slowestMs, 2), real("gpu-ms", f.gpuMs, 2);
    for (const auto& [name, ms] : f.passes) real("gpu-" + name, ms, 2);
    count("splats", f.splats), real("splat-px", f.splatPixels, 2), count("splat-plants", f.splatPlants);
    count("splats-placed", f.splatsPlaced), count("splats-loaded", f.splatsLoaded);
    count("tree-plants", f.treePlants), count("tree-meshes", f.treeMeshes);
    count("ground", f.ground), count("forest", f.forest), count("sky", f.sky), count("waiting", f.waiting);
    count("busy", f.busy), count("workers", f.workers);
    count("lamps", f.lamps), count("lit-ground", f.litGround);
    count("pixel-rays", f.pixelRays), count("splat-rays", f.splatRays), count("ray-budget", f.rayBudget);
    count("vram-mib", f.vram, 1 << 20), count("vram-budget-mib", f.vramBudget, 1 << 20), count("ram-mib", f.ram, 1 << 20);
    real("cpu", f.cpu, 0), count("threads", f.threads);
    return line;
}

std::vector<std::string> layout(const Figures& f, int width, bool color) {
    struct Part {
        std::string text;
        bool warn = false;
    };
    // Parts start at fixed columns, so they stay in place while numbers change.
    constexpr size_t indent = 9, cell = 16;
    const size_t most = size_t(std::max(1, width));
    std::vector<std::string> lines;
    const auto row = [&](const std::string& label, const std::vector<Part>& parts) {
        if (parts.empty()) return;
        std::string line;
        size_t used = 0; // columns, without the codes for color
        const auto put = [&](std::string text, const char* code) {
            text.resize(std::min(text.size(), most - used));
            used += text.size();
            line += color && code && !text.empty() ? code + text + "\x1b[0m" : text;
        };
        put(label, "\x1b[36m");
        size_t at = indent;
        for (const auto& p : parts) {
            if (at > indent && at + p.text.size() > most) {
                lines.push_back(std::move(line));
                line.clear(), used = 0, at = indent;
            }
            put(std::string(at - std::min(at, used), ' '), nullptr);
            put(p.text, p.warn ? "\x1b[33m" : nullptr);
            at += (p.text.size() + 2 + cell - 1) / cell * cell;
        }
        lines.push_back(std::move(line));
    };
    std::vector<Part> parts;
    const auto count = [&](const std::optional<uint64_t>& v, const char* what, bool warn = false) {
        if (v) parts.push_back({grouped(*v) + what, warn});
    };
    const auto done = [&](const char* label) { row(label, parts), parts.clear(); };

    if (f.fps && *f.fps > 0) parts.push_back({fixed(*f.fps, 1) + " fps"});
    else if (f.fps) parts.push_back({"at rest"});
    if (f.frameMs) parts.push_back({"median " + fixed(*f.frameMs, 1) + " ms"});
    if (f.slowestMs) parts.push_back({"slowest " + fixed(*f.slowestMs, 1) + " ms"});
    done("frames");
    if (f.gpuMs) parts.push_back({fixed(*f.gpuMs, 2) + " ms"});
    for (const auto& [name, ms] : f.passes) parts.push_back({name + " " + fixed(ms, 2)});
    done("GPU");
    count(f.splats, " drawn");
    if (f.splatPixels) parts.push_back({fixed(*f.splatPixels, 2) + " px wide"});
    count(f.splatPlants, " plants"), count(f.splatsPlaced, " placed on meshes"), count(f.splatsLoaded, " in the scene");
    done("splats");
    count(f.treePlants, " plants"), count(f.treeMeshes, " meshes in all");
    done("ray tree");
    count(f.ground, " ground"), count(f.forest, " forest"), count(f.sky, " sky"), count(f.waiting, " waiting");
    done("tiles");
    if (f.busy && f.workers) parts.push_back({grouped(*f.busy) + " of " + grouped(*f.workers) + " busy"});
    done("workers");
    count(f.lamps, " lamps"), count(f.litGround, " pieces of lit ground");
    done("light");
    // Rays that do not fit are not sent.
    if (f.rayBudget) {
        count(f.pixelRays, " for pixels", f.pixelRays > f.rayBudget), count(f.splatRays, " for splats", f.splatRays > f.rayBudget);
        if (!parts.empty()) count(f.rayBudget, " fit in each");
    }
    done("shadows");
    if (f.vram && f.vramBudget) parts.push_back({"VRAM " + gib(*f.vram) + " of " + gib(*f.vramBudget) + " GiB", *f.vram > *f.vramBudget / 10 * 9});
    if (f.ram) parts.push_back({"RAM " + gib(*f.ram) + " GiB"});
    done("memory");
    if (f.cpu) parts.push_back({"CPU " + fixed(*f.cpu, 0) + " %"});
    count(f.threads, " threads");
    done("process");
    return lines;
}

std::string redraw(const std::vector<std::string>& lines) {
    std::string text = "\r";
    for (const auto& line : lines) text += "\x1b[2K" + line + "\n";
    text += "\x1b[J";
    if (!lines.empty()) text += "\x1b[" + std::to_string(lines.size()) + "A";
    return text;
}

// ---- The terminal

namespace {
std::mutex writing;
volatile std::sig_atomic_t drawn = 0; // lines from the cursor down that are the display
bool midLine = false;                 // other output has not ended its line yet

void put(int fd, const char* text, size_t size) {
    while (size) {
        const auto n = write(fd, text, size);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return;
        text += n, size -= size_t(n);
    }
}

// Leave the last figures standing, and the cursor below them. Only calls that
// are safe in a signal handler.
void leave() {
    for (int left = drawn; left > 0; --left) put(STDOUT_FILENO, "\n", 1);
    drawn = 0;
    put(STDOUT_FILENO, "\x1b[?25h", 6);
}

constexpr int endings[] = {SIGINT, SIGTERM, SIGHUP, SIGQUIT, SIGABRT, SIGSEGV};
void ended(int signal) {
    leave();
    raise(signal); // which is back to what it does by default
}

#ifdef __GLIBC__
FILE *plainOut = nullptr, *plainErr = nullptr;
int descriptors[2] = {STDOUT_FILENO, STDERR_FILENO};

// Other output takes the place of the display, which comes back below it.
ssize_t passOn(void* to, const char* text, size_t size) {
    std::lock_guard hold(writing);
    if (drawn) put(STDOUT_FILENO, "\r\x1b[J", 4);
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
} // namespace

Terminal::Terminal(bool wanted) : live(wanted && isatty(STDOUT_FILENO)) {
    const char* term = std::getenv("TERM");
    if (!term || !std::strcmp(term, "dumb")) live = false;
    if (!live) return;
#ifdef __GLIBC__
    plainOut = stdout, plainErr = stderr;
    stdout = watched(plainOut, 0, _IOLBF);
    stderr = watched(plainErr, 1, _IONBF);
#endif
    for (int signal : endings) {
        struct sigaction now{}, before{};
        now.sa_handler = ended;
        now.sa_flags = SA_RESETHAND;
        sigaction(signal, nullptr, &before);
        if (before.sa_handler == SIG_DFL) sigaction(signal, &now, nullptr);
    }
}

Terminal::~Terminal() {
    if (!live) return;
#ifdef __GLIBC__
    // The other files stay open, in case somebody still holds on to them.
    std::fflush(stdout);
    std::fflush(stderr);
    stdout = plainOut, stderr = plainErr;
#endif
    for (int signal : endings) {
        struct sigaction now{};
        sigaction(signal, nullptr, &now);
        if (now.sa_handler == ended) std::signal(signal, SIG_DFL);
    }
    std::lock_guard hold(writing);
    leave();
}

void Terminal::show(const Figures& f) {
    if (!live) {
        std::printf("%s\n", logLine(f).c_str());
        std::fflush(stdout);
        return;
    }
    winsize size{};
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) || !size.ws_col || !size.ws_row) size.ws_col = 80, size.ws_row = 24;
    const char* plain = std::getenv("NO_COLOR");
    auto lines = layout(f, size.ws_col, !(plain && *plain));
    // The cursor cannot go back up to a line that has scrolled away.
    lines.resize(std::min(lines.size(), size_t(size.ws_row - 1)));
    std::lock_guard hold(writing);
    const auto text = (midLine ? "\n\x1b[?25l" : "\x1b[?25l") + redraw(lines);
    midLine = false;
    put(STDOUT_FILENO, text.data(), text.size());
    drawn = int(lines.size());
}
} // namespace stats
