#pragma once
#include <QJsonObject>
#include <memory>

class QWindow;

// A diagnostic for the next Wayland surface commit. The compositor
// cannot certify which Vulkan image a particular commit contained.
class PresentationProbe {
  public:
    static std::unique_ptr<PresentationProbe> create(QWindow* window);
    virtual ~PresentationProbe() = default;
    virtual void request(const char* kind, quint64 frame, const QString& scene,
                         const QJsonObject& camera = {}) = 0;
};
