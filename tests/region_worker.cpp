#include "../src/apps/ray/region_worker.h"
#include <QCoreApplication>
#include <QFile>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <future>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>
#include <vector>

namespace {
const QString resource = "opaque file; --other-option";

int serve(const QStringList& args) {
    if (args != QStringList{args.front(), "--surface-worker", resource}) return 1;
    QFile in, out;
    if (!in.open(stdin, QIODevice::ReadOnly) || !out.open(stdout, QIODevice::WriteOnly)) return 1;
    int counter = 0;
    for (;;) {
        const auto line = in.readLine();
        if (line.isEmpty()) return 0;
        auto item = QJsonDocument::fromJson(line).object();
        if (line != QJsonDocument(item).toJson(QJsonDocument::Compact) + '\n') return 1;
        const QString fault = item["fault"].toString();
        if (fault == "exit") return 1;
        if (item.contains("started")) {
            QFile marker(item["started"].toString());
            if (!marker.open(QIODevice::WriteOnly)) return 1;
        }
        if (fault == "stall") std::this_thread::sleep_for(std::chrono::seconds(30));
        if (item.contains("payload")) std::this_thread::sleep_for(std::chrono::milliseconds(75));
        if (fault == "array") out.write("[]\n");
        else if (fault == "extra") out.write("{\"i\":1}\n{\"i\":2}\n");
        else if (fault == "large") out.write(QByteArray(8 * 1024 * 1024, ' ') + "{\"i\":1}\n");
        else {
            item["sequence"] = ++counter;
            out.write(QJsonDocument(item).toJson(QJsonDocument::Compact) + '\n');
        }
        out.flush();
    }
}
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    if (argc > 1) return serve(app.arguments());
    qputenv("SPLATIVERSE_REGION_WORKER", app.applicationFilePath().toUtf8());
    RegionWorker worker(resource);
    std::atomic<int> errors = 0;
    std::vector<std::thread> callers;
    for (int i = 0; i < 8; ++i) callers.emplace_back([&,i] {
        for (int j = 0; j < 12; ++j) {
            const int id = 12*i + j;
            if (worker.request({{"id",id}})["id"].toInt(-1) != id) ++errors;
        }
    });
    for (auto& thread : callers) thread.join();
    const QString bulk(128*1024, 'x');
    const auto reply = worker.request({{"payload",bulk}});
    if (errors || reply["payload"] != bulk || reply["sequence"] != 97) return 1;
    for (const auto* fault : {"array","extra","large","exit","stall"}) {
        if (!worker.request({{"fault",fault}}).isEmpty() || worker.request({})["sequence"] != 1) {
            std::fprintf(stderr, "Failed recovery from %s\n",fault);
            return 1;
        }
    }
    using namespace std::chrono_literals;
    QTemporaryDir temp;
    if (!temp.isValid()) return 1;
    const auto marker = temp.filePath("started");
    auto stalled = [&]{ return worker.request({{"fault","stall"},{"started",marker}}); };
    auto active = std::async(std::launch::async, stalled);
    const auto limit = std::chrono::steady_clock::now() + 2s;
    while (!QFile::exists(marker) && std::chrono::steady_clock::now() < limit)
        std::this_thread::sleep_for(1ms);
    if (!QFile::exists(marker)) return 1;
    auto queued = std::async(std::launch::async, stalled);
    if (queued.wait_for(25ms) != std::future_status::timeout) return 1;
    const auto start = std::chrono::steady_clock::now();
    worker.cancel();
    worker.cancel();
    if (!worker.request({}).isEmpty()) return 1;
    worker.resume();
    worker.resume();
    if (!active.get().isEmpty() || !queued.get().isEmpty() ||
        worker.request({})["sequence"] != 1 || std::chrono::steady_clock::now()-start > 1s) {
        std::fprintf(stderr, "Failed to cancel and restart a stalled worker\n");
        return 1;
    }
    qputenv("SPLATIVERSE_REGION_WORKER", "./relative");
    if (!RegionWorker(resource).request({}).isEmpty()) return 1;
    return 0;
}
