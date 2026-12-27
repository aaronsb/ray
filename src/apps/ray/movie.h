#pragma once
#include <QTimer>
#include <QElapsedTimer>
#include <QSize>
#include <functional>
#include <memory>
class RayWindow;

// A consumer of the presented view. No dependency on the session or scripting.
class Movie {
public:
    Movie();
    ~Movie();
    std::function<RayWindow*()> window;
    bool command(const QString& name, QString& message);
    qint64 timecode() const { return timer.isActive() ? stamp : -1; }
private:
    struct Sink;
    std::unique_ptr<Sink> sink;
    static constexpr int period = 40;
    QTimer timer;
    QElapsedTimer elapsed;
    QSize size;
    QString path, codec, failure;
    qint64 stamp = 0;
    void sample();
    bool finish(QString& message);
};
