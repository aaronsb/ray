#include "presentation.h"
#include "shader_timing.h"
#include <QGuiApplication>
#include <QJsonDocument>
#include <QWindow>
#include <cstdio>

namespace {
void report(const QJsonObject& event) {
    const auto text = QJsonDocument(event).toJson(QJsonDocument::Compact);
    std::fprintf(stderr, "presentation %s\n", text.constData());
}

void unavailable(const char* reason) {
    report({{"status","unsupported"}, {"reason",reason}});
}
}

#if defined(RAY_WAYLAND_FEEDBACK) && QT_FEATURE_wayland == 1 && QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
#include <qpa/qplatformwindow_p.h>
#include <QtGui/qguiapplication_platform.h>
#include "ray-presentation.h"
#include <cstring>
#include <ctime>
#include "frame_log.h"
#include <map>

namespace {
using Feedback = struct wp_presentation_feedback;
using NativeWindow = QNativeInterface::Private::QWaylandWindow;

// All proxies use Qt's display and default event queue. Qt dispatches the
// replies. Never read the display, round-trip or wait for the GPU here.
class WaylandProbe final : public PresentationProbe {
    QWindow* window;
    wl_registry* registry;
    wl_callback* discovery;
    wp_presentation* protocol = nullptr;
    int clock = -1;
    bool timeFirst = shaderTiming::enabled();
    std::map<Feedback*,QJsonObject> pending;

    static void global(void* data, wl_registry* registry, uint32_t name, const char* interface, uint32_t) {
        auto& self = *static_cast<WaylandProbe*>(data);
        if (self.protocol || std::strcmp(interface, wp_presentation_interface.name)) return;
        self.protocol = static_cast<wp_presentation*>(wl_registry_bind(registry,name,&wp_presentation_interface,1));
        static constexpr wp_presentation_listener events{
            [](void* data, wp_presentation*, uint32_t id) { static_cast<WaylandProbe*>(data)->clock = int(id); }
        };
        wp_presentation_add_listener(self.protocol,&events,&self);
    }

    void finish(Feedback* feedback, const char* status) {
        auto record = pending.extract(feedback);
        record.mapped()["status"] = status;
        report(record.mapped());
        wp_presentation_feedback_destroy(feedback);
    }

    static void presented(void* data, Feedback* feedback, uint32_t hi, uint32_t lo, uint32_t ns,
                          uint32_t refresh, uint32_t seqHi, uint32_t seqLo, uint32_t flags) {
        auto& self = *static_cast<WaylandProbe*>(data);
        auto& event = self.pending.at(feedback);
        const auto seconds = (quint64(hi) << 32) | lo;
        event["presentedNs"] = qint64(seconds * 1000000000ULL + ns);
        // The compositor's clock can differ from Ray's. Translate only
        // the interval from this request, ignoring notices and discards.
        if (self.timeFirst && event.contains("requestUs")) {
            const auto elapsedNs = event["presentedNs"].toInteger() - event["requestNs"].toInteger();
            if (elapsedNs >= 0) {
                self.timeFirst = false;
                const auto at = event["requestUs"].toInteger() + elapsedNs / 1000;
                std::printf("Shaders: timing presented atUs=%lld\n", static_cast<long long>(at));
                std::fflush(stdout);
            }
        }
        event["refreshNs"] = qint64(refresh);
        event["sequence"] = QString::number((quint64(seqHi) << 32) | seqLo);
        event["flags"] = qint64(flags);
        self.finish(feedback,"presented");
    }

  public:
    WaylandProbe(QWindow* window, wl_display* display)
        : window(window), registry(wl_display_get_registry(display)), discovery(wl_display_sync(display)) {
        static constexpr wl_registry_listener globals{global, [](void*,wl_registry*,uint32_t) {}};
        static constexpr wl_callback_listener done{
            [](void* data, wl_callback* callback, uint32_t) {
                auto& self = *static_cast<WaylandProbe*>(data);
                wl_callback_destroy(callback);
                self.discovery = nullptr;
                if (!self.protocol) unavailable("no-wp-presentation");
            }
        };
        wl_registry_add_listener(registry,&globals,this);
        wl_callback_add_listener(discovery,&done,this);
    }

    ~WaylandProbe() override {
        while (!pending.empty()) finish(pending.begin()->first,"unresolved");
        if (discovery) wl_callback_destroy(discovery);
        if (protocol) wp_presentation_destroy(protocol);
        wl_registry_destroy(registry);
    }

    void request(const char* kind, quint64 frame, const QString& scene, const QJsonObject& camera) override {
        if (!protocol && !discovery) return;
        static qint64 serial = 0;
        QJsonObject event{{"request",++serial},{"kind",kind},{"scene",scene}};
        if (frame) {
            event["recordedFrame"] = qint64(frame);
            for (auto key : {"sceneSerial","frame","position","forward","up","rollDeg"}) {
                if (camera.contains(key)) event[key] = camera[key];
            }
        }
        auto* native = window->nativeInterface<NativeWindow>();
        auto* surface = native ? native->surface() : nullptr;
        // A hidden window may never receive a reply. Bound the work even
        // if a compositor stops sending feedback.
        if (clock < 0 || !surface || pending.size() >= 16) {
            event["status"] = clock < 0 ? "starting" : !surface ? "no-surface" : "backlog";
            return report(event);
        }
        event["surface"] = qint64(wl_proxy_get_id(reinterpret_cast<wl_proxy*>(surface)));
        event["clockId"] = clock;
        timespec now{};
        // Local anchor for joining the input log. Only elapsed durations
        // from requestNs to presentedNs use the compositor clock.
        const auto local = FrameLog::monotonicNs();
        if (clock_gettime(clock,&now) == 0) {
            event["requestMonoNs"] = qint64(local);
            if (timeFirst && frame) event["requestUs"] = qint64(shaderTiming::now());
            event["requestNs"] = qint64(now.tv_sec) * 1000000000 + now.tv_nsec;
        }
        static constexpr wp_presentation_feedback_listener listener{
            [](void* data, Feedback* feedback, wl_output* output) {
                auto& event = static_cast<WaylandProbe*>(data)->pending.at(feedback);
                if (output) event["output"] = qint64(wl_proxy_get_id(reinterpret_cast<wl_proxy*>(output)));
            }, presented,
            [](void* data, Feedback* feedback) { static_cast<WaylandProbe*>(data)->finish(feedback,"discarded"); }
        };
        auto* feedback = wp_presentation_feedback(protocol,surface);
        pending.emplace(feedback,std::move(event));
        wp_presentation_feedback_add_listener(feedback,&listener,this);
    }
};
}
#endif

std::unique_ptr<PresentationProbe> PresentationProbe::create(QWindow* window) {
    if (qEnvironmentVariableIntValue("RAY_LOG_PRESENTATION") != 1) return {};
#if defined(RAY_WAYLAND_FEEDBACK) && QT_FEATURE_wayland == 1 && QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    if (auto* app = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>())
        return std::make_unique<WaylandProbe>(window,app->display());
    unavailable("not-wayland");
#else
    Q_UNUSED(window);
    unavailable("build-disabled");
#endif
    return {};
}
