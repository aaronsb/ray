#pragma once
#include "frame_log.h"
#include <algorithm>
#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

// A few threads that take jobs from a queue, the nearest first. They start when
// there is something to do.
class Workers {
  public:
    explicit Workers(int count) : count(count) {}
    ~Workers() { // jobs in work end, the others are dropped
        {
            std::lock_guard hold(lock);
            stop = true;
        }
        wake.notify_all();
        for (auto& t : threads) t.join();
    }
    void add(double far, std::function<void()> job) {
        {
            std::lock_guard hold(lock);
            jobs.emplace(far, std::move(job));
            if (jobs.size() > size_t(idle) && int(threads.size()) < count) threads.emplace_back([this] { work(); });
        }
        wake.notify_one();
    }
    // Until all of it is done. For tests, which must not depend on how fast that is.
    void finish() {
        std::unique_lock hold(lock);
        rested.wait(hold, [this] { return jobs.empty() && idle == int(threads.size()); });
    }
    int size() const { return count; }

    // For the ground below bodies: what LiveLand leaves free, 4 at most. All who
    // need it hold it, and its threads end with the last of them. As a static it
    // would end after tables that its jobs still read.
    static std::shared_ptr<Workers> ground() {
        static std::mutex lock;
        static std::weak_ptr<Workers> shared;
        std::lock_guard hold(lock);
        auto workers = shared.lock();
        if (!workers) {
            const int all = std::max(1, int(std::thread::hardware_concurrency()));
            shared = workers = std::make_shared<Workers>(std::clamp(all - all * 3 / 4, 1, 4));
        }
        return workers;
    }

  private:
    void work() {
        nameThread("ray ground");
        std::unique_lock hold(lock);
        while (true) {
            ++idle;
            if (jobs.empty() && idle == int(threads.size())) rested.notify_all();
            wake.wait(hold, [this] { return stop || !jobs.empty(); });
            --idle;
            if (stop) return;
            auto job = std::move(jobs.begin()->second);
            jobs.erase(jobs.begin());
            hold.unlock();
            job();
            job = nullptr;
            hold.lock();
        }
    }
    const int count;
    std::mutex lock;
    std::condition_variable wake, rested;
    std::multimap<double, std::function<void()>> jobs; // by distance, and among equals in order
    std::vector<std::thread> threads;
    int idle = 0;
    bool stop = false;
};
