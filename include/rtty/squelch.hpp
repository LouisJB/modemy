#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <mutex>

namespace rtty {

inline constexpr int kSquelchMinDbfs = -80;
inline constexpr int kSquelchMaxDbfs = 0;
inline constexpr int kSquelchDefaultDbfs = -40;

struct SquelchStatus {
    bool enabled = false;
    bool open = false;
    int thresholdDbfs = kSquelchDefaultDbfs;
    double levelDbfs = -100.0;
};

class Squelch {
public:
    Squelch(bool enabled = false, int thresholdDbfs = kSquelchDefaultDbfs)
        : status_{enabled, false, thresholdDbfs, -100.0} {}

    void setEnabled(bool enabled) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (status_.enabled != enabled) {
            status_.enabled = enabled;
            status_.open = false;
            belowSeconds_ = 0.0;
        }
    }

    bool setThreshold(int dbfs) {
        if (dbfs < kSquelchMinDbfs || dbfs > kSquelchMaxDbfs) {
            return false;
        }
        std::lock_guard<std::mutex> lock(mutex_);
        status_.thresholdDbfs = dbfs;
        belowSeconds_ = 0.0;
        return true;
    }

    void reset() {
        std::lock_guard<std::mutex> lock(mutex_);
        status_.open = false;
        status_.levelDbfs = -100.0;
        belowSeconds_ = 0.0;
    }

    void process(double rms, std::size_t sampleCount, double sampleRate) {
        const double level = rms > 0.0
            ? std::max(-100.0, 20.0 * std::log10(rms)) : -100.0;
        std::lock_guard<std::mutex> lock(mutex_);
        status_.levelDbfs = level;
        if (!status_.enabled) {
            return;
        }
        if (!status_.open) {
            if (level >= status_.thresholdDbfs) {
                status_.open = true;
                belowSeconds_ = 0.0;
            }
        } else if (level >= status_.thresholdDbfs - 3.0) {
            belowSeconds_ = 0.0;
        } else {
            belowSeconds_ += static_cast<double>(sampleCount) / sampleRate;
            if (belowSeconds_ >= 0.3) {
                status_.open = false;
                belowSeconds_ = 0.0;
            }
        }
    }

    bool allowsText() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return !status_.enabled || status_.open;
    }

    SquelchStatus status() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return status_;
    }

private:
    mutable std::mutex mutex_;
    SquelchStatus status_;
    double belowSeconds_ = 0.0;
};

}  // namespace rtty
