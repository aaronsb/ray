#include "movie.h"
#include "ray_renderer.h"
#include <QDir>
#include <QProcess>
#include <QFile>
#include <QPainter>
#include <condition_variable>
#include <mutex>
#include <atomic>
#include <thread>
#include <QDateTime>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QStandardPaths>

namespace {
// Probe the actual encode path, since an encoder listed by FFmpeg may lack
// a device or a working driver. The input is always packed RGBA.
struct Backend {
    QString name;
    QStringList device, output;
};
Backend selectEncoder(const QString& ffmpeg) {
    QList<Backend> options;
    const auto device = qEnvironmentVariable("RAY_VAAPI_DEVICE");
    auto nodes = QDir("/dev/dri").entryList({"renderD*"},QDir::System);
    if (!device.isEmpty()) nodes = {device};
    for (const auto& node : nodes) {
        const auto file = QDir("/dev/dri").absoluteFilePath(node);
        options << Backend{"h264_vaapi " + file, {"-vaapi_device",file},
                          {"-vf","format=nv12,hwupload","-c:v","h264_vaapi","-qp","19"}};
    }
    options << Backend{"h264_nvenc",{},{"-vf","format=nv12","-c:v","h264_nvenc","-cq","19"}};
    for (const auto& candidate : options) {
        QProcess probe;
        probe.start(ffmpeg,QStringList{"-v","error","-nostdin"} + candidate.device +
            QStringList{"-f","lavfi","-i","color=size=320x240,format=rgba","-frames:v","1"} +
            candidate.output + QStringList{"-f","null","-"});
        if (probe.waitForFinished(3000) && probe.exitStatus()==QProcess::NormalExit && !probe.exitCode()) return candidate;
        if (probe.state()!=QProcess::NotRunning) { probe.kill(); probe.waitForFinished(); }
    }
    return {"libx264 (CPU)",{},{"-vf","format=yuv420p","-c:v","libx264","-preset","veryfast","-crf","19"}};
}
}

// QProcess pipes drain in small writes. Keep that work off the render
// thread. Only one pending image is retained. A late sample holds the
// previous pose until the new time rather than speeding the movie up.
struct Movie::Sink {
    struct Sample { QImage image; QJsonObject pose; qint64 tick; };
    std::mutex mutex;
    std::condition_variable wake;
    std::optional<Sample> pending;
    bool closing = false;
    std::atomic_bool failed = false;
    std::atomic<qint64> frames = 0;
    QString error, log;
    std::thread worker;

    void run(const QString& ffmpeg, const QStringList& args) {
        QProcess encoder;
        QFile poses(log);
        const auto fail = [&](QString why) {
            error = why + " " + QString::fromUtf8(encoder.readAllStandardError()).trimmed();
            failed = true;
        };
        if (!poses.open(QIODevice::WriteOnly|QIODevice::NewOnly)) return fail(poses.errorString());
        encoder.start(ffmpeg,args);
        if (!encoder.waitForStarted(3000)) return fail(encoder.errorString());
        Sample last{};
        for (;;) {
            std::unique_lock lock(mutex);
            wake.wait(lock,[this]{ return closing || pending; });
            if (!pending) break;
            auto current = std::move(*pending);
            pending.reset();
            lock.unlock();
            while (frames <= current.tick) {
                auto& src = frames < current.tick && !last.image.isNull() ? last : current;
                const auto& image = src.image;
                if (encoder.write(reinterpret_cast<const char*>(image.constBits()),image.sizeInBytes())!=image.sizeInBytes())
                    return fail(encoder.errorString());
                while (encoder.bytesToWrite()) if (!encoder.waitForBytesWritten(5000)) return fail(encoder.errorString());
                auto pose = src.pose;
                pose["frameNumber"] = frames.load();
                pose["timeMs"] = frames.load()*period;
                pose["sourceTimeMs"] = src.tick*period;
                auto row = QJsonDocument(pose).toJson(QJsonDocument::Compact)+"\n";
                if (poses.write(row)!=row.size()) return fail(poses.errorString());
                ++frames;
            }
            last = std::move(current);
        }
        encoder.closeWriteChannel();
        if (!encoder.waitForFinished(15000) || !frames || encoder.exitStatus()!=QProcess::NormalExit || encoder.exitCode())
            return fail("No complete movie.");
        if (!poses.flush()) fail(poses.errorString());
    }

    ~Sink() {
        { std::lock_guard lock(mutex); closing = true; }
        wake.notify_one();
        if (worker.joinable()) worker.join();
    }
};

Movie::Movie() {
    timer.setTimerType(Qt::PreciseTimer);
    timer.callOnTimeout([this]{ sample(); });
}
Movie::~Movie() {
    if (timer.isActive()) { QString message; finish(message); }
}
bool Movie::command(const QString& name, QString& message) {
    if (name == "status") {
        message = timer.isActive() ? QString("Recording %1 with %2, %3 frames").arg(path,codec).arg(sink->frames.load()) :
                  failure.isEmpty() ? QString("No recording in progress.") : failure;
        return true;
    }
    if (name == "stop") return finish(message);
    const auto reject = [&](const QString& why){ message = why; return false; };
    if (timer.isActive()) return reject("Already recording " + path);
    static const QRegularExpression valid("^[a-zA-Z0-9_-]{1,64}$");
    if (!valid.match(name).hasMatch()) return reject("Use a recording name with letters, digits, hyphens or underscores.");
    const auto ffmpeg = QStandardPaths::findExecutable("ffmpeg");
    if (ffmpeg.isEmpty()) return reject("Recording requires ffmpeg.");
    auto* w = window();
    if (!w || !w->isExposed() || !w->supportsGrab()) return reject("Recording needs a visible window with framebuffer readback.");
    size = w->swapChainImageSize();
    size = QSize(size.width() & ~1, size.height() & ~1);
    if (size.isEmpty()) return reject("Wait for the first frame.");
    QDir root(qEnvironmentVariable("SPLATIVERSE_OUTPUT","output"));
    if (!root.mkpath(".")) return reject("Cannot create the output directory.");
    const auto stem = name + "-" + QDateTime::currentDateTimeUtc().toString("yyyyMMdd-HHmmss-zzz");
    path = root.absoluteFilePath(stem+".mp4");
    sink = std::make_unique<Sink>();
    sink->log = root.absoluteFilePath(stem+".jsonl");
    const auto backend = selectEncoder(ffmpeg);
    codec = backend.name;
    const auto args = QStringList{"-nostdin","-n","-v","error"} + backend.device +
        QStringList{"-f","rawvideo","-pixel_format","rgba","-video_size",QString("%1x%2").arg(size.width()).arg(size.height()),
        "-framerate",QString::number(1000/period),"-i","pipe:0","-an"} + backend.output +
        QStringList{"-g","50","-movflags","+faststart",path};
    sink->worker = std::thread(&Sink::run,sink.get(),ffmpeg,args);
    failure.clear();
    stamp = 0;
    elapsed.start();
    timer.start(period);
    message = "Recording " + path + " with " + codec;
    return true;
}

void Movie::sample() {
    auto* w = window();
    if (sink->failed) {
        QString message;
        finish(message);
        qWarning().noquote() << "Rejected scene command:" << message;
        return;
    }
    if (!w || !w->isExposed() || !w->showingScene() || w->renderer()->preparing() || !w->supportsGrab()) return;
    const auto ms = elapsed.elapsed();
    const auto tick = std::max<qint64>(0,ms/period-1);
    stamp = tick*period;
    auto image = w->grab();
    if (image.isNull()) return;
    if (image.size()!=size) {
        QImage fitted(size,QImage::Format_RGBA8888);
        fitted.fill(Qt::black);
        QRect box(QPoint(),image.size().scaled(size,Qt::KeepAspectRatio));
        box.moveCenter(fitted.rect().center());
        QPainter(&fitted).drawImage(box,image);
        image = fitted;
    }
    auto pose = w->renderer()->cameraReport();
    pose["elapsedMs"] = ms;
    pose["encoder"] = codec;
    Sink::Sample sample{image.convertToFormat(QImage::Format_RGBA8888),pose,tick};
    { std::lock_guard lock(sink->mutex); sink->pending = std::move(sample); }
    sink->wake.notify_one();
}

bool Movie::finish(QString& message) {
    if (!timer.isActive()) { message = failure.isEmpty() ? "No recording in progress." : failure; return false; }
    timer.stop();
    { std::lock_guard lock(sink->mutex); sink->closing = true; }
    sink->wake.notify_one();
    sink->worker.join();
    if (sink->failed) {
        failure = message = "Recording failed. " + sink->error;
        sink.reset();
        return false;
    }
    message = QString("Saved %1 frames to %2 and %3").arg(sink->frames.load()).arg(path,sink->log);
    sink.reset();
    return true;
}
