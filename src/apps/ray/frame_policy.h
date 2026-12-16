#pragma once
#include <algorithm>
#include <cstdint>

#include "scene/render_mode.h"
using parametric::RenderMode;

// Decisions use elapsed milliseconds, independent of the window's refresh rate.
struct FramePolicy {
    RenderMode mode = RenderMode::Auto;
    int64_t budgetMs = 5000;
    int64_t movingUntil = -1;
    int64_t started = 0;
    int scale = 75;
    int fast = 0, slow = 0;
    bool immediate = false;

    bool stable() const { return mode == RenderMode::Stable; }

    void motion(int64_t now) { movingUntil = now + 250; }

    // Returns true when histories have incompatible resolution or shading.
    bool begin(int64_t now, bool restart, float gpuMs) {
        const bool next = mode == RenderMode::Immediate || (mode == RenderMode::Auto && now < movingUntil);
        const bool switched = next != immediate;
        if (restart || switched)
            started = now;
        if (switched)
            fast = slow = 0;
        immediate = next;
        if (!immediate || switched || gpuMs <= 0)
            return switched;

        // Hysteresis avoids a resize every time a delayed timestamp arrives.
        fast = gpuMs < 10 ? fast + 1 : 0;
        slow = gpuMs > 20 ? slow + 1 : 0;
        const int old = scale;
        if (slow >= 4)
            scale = std::max(50, scale - 25);
        if (fast >= 24)
            scale = std::min(100, scale + 25);
        if (fast >= 24 || slow >= 4)
            fast = slow = 0;
        return old != scale;
    }

    int dimension(int size) const { return immediate ? std::max(1, (size * scale + 50) / 100) : size; }

    bool refine(int64_t now, uint32_t frames) const {
        if (stable()) return false;
        if (immediate)
            return mode == RenderMode::Auto || frames < 16;
        return budgetMs == 0 || now - started < budgetMs;
    }
};
