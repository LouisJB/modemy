#pragma once

#include "rtty/encoder.hpp"

#include <atomic>
#include <mutex>
#include <string>
#include <thread>

namespace rtty {

class AudioPlayback {
public:
    explicit AudioPlayback(double sampleRate);
    ~AudioPlayback();

    AudioPlayback(const AudioPlayback&) = delete;
    AudioPlayback& operator=(const AudioPlayback&) = delete;

    void start(int deviceIndex, RttyEncoder& encoder);
    void stop();
    bool requested() const;
    bool active() const;
    std::string error() const;

private:
    void run(int deviceIndex, RttyEncoder& encoder);
    void setError(const std::string& message);

    double sampleRate_;
    RttyEncoder* encoder_ = nullptr;
    std::atomic<bool> requested_{false};
    std::atomic<bool> active_{false};
    std::thread thread_;
    mutable std::mutex errorMutex_;
    std::string error_;
};

}  // namespace rtty
