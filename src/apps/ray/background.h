#pragma once
#include <algorithm>
#ifdef __linux__
#include <pthread.h>
#include <sys/resource.h>
#include <unistd.h>
#endif

// A name for the calling thread, as top, perf and /proc show it. At most 15
// letters count.
inline void nameThread(const char* name) {
#ifdef __linux__
    pthread_setname_np(pthread_self(), name);
#else
    (void)name;
#endif
}

// For a thread that prepares what a later frame needs. When all cores are busy,
// the scheduler shares them by weight, and a step of ten in niceness is a
// factor of about nine. So the thread that draws gets its core back first, and
// where cores are free nothing changes. Threads that this one starts are the same.
inline void workInBackground(const char* name) {
    nameThread(name);
#ifdef __linux__
    // Linux keeps the niceness for each thread, others for the whole program.
    const auto self = id_t(gettid());
    setpriority(PRIO_PROCESS, self, std::min(19, getpriority(PRIO_PROCESS, self) + 10));
#endif
}
