#pragma once

#include "rtty/modem.hpp"
#include "rtty/ptt.hpp"

#include <atomic>
#include <condition_variable>
#include <chrono>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

namespace rtty {

class WavRecorder;

class AudioPlayback {
public:
    explicit AudioPlayback(double sampleRate);
    ~AudioPlayback();

    AudioPlayback(const AudioPlayback&) = delete;
    AudioPlayback& operator=(const AudioPlayback&) = delete;

    // The optional PTT object must remain alive until playback has stopped.
    void start(int deviceIndex, TransmitModem& modem, Ptt* ptt = nullptr,
               std::optional<std::chrono::system_clock::time_point> audioStart = std::nullopt);
    void stop();
    bool finishAfterQueue();
    bool requested() const;
    bool active() const;
    bool finishing() const;
    bool underflowed() const;
    bool pttKeyed() const;
    bool pttFault() const;
    std::uint64_t writtenCharacters() const;
    bool setOutputLevel(float level);
    float outputLevel() const;
    std::string error() const;
    void clearError();
    void setRecorder(WavRecorder* recorder);

private:
    void run(int deviceIndex, TransmitModem& modem, Ptt* ptt,
             std::optional<std::chrono::system_clock::time_point> audioStart);
    void setError(const std::string& message);
    void appendError(const std::string& message);

    double sampleRate_;
    TransmitModem* modem_ = nullptr;
    std::atomic<bool> requested_{false};
    std::atomic<bool> active_{false};
    std::atomic<bool> finishing_{false};
    std::atomic<bool> underflowed_{false};
    std::atomic<bool> stopRequested_{false};
    std::atomic<bool> pttKeyed_{false};
    std::atomic<bool> pttFault_{false};
    std::atomic<std::uint64_t> writtenCharacters_{0};
    std::atomic<float> outputLevel_{0.35F};
    std::thread thread_;
    mutable std::mutex errorMutex_;
    std::mutex stopMutex_;
    std::condition_variable stopCondition_;
    std::string error_;
    WavRecorder* recorder_ = nullptr;
};

}  // namespace rtty
