#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <mutex>

namespace rtty {

inline constexpr int kSquelchMinDbfs = -80;
inline constexpr int kSquelchMaxDbfs = 0;
inline constexpr int kSquelchDefaultDbfs = -40;
inline constexpr int kSquelchMinRelativeDb = 0;
inline constexpr int kSquelchMaxRelativeDb = 40;
inline constexpr int kSquelchDefaultRelativeDb = 6;

enum class SquelchMode { Wideband, Band, Relative };

struct SquelchStatus {
    bool enabled = false;
    bool open = false;
    bool measurementValid = false;
    bool referenceMissing = false;
    SquelchMode mode = SquelchMode::Wideband;
    int thresholdDbfs = kSquelchDefaultDbfs;
    int bandThresholdDbfs = kSquelchDefaultDbfs;
    int relativeThresholdDb = kSquelchDefaultRelativeDb;
    double level = -100.0;

    int threshold() const {
        return mode == SquelchMode::Relative ? relativeThresholdDb
            : mode == SquelchMode::Band ? bandThresholdDbfs : thresholdDbfs;
    }
};

class Squelch {
public:
    Squelch(bool enabled = false, int thresholdDbfs = kSquelchDefaultDbfs,
            SquelchMode mode = SquelchMode::Wideband,
            int bandThresholdDbfs = kSquelchDefaultDbfs,
            int relativeThresholdDb = kSquelchDefaultRelativeDb) {
        status_.enabled = enabled;
        status_.thresholdDbfs = thresholdDbfs;
        status_.mode = mode;
        status_.bandThresholdDbfs = bandThresholdDbfs;
        status_.relativeThresholdDb = relativeThresholdDb;
    }

    void setMode(SquelchMode mode) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (status_.mode != mode) {
            status_.mode = mode;
            status_.open = false;
            status_.measurementValid = false;
            status_.referenceMissing = false;
            belowSeconds_ = 0.0;
        }
    }

    void setEnabled(bool enabled) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (status_.enabled != enabled) {
            status_.enabled = enabled;
            status_.open = false;
            belowSeconds_ = 0.0;
        }
    }

    bool setThreshold(int db) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (status_.mode == SquelchMode::Relative) {
            if (db < kSquelchMinRelativeDb || db > kSquelchMaxRelativeDb) {
                return false;
            }
            status_.relativeThresholdDb = db;
        } else {
            if (db < kSquelchMinDbfs || db > kSquelchMaxDbfs) {
                return false;
            }
            (status_.mode == SquelchMode::Band
                ? status_.bandThresholdDbfs : status_.thresholdDbfs) = db;
        }
        belowSeconds_ = 0.0;
        return true;
    }

    void reset() {
        std::lock_guard<std::mutex> lock(mutex_);
        status_.open = false;
        status_.measurementValid = false;
        status_.referenceMissing = false;
        status_.level = -100.0;
        belowSeconds_ = 0.0;
    }

    void process(double rms, std::size_t sampleCount, double sampleRate) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (status_.mode == SquelchMode::Wideband) {
            update(levelDb(rms), sampleCount, sampleRate);
        }
    }

    void processBand(double signalRms, double referenceRms, bool referenceAvailable,
                     std::size_t sampleCount, double sampleRate) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (status_.mode == SquelchMode::Wideband) {
            return;
        }
        if (status_.mode == SquelchMode::Relative && !referenceAvailable) {
            status_.measurementValid = false;
            status_.referenceMissing = true;
            status_.open = false;
            belowSeconds_ = 0.0;
            return;
        }
        const double signalDb = levelDb(signalRms);
        update(status_.mode == SquelchMode::Relative
                   ? signalDb - levelDb(referenceRms) : signalDb,
               sampleCount, sampleRate);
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
    static double levelDb(double rms) {
        return rms > 0.0 ? std::max(-100.0, 20.0 * std::log10(rms)) : -100.0;
    }

    void update(double level, std::size_t sampleCount, double sampleRate) {
        status_.measurementValid = true;
        status_.referenceMissing = false;
        status_.level = level;
        const int threshold = status_.threshold();
        if (!status_.enabled) {
            return;
        }
        if (!status_.open) {
            if (level >= threshold) {
                status_.open = true;
                belowSeconds_ = 0.0;
            }
        } else if (level >= threshold - 3.0) {
            belowSeconds_ = 0.0;
        } else {
            belowSeconds_ += static_cast<double>(sampleCount) / sampleRate;
            if (belowSeconds_ >= 0.3) {
                status_.open = false;
                belowSeconds_ = 0.0;
            }
        }
    }

    mutable std::mutex mutex_;
    SquelchStatus status_;
    double belowSeconds_ = 0.0;
};

}  // namespace rtty
