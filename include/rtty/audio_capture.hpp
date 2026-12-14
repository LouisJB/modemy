#pragma once

#include "rtty/decoder.hpp"

#include <atomic>
#include <mutex>
#include <string>
#include <thread>

namespace rtty {

class AudioCapture {
public:
    AudioCapture(RttyDecoder& decoder, double sampleRate);
    ~AudioCapture();

    AudioCapture(const AudioCapture&) = delete;
    AudioCapture& operator=(const AudioCapture&) = delete;

    void start(int deviceIndex);
    void stop();
    bool requested() const;
    bool active() const;
    double rmsAmplitude() const;
    bool clipped() const;
    std::string error() const;

private:
    void run(int deviceIndex);
    void setError(const std::string& message);

    RttyDecoder& decoder_;
    double sampleRate_;
    std::atomic<bool> requested_{false};
    std::atomic<bool> active_{false};
    std::atomic<double> rmsAmplitude_{0.0};
    std::atomic<bool> clipped_{false};
    std::thread thread_;
    mutable std::mutex errorMutex_;
    std::string error_;
};

}  // namespace rtty
