// The three figures of RAY_LOG_FRAMES: a step that sleeps takes long and works
// little, one that works does both. Busy machines make steps longer, so nothing
// is checked from above that they could break.
#include "../src/apps/ray/frame_log.h"

#include <array>
#include <chrono>
#include <cstring>
#include <thread>

int main() {
    int bad = 0;
    const auto check = [&](bool ok, const char* what, const std::string& line) {
        if (!ok) printf("wrong: %s in \"%s\"\n", what, line.c_str()), ++bad;
    };
    const auto figures = [](const std::string& line, const char* step) {
        double took = -1, worked = -1, queued = -1;
        if (const auto at = line.find(step); at != std::string::npos) sscanf(line.c_str() + at + strlen(step), " %lf/%lf/%lf", &took, &worked, &queued);
        return std::array{took, worked, queued};
    };
    unsetenv("RAY_LOG_FRAMES");
    {
        FrameLog off;
        off.step("one"), off.step("two"), off.count("tiles", 3);
        const auto line = off.take();
        check(!off && line.find("one") == std::string::npos && line.find("tiles") == std::string::npos, "a step without the variable", line);
    }
    setenv("RAY_LOG_FRAMES", "1", 1);
    FrameLog log;
    log.step("sleeps");
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    log.step("works");
    const auto cpu = [] { timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); return t.tv_sec * 1e3 + t.tv_nsec * 1e-6; };
    for (const double until = cpu() + 30; cpu() < until;);
    log.step("next");
    log.count("tiles", 3);
    const auto line = log.take();
    const auto sleeps = figures(line, "sleeps"), works = figures(line, "works");
    check(sleeps[0] >= 29 && sleeps[1] < 15, "sleeping", line);
    check(works[0] >= 29 && works[1] >= 29 && works[1] <= works[0] + 1, "working", line);
    // Where the system does not count it there is a "-", which reads as -1 here.
    check((sleeps[2] >= 0) == (works[2] >= 0) && works[1] + works[2] <= works[0] + 1, "the wait for a core", line);
    check(line.find("next") == std::string::npos, "a step that has not ended", line);
    check(line.find(" tiles 3") != std::string::npos, "a figure", line);
    check(log.take().find("works") == std::string::npos, "the last line", line);
    // A step that comes again adds to the first, and the line stays short.
    for (int k = 0; k < 50; ++k) {
        log.step("again");
        std::this_thread::sleep_for(std::chrono::microseconds(200));
        log.step("other");
    }
    log.step("next");
    const auto many = log.take();
    check(many.find("again") == many.rfind("again") && figures(many, "again")[0] >= 9, "a step that comes many times", many);
    printf("%s\n", line.c_str());
    return bad != 0;
}
