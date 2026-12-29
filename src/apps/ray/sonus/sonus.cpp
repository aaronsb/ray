#include "sonus.h"

#if defined(RAY_SONUS) && RAY_SONUS
#include <QAudioSink>
#include <QElapsedTimer>
#include <QMediaDevices>
#include <QThread>
#include <QTimer>
#include <atomic>
#include <memory>

namespace sonus {
// The renderer publishes targets only. Device discovery, all audio I/O
// and synthesis happen in this thread, independent of picture cadence.
struct Observer::Worker final : QThread {
    std::atomic<float> right{0}, up{0}, forward{0}, air{0}, liquid{0}, hardness{0};
    std::atomic<unsigned> serial{0};
    std::atomic<bool> enabled{false};

    void run() override {
        QAudioFormat format;
        format.setSampleRate(Synth::rate);
        format.setChannelCount(2);
        format.setSampleFormat(QAudioFormat::Int16);
        std::unique_ptr<QAudioSink> sink;
        QIODevice* stream = nullptr;
        Synth synth;
        QTimer timer;
        timer.setTimerType(Qt::PreciseTimer);
        QElapsedTimer last;
        unsigned seen = 0;
        Input target;
        bool failed = false;
        connect(&timer, &QTimer::timeout, &timer, [&] {
            if (isInterruptionRequested()) return quit();
            if (!enabled) {
                if (sink) sink->reset();
                sink.reset();
                stream = nullptr;
                failed = false;
                timer.setInterval(80);
                return;
            }
            if (failed) return;
            if (!sink) {
                const auto device = QMediaDevices::defaultAudioOutput();
                if (!device.isNull() && device.isFormatSupported(format)) {
                    sink = std::make_unique<QAudioSink>(device, format);
                    sink->setBufferSize(format.bytesForDuration(40000));
                    stream = sink->start();
                }
                if (!sink || !stream) {
                    qWarning("Sonus: no available 48 kHz stereo output");
                    failed = true;
                    timer.setInterval(100);
                    return;
                }
                synth = Synth{};
                timer.setInterval(5);
            }
            const unsigned now = serial.load();
            // An odd serial means a new camera sample is being published.
            // If the writer overlaps this tick, keep the previous target.
            if (now != seen && !(now & 1)) {
                const Input received{right, up, forward, air, liquid, hardness};
                if (serial.load() == now) {
                    target = received;
                    last.start();
                    seen = now;
                }
            }
            // A paused or blocked viewer must not keep playing a flyby.
            if (!last.isValid() || last.elapsed() > 1000) target = {};
            constexpr int block = Synth::rate / 50;
            const int count = std::min(block, int(sink->bytesFree() / format.bytesPerFrame()));
            if (sink->state() == QAudio::StoppedState) {
                qWarning("Sonus: audio output stopped");
                failed = true;
                timer.setInterval(100);
                return;
            }
            if (count <= 0) return;
            float samples[2 * block];
            qint16 pcm[2 * block];
            synth.render(samples, count, target);
            for (int i = 0; i < 2 * count; ++i) pcm[i] = qint16(samples[i] * 32767);
            if (stream->write(reinterpret_cast<const char*>(pcm), format.bytesForFrames(count)) < 0) {
                qWarning("Sonus: audio output failed");
                failed = true;
                timer.setInterval(100);
            }
        });
        timer.start(5);
        exec();
        if (sink) sink->reset();
    }
};

void Observer::update(Input input) {
    const bool start = !worker;
    if (start) worker = new Worker;
    ++worker->serial;
    worker->right = input.right;
    worker->up = input.up;
    worker->forward = input.forward;
    worker->air = input.air;
    worker->liquid = input.liquid;
    worker->hardness = input.hardness;
    ++worker->serial;
    worker->enabled = true;
    if (start) worker->start();
}

void Observer::stop() {
    if (worker) worker->enabled = false;
}

Observer::~Observer() {
    if (!worker) return;
    worker->requestInterruption();
    worker->quit();
    worker->wait();
    delete worker;
}
} // namespace sonus
#endif
