#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <pthread.h>
#include <string>
#include <time.h>
#include <unistd.h>
#include <vector>

// A name for the calling thread, as top, perf and /proc show it. At most 15
// letters count.
inline void nameThread(const char* name) {
#ifdef __linux__
    pthread_setname_np(pthread_self(), name);
#else
    (void)name;
#endif
}

// With RAY_LOG_FRAMES, where the time of each frame goes on the thread that
// draws it. A step has three figures in milliseconds: how long it took, how
// long the thread worked in it, and how long it was ready to work and waited
// for a core, or "-" where the system does not say. What is left of the first is
// waiting for something else: a lock, a page of memory, the driver or the
// screen. A step that comes several times in a frame counts as one. Without the
// variable a step costs one comparison.
class FrameLog {
  public:
    FrameLog() : m_on(std::getenv("RAY_LOG_FRAMES")) {}
    ~FrameLog() { if (m_queue >= 0) close(m_queue); }
    FrameLog(const FrameLog&) = delete;
    FrameLog& operator=(const FrameLog&) = delete;

    // The step before ends here, and this one begins. The name outlives the frame.
    void step(const char* name) {
        if (!m_on) return;
        const Moment at = now();
        if (m_step) {
            auto& s = stepOf(m_step);
            s.wall += at.wall - m_from.wall, s.worked += at.worked - m_from.worked, s.queued += at.queued - m_from.queued;
        }
        m_step = name;
        m_from = at;
    }
    static int64_t monotonicNs() { return clock(CLOCK_MONOTONIC); }
    // A figure for the line of this frame.
    void count(const char* name, long long value) {
        if (m_on) m_counts += ' ', m_counts += name, m_counts += ' ', m_counts += std::to_string(value);
    }
    // All steps since the last call, then the figures. `at` is the monotonic
    // clock in milliseconds, for a comparison with what else the machine did.
    std::string take() {
        std::string line = " | at " + std::to_string(m_from.wall / 1000000);
        for (const auto& s : m_steps) {
            char text[96], queued[32] = "-";
            if (m_from.queued > 0) std::snprintf(queued, sizeof(queued), "%.2f", s.queued * 1e-6);
            std::snprintf(text, sizeof(text), " %s %.2f/%.2f/%s", s.name, s.wall * 1e-6, s.worked * 1e-6, queued);
            line += text;
        }
        line += " |" + m_counts;
        m_steps.clear(), m_counts.clear();
        return line;
    }
    explicit operator bool() const { return m_on; }

  private:
    struct Moment { int64_t wall = 0, worked = 0, queued = 0; };
    struct Step : Moment { const char* name = nullptr; };
    Step& stepOf(const char* name) {
        for (auto& s : m_steps)
            if (!std::strcmp(s.name, name)) return s;
        m_steps.emplace_back().name = name;
        return m_steps.back();
    }
    static int64_t clock(clockid_t id) {
        timespec t{};
        clock_gettime(id, &t);
        return t.tv_sec * int64_t(1000000000) + t.tv_nsec;
    }
    // How long this thread has waited for a core in all, or 0 if nobody knows.
    // One that has run for a while has always waited a little.
    int64_t waited() {
#ifdef __linux__
        // The file belongs to the thread that opened it, and one thread draws.
        if (m_queue == unopened) m_queue = open("/proc/thread-self/schedstat", O_RDONLY | O_CLOEXEC);
        char text[96];
        const auto size = m_queue < 0 ? -1 : pread(m_queue, text, sizeof(text) - 1, 0);
        if (size > 0) {
            text[size] = 0;
            char* end = nullptr;
            std::strtoll(text, &end, 10);
            return std::strtoll(end, nullptr, 10);
        }
#endif
        return 0;
    }
    // All three belong to one moment only if the thread kept its core meanwhile.
    // Otherwise a wait would count in one step and its duration in the next.
    Moment now() {
        Moment m{0, 0, waited()};
        for (int k = 0; k < 4; ++k) {
            m.wall = clock(CLOCK_MONOTONIC), m.worked = clock(CLOCK_THREAD_CPUTIME_ID);
            const auto after = waited();
            if (after == m.queued) break;
            m.queued = after;
        }
        return m;
    }
    static constexpr int unopened = -2;
    const bool m_on;
    int m_queue = unopened;
    const char* m_step = nullptr;
    Moment m_from;
    std::vector<Step> m_steps;
    std::string m_counts;
};
