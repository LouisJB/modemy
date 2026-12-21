#include "rtty/wav.hpp"

#include <samplerate.h>
#include <sndfile.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <fcntl.h>
#include <stdexcept>
#include <unistd.h>
#include <utility>

namespace rtty {

struct WavReader::Impl {
    SNDFILE* file = nullptr;
    SRC_STATE* resampler = nullptr;
    SF_INFO info{};
    double ratio = 1.0;
    std::vector<float> interleaved;
    std::array<float, 4096> mono{};
    std::string error;
    std::size_t offset = 0;
    std::size_t available = 0;
    sf_count_t framesRead = 0;
    bool eof = false;

    void refill() {
        const sf_count_t frames = sf_readf_float(
            file, interleaved.data(), mono.size());
        if (frames == 0) {
            const int code = sf_error(file);
            if (code != SF_ERR_NO_ERROR) error = sf_error_number(code);
            else if (framesRead < info.frames) error = "Truncated WAV data";
            eof = true;
            return;
        }
        for (sf_count_t i = 0; i < frames; ++i) {
            double sum = 0;
            for (int channel = 0; channel < info.channels; ++channel) {
                const float value = interleaved[
                    static_cast<std::size_t>(i) * info.channels + channel];
                if (!std::isfinite(value)) {
                    error = "WAV contains a non-finite audio sample";
                    eof = true;
                    return;
                }
                sum += value;
            }
            mono[static_cast<std::size_t>(i)] = static_cast<float>(sum / info.channels);
        }
        framesRead += frames;
        offset = 0;
        available = static_cast<std::size_t>(frames);
        eof = framesRead >= info.frames;
    }

    ~Impl() {
        if (resampler != nullptr) src_delete(resampler);
        if (file != nullptr) sf_close(file);
    }
};

WavReader::WavReader(const std::string& path, int outputRate)
    : impl_(std::make_unique<Impl>()) {
    if (outputRate <= 0) throw std::runtime_error("Invalid output sample rate");
    impl_->file = sf_open(path.c_str(), SFM_READ, &impl_->info);
    if (impl_->file == nullptr)
        throw std::runtime_error("Cannot open WAV: " + std::string(sf_strerror(nullptr)));
    const auto major = impl_->info.format & SF_FORMAT_TYPEMASK;
    if ((major != SF_FORMAT_WAV && major != SF_FORMAT_WAVEX)
            || impl_->info.frames <= 0 || impl_->info.samplerate <= 0 || impl_->info.channels < 1
            || impl_->info.channels > 32)
        throw std::runtime_error("Unsupported WAV format or channel count");
    impl_->ratio = static_cast<double>(outputRate) / impl_->info.samplerate;
    if (!src_is_valid_ratio(impl_->ratio))
        throw std::runtime_error("Unsupported WAV sample rate");
    impl_->interleaved.resize(impl_->mono.size() * impl_->info.channels);
    int error = 0;
    impl_->resampler = src_new(SRC_SINC_FASTEST, 1, &error);
    if (impl_->resampler == nullptr)
        throw std::runtime_error("Cannot initialize WAV resampler: " + std::string(src_strerror(error)));
}

WavReader::~WavReader() = default;

std::size_t WavReader::read(float* output, std::size_t count) {
    std::size_t written = 0;
    while (written < count && impl_->error.empty()) {
        if (impl_->available == 0 && !impl_->eof) impl_->refill();
        SRC_DATA data{};
        data.data_in = impl_->mono.data() + impl_->offset;
        data.input_frames = static_cast<long>(impl_->available);
        data.data_out = output + written;
        data.output_frames = static_cast<long>(count - written);
        data.src_ratio = impl_->ratio;
        data.end_of_input = impl_->eof ? 1 : 0;
        const int error = src_process(impl_->resampler, &data);
        if (error != 0) {
            impl_->error = src_strerror(error);
            break;
        }
        impl_->offset += static_cast<std::size_t>(data.input_frames_used);
        impl_->available -= static_cast<std::size_t>(data.input_frames_used);
        written += static_cast<std::size_t>(data.output_frames_gen);
        if (data.input_frames_used == 0 && data.output_frames_gen == 0) break;
    }
    return written;
}

std::string WavReader::error() const {
    return impl_->error;
}

WavRecorder::~WavRecorder() {
    stop();
}

bool WavRecorder::start(const std::string& path, int sampleRate, std::string& error) {
    stop();
    if (path.empty() || sampleRate <= 0) {
        error = "A WAV path and valid sample rate are required";
        return false;
    }
    const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0666);
    if (fd < 0) {
        error = "Cannot create WAV: " + std::string(std::strerror(errno));
        return false;
    }
    SF_INFO info{};
    info.samplerate = sampleRate;
    info.channels = 1;
    info.format = SF_FORMAT_WAV | SF_FORMAT_PCM_16;
    SNDFILE* file = sf_open_fd(fd, SFM_WRITE, &info, SF_TRUE);
    if (file == nullptr) {
        error = "Cannot initialize WAV: " + std::string(sf_strerror(nullptr));
        ::close(fd);
        return false;
    }
    sf_command(file, SFC_SET_CLIPPING, nullptr, SF_TRUE);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        file_ = file;
        error_.clear();
        queue_.clear();
        queuedSamples_ = 0;
        maxQueuedSamples_ = static_cast<std::size_t>(sampleRate) * 4;
        stopping_ = false;
        accepting_ = true;
    }
    worker_ = std::thread(&WavRecorder::run, this);
    error.clear();
    return true;
}

void WavRecorder::write(const float* samples, std::size_t count) {
    if (count == 0) return;
    std::lock_guard<std::mutex> lock(mutex_);
    if (!accepting_) return;
    if (count > maxQueuedSamples_ - queuedSamples_) {
        error_ = "WAV recording stopped: disk could not keep up";
        accepting_ = false;
        stopping_ = true;
    } else {
        queue_.emplace_back(samples, samples + count);
        queuedSamples_ += count;
    }
    ready_.notify_one();
}

void WavRecorder::stop() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        accepting_ = false;
        stopping_ = true;
    }
    ready_.notify_one();
    if (worker_.joinable()) worker_.join();
}

bool WavRecorder::active() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return accepting_;
}

std::string WavRecorder::error() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return error_;
}

void WavRecorder::run() {
    auto* file = static_cast<SNDFILE*>(file_);
    for (;;) {
        std::vector<float> samples;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            ready_.wait(lock, [this] { return stopping_ || !queue_.empty(); });
            if (queue_.empty() && stopping_) break;
            samples = std::move(queue_.front());
            queue_.pop_front();
            queuedSamples_ -= samples.size();
        }
        if (sf_writef_float(file, samples.data(), samples.size())
                != static_cast<sf_count_t>(samples.size())) {
            std::lock_guard<std::mutex> lock(mutex_);
            error_ = "WAV recording failed: " + std::string(sf_strerror(file));
            accepting_ = false;
            stopping_ = true;
            queue_.clear();
            queuedSamples_ = 0;
            break;
        }
    }
    const int error = sf_close(file);
    std::lock_guard<std::mutex> lock(mutex_);
    file_ = nullptr;
    accepting_ = false;
    if (error != SF_ERR_NO_ERROR) {
        if (!error_.empty()) error_ += "; ";
        error_ += "WAV close failed: " + std::string(sf_error_number(error));
    }
}

WavTransmitModem::WavTransmitModem(const std::string& path, int sampleRate)
    : reader_(path, sampleRate) {}

bool WavTransmitModem::enqueueCharacter(char, std::string& error) {
    error = "Text cannot be queued during WAV playback";
    return false;
}

void WavTransmitModem::finishAfterQueue() {}

void WavTransmitModem::requestStop() {
    stop_.store(true);
}

bool WavTransmitModem::render(float* samples, std::size_t count) {
    if (stop_.load()) {
        std::fill_n(samples, count, 0.0F);
        return true;
    }
    const auto read = reader_.read(samples, count);
    std::fill(samples + read, samples + count, 0.0F);
    return read < count;
}

std::string WavTransmitModem::error() const {
    return reader_.error();
}

}  // namespace rtty
