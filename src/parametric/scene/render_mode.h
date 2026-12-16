#pragma once
#include <array>
#include <stdexcept>
#include <string_view>

namespace parametric {
enum class RenderMode { Auto, Immediate, Quality, Stable };
inline constexpr std::array modeNames{"auto", "immediate", "quality", "stable"};

inline RenderMode parseMode(std::string_view name) {
    for (size_t i = 0; i < modeNames.size(); ++i)
        if (modeNames[i] == name)
            return static_cast<RenderMode>(i);
    throw std::runtime_error("Expected render mode auto, immediate, quality or stable");
}
} // namespace parametric
