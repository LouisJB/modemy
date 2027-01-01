#include <portaudio.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <thread>
#include <memory>

#include "rtty/modem_catalog.hpp"
#include "rtty/modems/rtty/transmit.hpp"
#include "rtty/modems/psk/transmit.hpp"

extern "C" {

PaError Pa_Initialize() { return paNoError; }
PaError Pa_Terminate() { return paNoError; }
PaDeviceIndex Pa_GetDeviceCount() { return 3; }
PaDeviceIndex Pa_GetDefaultOutputDevice() { return 0; }

const PaDeviceInfo* Pa_GetDeviceInfo(PaDeviceIndex device) {
    static const std::array<PaDeviceInfo, 3> devices = [] {
        std::array<PaDeviceInfo, 3> result{};
        result[0].name = "Output only";
        result[0].maxInputChannels = std::getenv("MODEMY_TEST_INPUT_ZERO") ? 1 : 0;
        result[0].maxOutputChannels = 1;
        result[1].name = "Input A";
        result[1].maxInputChannels = 1;
        result[2].name = "Input B";
        result[2].maxInputChannels = 1;
        return result;
    }();
    if (device < 0 || device >= 3) {
        return nullptr;
    }
    return &devices[device];
}

const PaHostApiInfo* Pa_GetHostApiInfo(PaHostApiIndex) {
    static const PaHostApiInfo host = [] {
        PaHostApiInfo result{};
        result.name = "Fake Audio";
        return result;
    }();
    return &host;
}

const char* Pa_GetErrorText(PaError) { return "Fake audio error"; }
const char* Pa_GetVersionText() { return "Fake PortAudio"; }

PaError Pa_OpenStream(PaStream** stream, const PaStreamParameters*,
                      const PaStreamParameters*, double, unsigned long,
                      PaStreamFlags, PaStreamCallback*, void*) {
    *stream = nullptr;
    return paNoError;
}

PaError Pa_StartStream(PaStream*) { return paNoError; }
const PaStreamInfo* Pa_GetStreamInfo(PaStream*) {
    static PaStreamInfo info{};
    info.outputLatency = 0.1;
    return &info;
}
PaError Pa_StopStream(PaStream*) { return paNoError; }
PaError Pa_AbortStream(PaStream*) { return paNoError; }
PaError Pa_CloseStream(PaStream*) { return paNoError; }

PaError Pa_WriteStream(PaStream*, const void* buffer, unsigned long frames) {
    if (std::getenv("MODEMY_TEST_VERIFY_SILENCE")) {
        const auto* samples = static_cast<const float*>(buffer);
        if (std::any_of(samples, samples + frames, [](float sample) {
                return sample != 0.0F;
            })) {
            return paInternalError;
        }
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    if (std::getenv("MODEMY_TEST_AUDIO_WRITE_FAIL")) return paInternalError;
    if (std::getenv("MODEMY_TEST_AUDIO_UNDERFLOW")) {
        static bool reported = false;
        if (!reported) {
            reported = true;
            return paOutputUnderflowed;
        }
    }
    return paNoError;
}

PaError Pa_ReadStream(PaStream*, void* buffer, unsigned long frames) {
    auto* samples = static_cast<float*>(buffer);
    if (const char* mode = std::getenv("MODEMY_TEST_PSK")) {
        if (mode[0] == 'R') {
            static const auto transmitter = [] {
                const auto& catalog = rtty::modemCatalog();
                const auto found = std::find_if(catalog.begin(), catalog.end(),
                    [](const auto& entry) { return entry.name == "MFSK16"; });
                auto result = rtty::createTransmitModem(*found,
                    {48000, found->fixedBaudRate, 2210, 170, false, true});
                std::string encodeError;
                for (int i = 0; i < 100; ++i)
                    result->enqueueCharacter('Q', encodeError);
                return result;
            }();
            transmitter->render(samples, frames);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            return paNoError;
        }
        static rtty::modems::psk::TransmitModem transmitter(
            48000, 2222, mode[0] == '6' ? 62.5 : 31.25);
        static const bool queued = [] {
            std::string error;
            for (int i = 0; i < 1000; ++i) {
                if (!transmitter.enqueueCharacter('Q', error)) {
                    return false;
                }
            }
            return true;
        }();
        if (!queued) {
            return paInternalError;
        }
        transmitter.render(samples, frames);
        for (unsigned long i = 0; i < frames; ++i) {
            samples[i] *= 0.1F;
        }
    } else if (std::getenv("MODEMY_TEST_SIGNAL")) {
        static rtty::modems::rtty::RttyTransmitModem transmitter(48000, 45.45, 2210, 170);
        static const bool queued = [] {
            std::string error;
            for (int i = 0; i < 1000; ++i) {
                if (!transmitter.enqueueCharacter('Q', error)) {
                    return false;
                }
            }
            return true;
        }();
        if (!queued) {
            return paInternalError;
        }
        transmitter.render(samples, frames);
        for (unsigned long i = 0; i < frames; ++i) {
            samples[i] *= 0.1F;
        }
    } else {
        std::fill_n(samples, frames, 0.0F);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    return paNoError;
}

}
