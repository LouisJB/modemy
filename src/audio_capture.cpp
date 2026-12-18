#include "rtty/audio_capture.hpp"

#include <portaudio.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <sstream>
#include <vector>

namespace rtty {

AudioCapture::AudioCapture(ReceiveModem& modem, double sampleRate, Squelch& squelch)
    : modem_(modem), sampleRate_(sampleRate), squelch_(squelch), spectrum_(sampleRate) {}

AudioCapture::~AudioCapture() {
    stop();
}

void AudioCapture::start(int deviceIndex) {
    if (requested_.load()) {
        return;
    }
    if (thread_.joinable()) {
        thread_.join();
    }
    setError("");
    rmsAmplitude_.store(0.0);
    clipped_.store(false);
    squelch_.reset();
    spectrum_.reset();
    requested_.store(true);
    thread_ = std::thread(&AudioCapture::run, this, deviceIndex);
}

void AudioCapture::stop() {
    requested_.store(false);
    if (thread_.joinable()) {
        thread_.join();
    }
    active_.store(false);
}

bool AudioCapture::requested() const {
    return requested_.load();
}

bool AudioCapture::active() const {
    return active_.load();
}

double AudioCapture::rmsAmplitude() const {
    return rmsAmplitude_.load();
}

bool AudioCapture::clipped() const {
    return clipped_.load();
}

AudioSpectrum::History AudioCapture::spectrum() const {
    return spectrum_.snapshot();
}

std::string AudioCapture::error() const {
    std::lock_guard<std::mutex> lock(errorMutex_);
    return error_;
}

void AudioCapture::setError(const std::string& message) {
    std::lock_guard<std::mutex> lock(errorMutex_);
    error_ = message;
}

void AudioCapture::run(int deviceIndex) {
    const auto device = static_cast<PaDeviceIndex>(deviceIndex);
    const PaDeviceInfo* deviceInfo = Pa_GetDeviceInfo(device);
    if (deviceInfo == nullptr || deviceInfo->maxInputChannels < 1) {
        setError("Selected audio device has no input channel");
        requested_.store(false);
        return;
    }

    PaStreamParameters inputParameters{};
    inputParameters.device = device;
    inputParameters.channelCount = 1;
    inputParameters.sampleFormat = paFloat32;
    inputParameters.suggestedLatency = deviceInfo->defaultLowInputLatency;
    inputParameters.hostApiSpecificStreamInfo = nullptr;

    constexpr unsigned long framesPerBuffer = 512;
    PaStream* stream = nullptr;
    PaError error = Pa_OpenStream(
        &stream, &inputParameters, nullptr, sampleRate_, framesPerBuffer,
        paNoFlag, nullptr, nullptr);
    if (error != paNoError) {
        setError(std::string("Could not open audio input: ") +
                 Pa_GetErrorText(error));
        requested_.store(false);
        return;
    }

    error = Pa_StartStream(stream);
    if (error != paNoError) {
        setError(std::string("Could not start audio input: ") +
                 Pa_GetErrorText(error));
        Pa_CloseStream(stream);
        requested_.store(false);
        return;
    }

    modem_.reset();
    active_.store(true);
    std::array<float, framesPerBuffer> buffer{};

    while (requested_.load()) {
        error = Pa_ReadStream(stream, buffer.data(), framesPerBuffer);
        if (error == paInputOverflowed) {
            continue;
        }
        if (error != paNoError) {
            if (requested_.load()) {
                setError(std::string("Audio capture failed: ") +
                         Pa_GetErrorText(error));
            }
            break;
        }
        double sumSquares = 0.0;
        double peak = 0.0;
        for (const float sample : buffer) {
            const double amplitude = std::abs(static_cast<double>(sample));
            sumSquares += amplitude * amplitude;
            peak = std::max(peak, amplitude);
        }
        const double rms = std::sqrt(sumSquares / buffer.size());
        rmsAmplitude_.store(rms);
        squelch_.process(rms, buffer.size(), sampleRate_);
        if (peak >= 0.999) {
            clipped_.store(true);
        }
        spectrum_.process(buffer.data(), buffer.size());
        modem_.process(buffer.data(), buffer.size());
    }

    active_.store(false);
    Pa_StopStream(stream);
    Pa_CloseStream(stream);
    requested_.store(false);
}

}  // namespace rtty
