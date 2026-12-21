#pragma once

#include "rtty/modem.hpp"

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace rtty {

class WavReader {
public:
    WavReader(const std::string& path, int outputRate);
    ~WavReader();
    WavReader(const WavReader&) = delete;
    WavReader& operator=(const WavReader&) = delete;

    std::size_t read(float* output, std::size_t count);
    std::string error() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

class WavRecorder {
public:
    WavRecorder() = default;
    ~WavRecorder();
    WavRecorder(const WavRecorder&) = delete;
    WavRecorder& operator=(const WavRecorder&) = delete;

    bool start(const std::string& path, int sampleRate, std::string& error);
    void write(const float* samples, std::size_t count);
    void stop();
    bool active() const;
    std::string error() const;

private:
    void run();

    mutable std::mutex mutex_;
    std::condition_variable ready_;
    std::deque<std::vector<float>> queue_;
    std::size_t queuedSamples_ = 0;
    std::size_t maxQueuedSamples_ = 0;
    bool accepting_ = false;
    bool stopping_ = false;
    std::string error_;
    void* file_ = nullptr;
    std::thread worker_;
};

class WavTransmitModem final : public TransmitModem {
public:
    WavTransmitModem(const std::string& path, int sampleRate);
    bool enqueueCharacter(char character, std::string& error) override;
    void finishAfterQueue() override;
    void requestStop() override;
    bool render(float* samples, std::size_t count) override;
    std::string error() const;

private:
    WavReader reader_;
    std::atomic<bool> stop_{false};
};

}  // namespace rtty
