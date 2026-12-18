#pragma once

#include "rtty/modem.hpp"
#include "rtty/audio_spectrum.hpp"
#include "rtty/squelch.hpp"

#include <atomic>
#include <mutex>
#include <string>
#include <thread>

namespace rtty {

class AudioCapture {
public:
    AudioCapture(ReceiveModem& modem, double sampleRate, Squelch& squelch);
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
    AudioSpectrum::History spectrum() const;

private:
    void run(int deviceIndex);
    void setError(const std::string& message);

    ReceiveModem& modem_;
    double sampleRate_;
    Squelch& squelch_;
    AudioSpectrum spectrum_;
    std::atomic<bool> requested_{false};
    std::atomic<bool> active_{false};
    std::atomic<double> rmsAmplitude_{0.0};
    std::atomic<bool> clipped_{false};
    std::thread thread_;
    mutable std::mutex errorMutex_;
    std::string error_;
};

}  // namespace rtty
