#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <pthread.h>
#include <string>
#include <time.h>
#include <unistd.h>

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
// for a core. What is left of the first is waiting for something else: a
// lock, a page of memory, the driver or the screen. Without the variable a step
// costs one comparison.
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
            char text[96];
            std::snprintf(text, sizeof(text), " %s %.2f/%.2f/%.2f", m_step, (at.wall - m_from.wall) * 1e-6, (at.worked - m_from.worked) * 1e-6, (at.queued - m_from.queued) * 1e-6);
            m_steps += text;
        }
        m_step = name;
        m_from = at;
    }
    // A figure for the line of this frame.
    void count(const char* name, long long value) {
        if (m_on) m_counts += ' ', m_counts += name, m_counts += ' ', m_counts += std::to_string(value);
    }
    // All steps since the last call, then the figures. `at` is the monotonic
    // clock in milliseconds, for a comparison with what else the machine did.
    std::string take() {
        std::string line = " | at " + std::to_string(m_from.wall / 1000000) + m_steps + " |" + m_counts;
        m_steps.clear(), m_counts.clear();
        return line;
    }
    explicit operator bool() const { return m_on; }

  private:
    struct Moment { int64_t wall = 0, worked = 0, queued = 0; };
    static int64_t clock(clockid_t id) {
        timespec t{};
        clock_gettime(id, &t);
        return t.tv_sec * int64_t(1000000000) + t.tv_nsec;
    }
    Moment now() {
        Moment m{clock(CLOCK_MONOTONIC), clock(CLOCK_THREAD_CPUTIME_ID), 0};
#ifdef __linux__
        // The file belongs to the thread that opened it, and one thread draws.
        if (m_queue == unopened) m_queue = open("/proc/thread-self/schedstat", O_RDONLY | O_CLOEXEC);
        char text[96];
        const auto size = m_queue < 0 ? -1 : pread(m_queue, text, sizeof(text) - 1, 0);
        if (size > 0) {
            text[size] = 0;
            char* end = nullptr;
            std::strtoll(text, &end, 10);
            m.queued = std::strtoll(end, nullptr, 10);
        }
#endif
        return m;
    }
    static constexpr int unopened = -2;
    const bool m_on;
    int m_queue = unopened;
    const char* m_step = nullptr;
    Moment m_from;
    std::string m_steps, m_counts;
};
