#include "rtty/audio_capture.hpp"

#include <portaudio.h>

#include <array>
#include <sstream>
#include <vector>

namespace rtty {

AudioCapture::AudioCapture(RttyDecoder& decoder, double sampleRate)
    : decoder_(decoder), sampleRate_(sampleRate) {}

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

    decoder_.reset();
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
        decoder_.process(buffer.data(), buffer.size());
    }

    active_.store(false);
    Pa_StopStream(stream);
    Pa_CloseStream(stream);
    requested_.store(false);
}

}  // namespace rtty
