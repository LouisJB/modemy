#include "rtty/audio_playback.hpp"
#include "rtty/audio_level.hpp"

#include <portaudio.h>

#include <array>
#include <cmath>
#include <functional>

namespace rtty {

AudioPlayback::AudioPlayback(double sampleRate) : sampleRate_(sampleRate) {}

AudioPlayback::~AudioPlayback() {
    stop();
}

void AudioPlayback::start(int deviceIndex, TransmitModem& modem) {
    if (requested_.load()) {
        return;
    }
    if (thread_.joinable()) {
        thread_.join();
    }
    setError("");
    modem_ = &modem;
    writtenCharacters_.store(0);
    finishing_.store(false);
    requested_.store(true);
    thread_ = std::thread(&AudioPlayback::run, this, deviceIndex,
                          std::ref(modem));
}

void AudioPlayback::stop() {
    if (thread_.joinable()) {
        modem_->requestStop();
        thread_.join();
    }
    modem_ = nullptr;
    active_.store(false);
    finishing_.store(false);
}

bool AudioPlayback::finishAfterQueue() {
    if (!requested_.load() || modem_ == nullptr) {
        return false;
    }
    modem_->finishAfterQueue();
    finishing_.store(true);
    return true;
}

bool AudioPlayback::requested() const {
    return requested_.load();
}

bool AudioPlayback::active() const {
    return active_.load();
}

bool AudioPlayback::finishing() const {
    return finishing_.load();
}

std::uint64_t AudioPlayback::writtenCharacters() const {
    return writtenCharacters_.load();
}

bool AudioPlayback::setOutputLevel(float level) {
    if (!std::isfinite(level) || level < 0.0F || level > 1.0F) {
        return false;
    }
    outputLevel_.store(level);
    return true;
}

float AudioPlayback::outputLevel() const {
    return outputLevel_.load();
}

std::string AudioPlayback::error() const {
    std::lock_guard<std::mutex> lock(errorMutex_);
    return error_;
}

void AudioPlayback::setError(const std::string& message) {
    std::lock_guard<std::mutex> lock(errorMutex_);
    error_ = message;
}

void AudioPlayback::run(int deviceIndex, TransmitModem& modem) {
    const auto device = static_cast<PaDeviceIndex>(deviceIndex);
    const PaDeviceInfo* deviceInfo = Pa_GetDeviceInfo(device);
    if (deviceInfo == nullptr || deviceInfo->maxOutputChannels < 1) {
        setError("Selected audio device has no output channel");
        requested_.store(false);
        return;
    }

    PaStreamParameters outputParameters{};
    outputParameters.device = device;
    outputParameters.channelCount = 1;
    outputParameters.sampleFormat = paFloat32;
    outputParameters.suggestedLatency = deviceInfo->defaultLowOutputLatency;
    outputParameters.hostApiSpecificStreamInfo = nullptr;

    constexpr unsigned long framesPerBuffer = 512;
    PaStream* stream = nullptr;
    PaError error = Pa_OpenStream(
        &stream, nullptr, &outputParameters, sampleRate_, framesPerBuffer,
        paNoFlag, nullptr, nullptr);
    if (error != paNoError) {
        setError(std::string("Could not open audio output: ") +
                 Pa_GetErrorText(error));
        requested_.store(false);
        return;
    }

    error = Pa_StartStream(stream);
    if (error != paNoError) {
        setError(std::string("Could not start audio output: ") +
                 Pa_GetErrorText(error));
        Pa_CloseStream(stream);
        requested_.store(false);
        return;
    }

    active_.store(true);
    std::array<float, framesPerBuffer> buffer{};
    float currentOutputLevel = outputLevel_.load();
    while (requested_.load()) {
        const bool finished = modem.render(buffer.data(), buffer.size());
        const float targetOutputLevel = outputLevel_.load();
        applyOutputLevel(buffer.data(), buffer.size(), currentOutputLevel,
                         targetOutputLevel);
        currentOutputLevel = targetOutputLevel;
        error = Pa_WriteStream(stream, buffer.data(), framesPerBuffer);
        if (error != paNoError) {
            setError(std::string("Audio playback failed: ") +
                     Pa_GetErrorText(error));
            break;
        }
        writtenCharacters_.store(modem.renderedCharacters());
        if (finished) {
            break;
        }
    }

    active_.store(false);
    const PaError stopError = Pa_StopStream(stream);
    if (stopError != paNoError && this->error().empty()) {
        setError(std::string("Could not stop audio output: ") +
                 Pa_GetErrorText(stopError));
    }
    Pa_CloseStream(stream);
    requested_.store(false);
}

}  // namespace rtty
