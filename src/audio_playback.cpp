#include "rtty/audio_playback.hpp"
#include "rtty/audio_level.hpp"
#include "rtty/wav.hpp"

#include <portaudio.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <functional>

namespace rtty {

AudioPlayback::AudioPlayback(double sampleRate) : sampleRate_(sampleRate) {}

AudioPlayback::~AudioPlayback() {
    stop();
}

void AudioPlayback::start(int deviceIndex, TransmitModem& modem, Ptt* ptt,
                          std::optional<std::chrono::system_clock::time_point> audioStart) {
    if (requested_.load()) {
        return;
    }
    if (pttFault_.load()) {
        setError("PTT release failed; check the radio and restart the app");
        return;
    }
    if (thread_.joinable()) {
        thread_.join();
    }
    setError("");
    modem_ = &modem;
    writtenCharacters_.store(0);
    finishing_.store(false);
    underflowed_.store(false);
    stopRequested_.store(false);
    requested_.store(true);
    thread_ = std::thread(&AudioPlayback::run, this, deviceIndex,
                          std::ref(modem), ptt, audioStart);
}

void AudioPlayback::stop() {
    if (thread_.joinable()) {
        {
            std::lock_guard<std::mutex> lock(stopMutex_);
            stopRequested_.store(true);
        }
        modem_->requestStop();
        stopCondition_.notify_all();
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

bool AudioPlayback::underflowed() const {
    return underflowed_.load();
}

bool AudioPlayback::pttKeyed() const {
    return pttKeyed_.load();
}

bool AudioPlayback::pttFault() const {
    return pttFault_.load();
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
    if (error_.empty() && recorder_ != nullptr) return recorder_->error();
    return error_;
}

void AudioPlayback::setRecorder(WavRecorder* recorder) {
    recorder_ = recorder;
}

void AudioPlayback::clearError() {
    if (!pttFault_.load()) {
        setError("");
    }
}

void AudioPlayback::setError(const std::string& message) {
    std::lock_guard<std::mutex> lock(errorMutex_);
    error_ = message;
}

void AudioPlayback::appendError(const std::string& message) {
    std::lock_guard<std::mutex> lock(errorMutex_);
    if (!error_.empty()) {
        error_ += "; ";
    }
    error_ += message;
}

void AudioPlayback::run(int deviceIndex, TransmitModem& modem, Ptt* ptt,
                        std::optional<std::chrono::system_clock::time_point> audioStart) {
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
    outputParameters.suggestedLatency = std::max(deviceInfo->defaultLowOutputLatency, 0.1);
    outputParameters.hostApiSpecificStreamInfo = nullptr;

    constexpr unsigned long framesPerBuffer = 512;
    constexpr unsigned long initialFrames = framesPerBuffer * 8;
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

    bool pttAttempted = false;
    bool ready = !stopRequested_.load();
    if (ready && ptt != nullptr) {
        pttAttempted = true;
        std::string pttError;
        ready = ptt->key(pttError);
        if (!ready) {
            appendError(pttError.empty() ? "Could not assert PTT" : pttError);
        } else {
            pttKeyed_.store(true);
            std::unique_lock<std::mutex> lock(stopMutex_);
            stopCondition_.wait_for(lock, std::chrono::milliseconds(200),
                                    [this] { return stopRequested_.load(); });
            ready = !stopRequested_.load();
        }
    }

    std::array<float, initialFrames> buffer{};
    unsigned long frames = initialFrames;
    float currentOutputLevel = outputLevel_.load();
    bool finished = false;
    if (ready) {
        finished = modem.render(buffer.data(), frames);
        const float targetOutputLevel = outputLevel_.load();
        applyOutputLevel(buffer.data(), frames, currentOutputLevel, targetOutputLevel);
        currentOutputLevel = targetOutputLevel;
        ready = !stopRequested_.load();
    }

    std::optional<std::chrono::system_clock::time_point> scheduledDeadline;
    if (ready && audioStart) {
        const PaStreamInfo* info = Pa_GetStreamInfo(stream);
        if (info == nullptr || !std::isfinite(info->outputLatency)
                || info->outputLatency < 0.0 || info->outputLatency > 1.0) {
            appendError("Cannot schedule TX: audio output latency unavailable or excessive");
            ready = false;
        } else {
            using namespace std::chrono;
            const auto deadline = *audioStart - duration_cast<system_clock::duration>(
                duration<double>(info->outputLatency));
            scheduledDeadline = deadline;
            const auto wallStart = system_clock::now();
            const auto steadyStart = steady_clock::now();
            const auto steadyDeadline = steadyStart
                + duration_cast<steady_clock::duration>(deadline - wallStart);
            {
                std::unique_lock<std::mutex> lock(stopMutex_);
                stopCondition_.wait_until(lock, steadyDeadline,
                                         [this] { return stopRequested_.load(); });
            }
            const auto wallNow = system_clock::now();
            const auto steadyNow = steady_clock::now();
            const auto clockDifference = (wallNow - wallStart)
                - duration_cast<system_clock::duration>(steadyNow - steadyStart);
            if (stopRequested_.load()) {
                ready = false;
            } else if (std::abs(duration<double>(clockDifference).count()) > 0.1
                    || wallNow > deadline + milliseconds(100)) {
                appendError("Cannot schedule TX: UTC clock changed or audio start was late");
                ready = false;
            }
        }
    }

    bool streamStarted = false;
    if (ready) {
        error = Pa_StartStream(stream);
        if (error != paNoError) {
            appendError(std::string("Could not start audio output: ") +
                        Pa_GetErrorText(error));
            ready = false;
        } else {
            streamStarted = true;
        }
    }
    if (ready && scheduledDeadline
            && std::chrono::system_clock::now() > *scheduledDeadline + std::chrono::milliseconds(100)) {
        appendError("Cannot schedule TX: audio stream started late");
        ready = false;
    }

    if (ready && !stopRequested_.load()) {
        active_.store(true);
        while (requested_.load()) {
            error = Pa_WriteStream(stream, buffer.data(), frames);
            if (error == paOutputUnderflowed) {
                underflowed_.store(true);
            } else if (error != paNoError) {
                appendError(std::string("Audio playback failed: ") +
                            Pa_GetErrorText(error));
                break;
            }
            if (recorder_ != nullptr) recorder_->write(buffer.data(), frames);
            writtenCharacters_.store(modem.renderedCharacters());
            if (finished) {
                break;
            }
            frames = framesPerBuffer;
            finished = modem.render(buffer.data(), frames);
            const float targetOutputLevel = outputLevel_.load();
            applyOutputLevel(buffer.data(), frames, currentOutputLevel,
                             targetOutputLevel);
            currentOutputLevel = targetOutputLevel;
        }
    }

    active_.store(false);
    if (streamStarted) {
        const PaError stopError = Pa_StopStream(stream);
        if (stopError != paNoError) {
            appendError(std::string("Could not stop audio output: ") +
                        Pa_GetErrorText(stopError));
            const PaError abortError = Pa_AbortStream(stream);
            if (abortError != paNoError) {
                appendError(std::string("Could not abort audio output: ") +
                            Pa_GetErrorText(abortError));
            }
        }
    }
    const PaError closeError = Pa_CloseStream(stream);
    if (closeError != paNoError) {
        appendError(std::string("Could not close audio output: ") +
                    Pa_GetErrorText(closeError));
    }
    if (pttAttempted) {
        std::string pttError;
        if (!ptt->unkey(pttError)) {
            pttKeyed_.store(true);
            pttFault_.store(true);
            appendError(pttError.empty()
                ? "PTT release failed; radio may still be keyed" : pttError);
        } else {
            pttKeyed_.store(false);
        }
    }
    requested_.store(false);
}

}  // namespace rtty
