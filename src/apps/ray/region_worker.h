#pragma once

#include <QJsonObject>
#include <memory>

// One source per scene. Only background callers may wait for a reply.
// The owner must outlive all callers.
class RegionWorker {
public:
    explicit RegionWorker(const QString& resource);
    ~RegionWorker();
    QJsonObject request(const QJsonObject& input);
    // Release active and queued callers before joining tile workers.
    // Requests fail immediately until resume, including across repeated cancels.
    void cancel();
    void resume();

private:
    struct Source;
    std::unique_ptr<Source> source;
};
