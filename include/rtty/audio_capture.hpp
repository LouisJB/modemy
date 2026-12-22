#pragma once

#include "rtty/modem.hpp"
#include "rtty/audio_spectrum.hpp"
#include "rtty/squelch.hpp"
#include "rtty/rsid.hpp"

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace rtty {

class WavReader;
class WavRecorder;

class AudioCapture {
public:
    AudioCapture(ReceiveModem& modem, double sampleRate, Squelch& squelch);
    ~AudioCapture();

    AudioCapture(const AudioCapture&) = delete;
    AudioCapture& operator=(const AudioCapture&) = delete;

    void start(int deviceIndex);
    bool startWav(const std::string& path, std::string& error);
    void stop();
    bool requested() const;
    bool active() const;
    double rmsAmplitude() const;
    bool clipped() const;
    std::string error() const;
    std::string wavPath() const;
    AudioSpectrum::History spectrum() const;
    void setSquelchBand(double centerHz, double halfWidthHz);
    void setRsidCenterFrequency(double centerHz);
    void setRsidCallback(std::function<void(const rsid::Detection&)> callback);
    void setRecorder(WavRecorder* recorder);

private:
    void run(int deviceIndex);
    void runWav(std::unique_ptr<WavReader> reader);
    void processSamples(const float* samples, std::size_t count, rsid::Detector& detector);
    void prepareStart();
    void setError(const std::string& message);

    ReceiveModem& modem_;
    double sampleRate_;
    Squelch& squelch_;
    AudioSpectrum spectrum_;
    std::atomic<double> rsidCenterFrequency_{1500.0};
    mutable std::mutex rsidCallbackMutex_;
    std::function<void(const rsid::Detection&)> rsidCallback_;
    mutable std::mutex bandMutex_;
    double bandCenterHz_ = 0.0;
    double bandHalfWidthHz_ = 0.0;
    std::atomic<bool> requested_{false};
    std::atomic<bool> active_{false};
    std::atomic<double> rmsAmplitude_{0.0};
    std::atomic<std::chrono::steady_clock::duration::rep> clipUntil_{
        std::chrono::steady_clock::time_point::min().time_since_epoch().count()};
    std::thread thread_;
    WavRecorder* recorder_ = nullptr;
    mutable std::mutex errorMutex_;
    std::string error_;
    std::string wavPath_;
};

}  // namespace rtty
