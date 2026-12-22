#include "rtty/audio_capture.hpp"
#include "rtty/wav.hpp"

#include <portaudio.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <chrono>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace rtty {

namespace {
constexpr auto kClipHold = std::chrono::seconds(3);
}

AudioCapture::AudioCapture(ReceiveModem& modem, double sampleRate, Squelch& squelch)
    : modem_(modem), sampleRate_(sampleRate), squelch_(squelch), spectrum_(sampleRate) {}

AudioCapture::~AudioCapture() {
    stop();
}

void AudioCapture::start(int deviceIndex) {
    if (requested_.load()) {
        return;
    }
    prepareStart();
    {
        std::lock_guard<std::mutex> lock(errorMutex_);
        wavPath_.clear();
    }
    requested_.store(true);
    thread_ = std::thread(&AudioCapture::run, this, deviceIndex);
}

void AudioCapture::prepareStart() {
    if (thread_.joinable()) thread_.join();
    setError("");
    rmsAmplitude_.store(0.0);
    clipUntil_.store(std::chrono::steady_clock::time_point::min().time_since_epoch().count());
    squelch_.reset();
    spectrum_.reset();
}

bool AudioCapture::startWav(const std::string& path, std::string& error) {
    std::unique_ptr<WavReader> reader;
    try {
        reader = std::make_unique<WavReader>(path, static_cast<int>(sampleRate_));
    } catch (const std::runtime_error& failure) {
        error = failure.what();
        return false;
    }
    stop();
    prepareStart();
    {
        std::lock_guard<std::mutex> lock(errorMutex_);
        wavPath_ = path;
    }
    requested_.store(true);
    thread_ = std::thread(&AudioCapture::runWav, this, std::move(reader));
    error.clear();
    return true;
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
    return std::chrono::steady_clock::now().time_since_epoch().count() < clipUntil_.load();
}

AudioSpectrum::History AudioCapture::spectrum() const {
    return spectrum_.snapshot();
}

void AudioCapture::setSquelchBand(double centerHz, double halfWidthHz) {
    if (!std::isfinite(centerHz) || centerHz <= 0.0
            || centerHz >= sampleRate_ / 2.0 || !std::isfinite(halfWidthHz)
            || halfWidthHz <= 0.0) {
        throw std::invalid_argument("Invalid squelch analysis band");
    }
    std::lock_guard<std::mutex> lock(bandMutex_);
    bandCenterHz_ = centerHz;
    bandHalfWidthHz_ = halfWidthHz;
}

void AudioCapture::setRsidCenterFrequency(double centerHz) {
    if (std::isfinite(centerHz) && centerHz > 0.0 && centerHz < sampleRate_ / 2.0)
        rsidCenterFrequency_.store(centerHz);
}

void AudioCapture::setRsidCallback(
        std::function<void(const rsid::Detection&)> callback) {
    std::lock_guard<std::mutex> lock(rsidCallbackMutex_);
    rsidCallback_ = std::move(callback);
}

std::string AudioCapture::error() const {
    std::lock_guard<std::mutex> lock(errorMutex_);
    if (error_.empty() && recorder_ != nullptr) return recorder_->error();
    return error_;
}

std::string AudioCapture::wavPath() const {
    std::lock_guard<std::mutex> lock(errorMutex_);
    return wavPath_;
}

void AudioCapture::setRecorder(WavRecorder* recorder) {
    recorder_ = recorder;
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
    rsid::Detector rsidDetector(sampleRate_, rsidCenterFrequency_.load());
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
        processSamples(buffer.data(), buffer.size(), rsidDetector);
    }

    active_.store(false);
    Pa_StopStream(stream);
    Pa_CloseStream(stream);
    requested_.store(false);
}

void AudioCapture::processSamples(const float* samples, std::size_t count,
                                  rsid::Detector& rsidDetector) {
    if (recorder_ != nullptr) recorder_->write(samples, count);
    double sumSquares = 0.0;
    double peak = 0.0;
    for (std::size_t i = 0; i < count; ++i) {
        const double amplitude = std::abs(static_cast<double>(samples[i]));
        sumSquares += amplitude * amplitude;
        peak = std::max(peak, amplitude);
    }
    const double rms = std::sqrt(sumSquares / count);
    rmsAmplitude_.store(rms);
    squelch_.process(rms, count, sampleRate_);
    if (peak >= 0.999) {
        clipUntil_.store((std::chrono::steady_clock::now() + kClipHold)
                             .time_since_epoch().count());
    }
    if (squelch_.status().mode == SquelchMode::Wideband) {
        spectrum_.process(samples, count);
    } else {
        double centerHz;
        double halfWidthHz;
        {
            std::lock_guard<std::mutex> lock(bandMutex_);
            centerHz = bandCenterHz_;
            halfWidthHz = bandHalfWidthHz_;
        }
        if (centerHz > 0.0 && halfWidthHz > 0.0) {
            spectrum_.process(samples, count,
                [&](const AudioSpectrum::Frame& frame, std::size_t elapsed) {
                    const auto levels = spectrumBandLevels(
                        frame, sampleRate_, centerHz, halfWidthHz);
                    squelch_.processBand(levels.signalRms, levels.referenceRms,
                                         levels.referenceAvailable, elapsed, sampleRate_);
                });
        } else {
            setError("Squelch analysis band is not configured");
            requested_.store(false);
            return;
        }
    }
    modem_.process(samples, count);
    rsidDetector.setCenterFrequency(rsidCenterFrequency_.load());
    if (const auto detected = rsidDetector.process(samples, count)) {
        std::function<void(const rsid::Detection&)> callback;
        {
            std::lock_guard<std::mutex> lock(rsidCallbackMutex_);
            callback = rsidCallback_;
        }
        if (callback) callback(*detected);
    }
}

void AudioCapture::runWav(std::unique_ptr<WavReader> reader) {
    modem_.reset();
    rsid::Detector detector(sampleRate_, rsidCenterFrequency_.load());
    active_.store(true);
    std::array<float, 512> buffer{};
    const auto start = std::chrono::steady_clock::now();
    std::size_t total = 0;
    while (requested_.load()) {
        const auto count = reader->read(buffer.data(), buffer.size());
        if (count == 0) break;
        processSamples(buffer.data(), count, detector);
        total += count;
        const auto elapsed = std::chrono::duration<double>(total / sampleRate_);
        std::this_thread::sleep_until(start +
            std::chrono::duration_cast<std::chrono::steady_clock::duration>(elapsed));
    }
    if (!reader->error().empty()) setError("WAV input failed: " + reader->error());
    active_.store(false);
    requested_.store(false);
}

}  // namespace rtty
