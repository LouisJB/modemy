#pragma once

#include <cstddef>

namespace rtty {

inline void applyOutputLevel(float* samples, std::size_t count,
                             float startLevel, float targetLevel) {
    if (samples == nullptr || count == 0) {
        return;
    }

    const float levelChange = targetLevel - startLevel;
    for (std::size_t i = 0; i < count; ++i) {
        const float progress = static_cast<float>(i + 1)
            / static_cast<float>(count);
        samples[i] *= startLevel + levelChange * progress;
    }
}

}  // namespace rtty
