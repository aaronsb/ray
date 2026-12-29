#pragma once
#include "synth.h"

namespace sonus {
// update() opts in. No device is opened for a default observer.
// Only destruction joins the audio worker.
class Observer {
  public:
    Observer() = default;
    Observer(const Observer&) = delete;
    Observer& operator=(const Observer&) = delete;
#if defined(RAY_SONUS) && RAY_SONUS
    static constexpr bool supported() { return true; }
    ~Observer();
    void update(Input input);
    void stop();

  private:
    struct Worker;
    Worker* worker = nullptr;
#else
    static constexpr bool supported() { return false; }
    void update(Input) {}
    void stop() {}
#endif
};
} // namespace sonus
