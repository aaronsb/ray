#include "region_worker.h"
#include <QFileInfo>
#include <QJsonDocument>
#include <QProcess>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <future>
#include <mutex>
#include <thread>

struct RegionWorker::Source {
    using Clock = std::chrono::steady_clock;
    static constexpr qsizetype maxBytes = 8 * 1024 * 1024;
    struct Job {
        QJsonObject input;
        Clock::time_point deadline;
        std::promise<QJsonObject> done;
    };

    std::mutex mutex;
    std::condition_variable wake;
    std::deque<Job> queue;
    bool closing = false, paused = false;
    // Only the IO thread installs an active job. Cancel clears it while
    // holding mutex, so an immediate resume cannot revive an old exchange.
    std::atomic<Job*> active = nullptr;
    std::thread worker;

    Source(QString executable, QString resource)
        : worker(&Source::run, this, executable, resource) {}

    ~Source() {
        {
            std::lock_guard lock(mutex);
            closing = true;
            cancelLocked();
        }
        wake.notify_one();
        worker.join();
    }

    void cancelLocked() {
        paused = true;
        if (auto* job = active.exchange(nullptr)) job->done.set_value({});
        for (auto& job : queue) job.done.set_value({});
        queue.clear();
    }

    QJsonObject request(const QJsonObject& input) {
        const auto deadline = Clock::now() + std::chrono::seconds(5);
        std::unique_lock lock(mutex);
        if (paused || queue.size() >= 32) return {};
        queue.push_back({input, deadline, {}});
        auto result = queue.back().done.get_future();
        lock.unlock();
        wake.notify_one();
        if (result.wait_until(deadline) != std::future_status::ready) return {};
        return result.get();
    }

    // Only this thread touches the process. Allow a single outstanding line
    // on the wire, and discard the stream after any framing or IO failure.
    void run(QString executable, QString resource) {
        QProcess process;
        process.setStandardErrorFile(QProcess::nullDevice());
        process.setProgram(executable);
        process.setArguments({"--surface-worker",resource});
        for (;;) {
            std::unique_lock lock(mutex);
            wake.wait(lock,[&]{ return closing || !queue.empty(); });
            if (closing) break;
            auto job = std::move(queue.front());
            queue.pop_front();
            active = &job;
            lock.unlock();
            QJsonObject reply;
            if (Clock::now() < job.deadline && !exchange(process, job, reply)) stop(process);
            lock.lock();
            if (active.exchange(nullptr)) job.done.set_value(std::move(reply));
        }
        stop(process);
    }

    static void stop(QProcess& process) {
        if (process.state() != QProcess::NotRunning) {
            process.kill();
            process.waitForFinished(250);
        }
    }

    bool exchange(QProcess& process, const Job& job, QJsonObject& reply) {
        auto line = QJsonDocument(job.input).toJson(QJsonDocument::Compact);
        if (!active || line.size() > maxBytes) return false;
        line.append('\n');
        if (process.state() == QProcess::NotRunning) {
            process.start();
            if (!process.waitForStarted(1000)) return false;
        } else if (process.bytesAvailable() || process.waitForReadyRead(0)) {
            return false; // unsolicited output
        }
        if (!active || process.write(line) != line.size()) return false;
        QByteArray data;
        while (active && Clock::now() < job.deadline) {
            // Short waits let scene teardown interrupt a stalled producer.
            if (process.bytesToWrite()) {
                if (!process.waitForBytesWritten(25) && process.error() != QProcess::Timedout) return false;
                if (process.state() != QProcess::Running || process.bytesAvailable() > maxBytes + 1) return false;
                continue;
            }
            if (!process.bytesAvailable() && !process.waitForReadyRead(25)) {
                if (process.state() != QProcess::Running || process.error() != QProcess::Timedout) return false;
                continue;
            }
            const auto part = process.readAllStandardOutput();
            if (data.size() + part.size() > maxBytes + 1) return false;
            data.append(part);
            const auto end = part.indexOf('\n');
            if (end < 0) continue;
            if (end != part.size()-1) return false;
            const auto doc = QJsonDocument::fromJson(data);
            if (!doc.isObject()) return false;
            reply = doc.object();
            return true;
        }
        return false;
    }
};

RegionWorker::RegionWorker(const QString& resource) {
    const QFileInfo file(qEnvironmentVariable("SPLATIVERSE_REGION_WORKER"));
    if (file.isAbsolute() && file.isFile() && file.isExecutable() && !resource.isEmpty() && !resource.contains(QChar::Null))
        source = std::make_unique<Source>(file.filePath(), resource);
}

RegionWorker::~RegionWorker() = default;

QJsonObject RegionWorker::request(const QJsonObject& input) {
    return source ? source->request(input) : QJsonObject{};
}

void RegionWorker::cancel() {
    if (!source) return;
    std::lock_guard lock(source->mutex);
    source->cancelLocked();
}

void RegionWorker::resume() {
    if (!source) return;
    std::lock_guard lock(source->mutex);
    source->paused = false;
}
