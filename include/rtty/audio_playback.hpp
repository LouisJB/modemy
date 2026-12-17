#pragma once

#include "rtty/modem.hpp"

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

    void start(int deviceIndex, TransmitModem& modem);
    void stop();
    bool finishAfterQueue();
    bool requested() const;
    bool active() const;
    bool finishing() const;
    std::uint64_t writtenCharacters() const;
    bool setOutputLevel(float level);
    float outputLevel() const;
    std::string error() const;

private:
    void run(int deviceIndex, TransmitModem& modem);
    void setError(const std::string& message);

    double sampleRate_;
    TransmitModem* modem_ = nullptr;
    std::atomic<bool> requested_{false};
    std::atomic<bool> active_{false};
    std::atomic<bool> finishing_{false};
    std::atomic<std::uint64_t> writtenCharacters_{0};
    std::atomic<float> outputLevel_{0.35F};
    std::thread thread_;
    mutable std::mutex errorMutex_;
    std::string error_;
};

}  // namespace rtty
