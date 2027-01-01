#include "rtty/modem_catalog.hpp"
#include "rtty/rsid.hpp"
#include "rtty/modems/ft8/receive.hpp"
#include "rtty/modems/wspr/receive.hpp"
#include "rtty/modems/cw/transmit.hpp"

#include "rtty/modems/dominoex/receive.hpp"
#include "rtty/modems/dominoex/transmit.hpp"
#include "rtty/modems/dominoex/wire.hpp"
#include "rtty/modems/mfsk/receive.hpp"
#include "rtty/modems/mfsk/transmit.hpp"
#include "rtty/modems/mt63/receive.hpp"
#include "rtty/modems/mt63/transmit.hpp"
#include "rtty/modems/olivia/receive.hpp"
#include "rtty/modems/olivia/transmit.hpp"
#include "rtty/modems/psk/receive.hpp"
#include "rtty/modems/psk/robust.hpp"
#include "rtty/modems/psk/transmit.hpp"
#include "rtty/modems/psk/wire.hpp"
#include "rtty/modems/rtty/receive.hpp"
#include "rtty/modems/rtty/transmit.hpp"
#include "rtty/modems/scamp/modem.hpp"
#include "rtty/modems/thor/receive.hpp"
#include "rtty/modems/thor/transmit.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>
#include <vector>

namespace rtty {
namespace {

class RsidTransmitModem final : public TransmitModem {
public:
    RsidTransmitModem(std::unique_ptr<TransmitModem> modem,
                      double sampleRate, double centerFrequency, int code)
        : modem_(std::move(modem)) {
        constexpr double kPi = 3.14159265358979323846;
        const auto symbols = rsid::encode(code);
        const auto symbolSamples = static_cast<std::size_t>(
            std::floor(sampleRate / rsid::kSymbolRate));
        prefix_.assign(symbolSamples * (5 + rsid::kSymbolCount), 0.0F);
        double phase = 0.0;
        const std::size_t dataOffset = symbolSamples * 5;
        for (std::size_t symbol = 0; symbol < symbols.size(); ++symbol) {
            // Match fldigi's tone 7 at the configured audio center.
            const double frequency = centerFrequency
                + (static_cast<double>(symbols[symbol]) - 7.0) * rsid::kToneSpacing;
            const double phaseStep = 2.0 * kPi * frequency / sampleRate;
            const std::size_t offset = dataOffset + symbol * symbolSamples;
            for (std::size_t index = 0; index < symbolSamples; ++index) {
                phase += phaseStep;
                if (phase > 2.0 * kPi) phase -= 2.0 * kPi;
                prefix_[offset + index] = static_cast<float>(std::sin(phase));
            }
        }
    }

    bool enqueueCharacter(char character, std::string& error) override {
        return modem_->enqueueCharacter(character, error);
    }
    void finishAfterQueue() override { modem_->finishAfterQueue(); }
    void requestStop() override { modem_->requestStop(); }
    bool render(float* samples, std::size_t count) override {
        if (count == 0) return modem_->render(samples, count);
        const std::size_t copied = std::min(count, prefix_.size() - prefixOffset_);
        if (copied != 0) {
            std::copy_n(prefix_.data() + prefixOffset_, copied, samples);
            prefixOffset_ += copied;
        }
        if (copied == count) return false;
        return modem_->render(samples + copied, count - copied);
    }
    std::uint64_t queuedCharacters() const override {
        return modem_->queuedCharacters();
    }
    std::uint64_t renderedCharacters() const override {
        return modem_->renderedCharacters();
    }

private:
    std::unique_ptr<TransmitModem> modem_;
    std::vector<float> prefix_;
    std::size_t prefixOffset_ = 0;
};

constexpr std::array<ModemDescriptor, 21> kModems = {{
    {
        "RTTY",
        "RTTY RX  |  ITA2  |  Goertzel",
        "RTTY TX  |  ITA2  |  audio only",
        "Mark/space power",
        "Tone state",
        "Shift",
        ModemFamily::Rtty,
        true,
        true,
        0.0,
        0.0,
        0.0
    },
    {
        "RTTY WX",
        "RTTY WX RX  |  50 baud  |  ITA2",
        "RTTY WX TX  |  50 baud  |  ITA2",
        "Mark/space power",
        "Tone state",
        "Shift",
        ModemFamily::Rtty,
        false,
        true,
        50.0,
        450.0,
        225.0
    },
    {
        "MFSK16",
        "MFSK16 RX  |  16-FSK  |  FEC",
        "MFSK16 TX  |  16-FSK + FEC  |  audio only",
        "16 tones; soft-noise resistant FEC",
        "Varicode + Viterbi FEC",
        "Spacing",
        ModemFamily::Mfsk,
        false,
        false,
        modems::mfsk::kMfsk16Parameters.baudRate,
        modems::mfsk::kMfsk16Parameters.toneSpacing,
        7.5 * modems::mfsk::kMfsk16Parameters.toneSpacing
    },
    {
        "MFSK32",
        "MFSK32 RX  |  16-FSK  |  FEC",
        "MFSK32 TX  |  16-FSK + FEC  |  audio only",
        "16 tones; soft-noise resistant FEC",
        "Varicode + Viterbi FEC",
        "Spacing",
        ModemFamily::Mfsk,
        false,
        false,
        modems::mfsk::kMfsk32Parameters.baudRate,
        modems::mfsk::kMfsk32Parameters.toneSpacing,
        7.5 * modems::mfsk::kMfsk32Parameters.toneSpacing
    },
    {
        "BPSK31",
        "BPSK31 RX  |  Differential BPSK  |  Varicode",
        "BPSK31 TX  |  Differential BPSK  |  audio only",
        "31.25 baud; raised-cosine phase shaping",
        "Preamble timing + envelope detector",
        "BW",
        ModemFamily::Psk,
        false,
        false,
        modems::psk::kBaudRate,
        modems::psk::kBandwidth,
        modems::psk::kBandwidth / 2.0
    },
    {
        "BPSK63",
        "BPSK63 RX  |  Differential BPSK  |  Varicode",
        "BPSK63 TX  |  Differential BPSK  |  audio only",
        "62.50 baud; raised-cosine phase shaping",
        "Preamble timing + envelope detector",
        "BW",
        ModemFamily::Psk,
        false,
        false,
        modems::psk::kBpsk63BaudRate,
        modems::psk::kBpsk63BaudRate,
        modems::psk::kBpsk63BaudRate / 2.0
    },
    {
        "PSK125R",
        "PSK125R RX  |  BPSK  |  FEC",
        "PSK125R TX  |  BPSK + FEC  |  audio only",
        "125 baud; rate-1/2 FEC",
        "MFSK varicode + interleaved Viterbi",
        "BW",
        ModemFamily::Psk,
        false,
        false,
        modems::psk::kPsk125rBaudRate,
        modems::psk::kPsk125rBaudRate,
        modems::psk::kPsk125rBaudRate / 2.0
    },
    {
        "SCAMPFSK",
        "SCAMPFSK RX  |  2-FSK  |  FEC  |  experimental",
        "SCAMPFSK TX  |  2-FSK + FEC  |  experimental",
        "33.33 baud; 66.67 Hz shift",
        "SCAMP frames + Golay FEC",
        "BW",
        ModemFamily::Scamp,
        false,
        false,
        modems::scamp::kBaudRate,
        2.0 * modems::scamp::kShift,
        modems::scamp::kShift
    },
    {
        "DominoEX11",
        "DominoEX11 RX  |  IFK+  |  Varicode",
        "DominoEX11 TX  |  IFK+  |  audio only",
        "18-tone IFK+; 10.77 symbols/s",
        "Auto normal/reverse header lock",
        "BW",
        ModemFamily::DominoEx,
        false,
        false,
        modems::dominoex::kBaudRate,
        modems::dominoex::kBandwidth,
        modems::dominoex::kHalfSpan
    },
    {
        "Olivia 8/250",
        "Olivia 8/250 RX  |  FEC",
        "Olivia 8/250 TX  |  FEC",
        "8 tones; 31.25 Hz spacing",
        "Walsh FEC; block synchronization",
        "BW",
        ModemFamily::Olivia,
        false,
        false,
        modems::olivia::kOlivia8_250Parameters.baudRate,
        250.0,
        125.0
    },
    {
        "Olivia 8/500",
        "Olivia 8/500 RX  |  FEC",
        "Olivia 8/500 TX  |  FEC",
        "8 tones; 62.5 Hz spacing",
        "Walsh FEC; block synchronization",
        "BW",
        ModemFamily::Olivia,
        false,
        false,
        modems::olivia::kOlivia8_500Parameters.baudRate,
        500.0,
        250.0
    },
    {
        "Contestia 8/250",
        "Contestia 8/250 RX  |  experimental",
        "Contestia 8/250 TX  |  experimental",
        "8 tones; 31.25 Hz spacing",
        "Walsh FEC; block synchronization",
        "BW",
        ModemFamily::Contestia,
        false,
        false,
        31.25,
        250.0,
        125.0
    },
    {
        "Contestia 8/500",
        "Contestia 8/500 RX  |  experimental",
        "Contestia 8/500 TX  |  experimental",
        "8 tones; 62.5 Hz spacing",
        "Walsh FEC; block synchronization",
        "BW",
        ModemFamily::Contestia,
        false,
        false,
        modems::olivia::kContestia8_500Parameters.baudRate,
        500.0,
        250.0
    },
    {
        "THOR16",
        "THOR16 RX  |  18-tone IFK+  |  FEC",
        "THOR16 TX  |  18-tone IFK+ + FEC  |  audio only",
        "18-tone IFK+; 15.625 symbols/s",
        "Varicode + Viterbi FEC",
        "BW",
        ModemFamily::Thor,
        false,
        false,
        modems::thor::kBaudRate,
        modems::thor::kBandwidth,
        modems::thor::kHalfSpan
    },
    {
        "THOR22",
        "THOR22 RX  |  18-tone IFK+  |  FEC",
        "THOR22 TX  |  18-tone IFK+ + FEC  |  audio only",
        "18-tone IFK+; 21.53 symbols/s",
        "Varicode + Viterbi FEC",
        "BW",
        ModemFamily::Thor,
        false,
        false,
        modems::thor::kThor22Parameters.baudRate,
        modems::thor::kToneCount * modems::thor::kThor22Parameters.toneSpacing,
        9.0 * modems::thor::kThor22Parameters.toneSpacing
    },
    {
        "MT63-1000L",
        "MT63-1000L RX  |  experimental",
        "MT63-1000L TX  |  experimental",
        "64 carriers; 1000 Hz bandwidth",
        "Walsh FEC; long interleave",
        "BW",
        ModemFamily::Mt63,
        false,
        false,
        10.0,
        1000.0,
        500.0
    },
    {
        "FT4 Monitor",
        "FT4 RX  |  4-GFSK  |  RX only",
        "FT4 is receive-only",
        "7.5-second FT4 slot monitor, 200-3000 Hz",
        "Full-band FT4 decoder",
        "Hz",
        ModemFamily::Ft4,
        false,
        false,
        1.0 / 0.048,
        3000.0,
        1500.0,
        false
    },
    {
        "FT8 Monitor",
        "FT8 RX  |  8-GFSK  |  RX only",
        "FT8 is receive-only",
        "15-second FT8 slot monitor, 200-3000 Hz",
        "Full-band FT8 decoder",
        "Hz",
        ModemFamily::Ft8,
        false,
        false,
        6.25,
        3000.0,
        1500.0,
        false
    },
    {
        "WSPR-2 Monitor",
        "WSPR-2 RX  |  4-FSK  |  experimental RX only",
        "WSPR-2 is receive-only",
        "2-minute WSPR slot monitor, 1250-1750 Hz",
        "WSPR sync + sequential FEC",
        "Hz",
        ModemFamily::Wspr,
        false,
        false,
        12000.0 / 8192.0,
        500.0,
        250.0,
        false
    },
    {
        "WSPR-2 TX",
        "WSPR-2 TX is transmit-only",
        "WSPR-2 TX  |  4-FSK  |  experimental",
        "Two-minute UTC-scheduled WSPR transmission",
        "TX only",
        "BW",
        ModemFamily::Wspr,
        false,
        false,
        12000.0 / 8192.0,
        4.0 * 12000.0 / 8192.0,
        1.5 * 12000.0 / 8192.0,
        true,
        false
    },
    {
        "CW",
        "CW is transmit-only",
        "CW TX  |  Morse  |  audio only",
        "Keyed audio",
        "TX only",
        "Rise",
        ModemFamily::Cw,
        false,
        false,
        0.0,
        5.0,
        100.0,
        true,
        false
    }
}};

}  // namespace

const std::array<ModemDescriptor, 21>& modemCatalog() {
    return kModems;
}

double modemRangeValue(const ModemDescriptor& modem, double rttyShift) {
    return modem.family == ModemFamily::Rtty && modem.fixedRangeValue == 0.0
        ? rttyShift : modem.fixedRangeValue;
}

double modemHalfSpan(const ModemDescriptor& modem, double rttyShift) {
    return modem.family == ModemFamily::Rtty
        ? modemRangeValue(modem, rttyShift) / 2.0 : modem.fixedHalfSpan;
}

std::unique_ptr<ReceiveModem> createReceiveModem(
        const ModemDescriptor& modem, const ModemSettings& settings) {
    if (!modem.receiveSupported) {
        throw std::invalid_argument("Selected modem is transmit-only");
    }
    if (modem.family == ModemFamily::Ft8 || modem.family == ModemFamily::Ft4) {
        return std::make_unique<modems::ft8::ReceiveModem>(
            settings.sampleRate, modem.family == ModemFamily::Ft4
                ? modems::ft8::Protocol::Ft4 : modems::ft8::Protocol::Ft8);
    }
    if (modem.family == ModemFamily::Wspr) {
        return std::make_unique<modems::wspr::ReceiveModem>(settings.sampleRate);
    }
    if (modem.family == ModemFamily::Rtty) {
        const double baudRate = modem.adjustableBaud
            ? settings.baudRate : modem.fixedBaudRate;
        const double shift = modemRangeValue(modem, settings.shift);
        return std::make_unique<modems::rtty::RttyReceiveModem>(
            settings.sampleRate, baudRate,
            settings.centerFrequency - shift / 2.0,
            shift, settings.reversePolarity);
    }
    if (modem.family == ModemFamily::Mfsk) {
        const modems::mfsk::Parameters parameters{
            modem.fixedBaudRate, modem.fixedRangeValue
        };
        return std::make_unique<modems::mfsk::ReceiveModem>(
            settings.sampleRate, settings.centerFrequency, parameters);
    }
    if (modem.family == ModemFamily::DominoEx) {
        return std::make_unique<modems::dominoex::ReceiveModem>(
            settings.sampleRate, settings.centerFrequency);
    }
    if (modem.family == ModemFamily::Thor) {
        return std::make_unique<modems::thor::ReceiveModem>(
            settings.sampleRate, settings.centerFrequency,
            modems::thor::Parameters{modem.fixedBaudRate, modem.fixedBaudRate});
    }
    if (modem.family == ModemFamily::Mt63) {
        return std::make_unique<modems::mt63::ReceiveModem>(
            settings.sampleRate, settings.centerFrequency);
    }
    if (modem.family == ModemFamily::Scamp) {
        return std::make_unique<modems::scamp::ReceiveModem>(
            settings.sampleRate, settings.centerFrequency);
    }
    if (modem.family == ModemFamily::Olivia || modem.family == ModemFamily::Contestia) {
        return std::make_unique<modems::olivia::ReceiveModem>(
            settings.sampleRate, settings.centerFrequency, modems::olivia::Parameters{
                modem.fixedBaudRate, modem.family == ModemFamily::Contestia
            });
    }
    return std::make_unique<modems::psk::ReceiveModem>(
        settings.sampleRate, settings.centerFrequency, modem.fixedBaudRate,
        modem.name == "PSK125R");
}

std::unique_ptr<TransmitModem> createTransmitModem(
        const ModemDescriptor& modem, const ModemSettings& settings) {
    if (!modem.transmitSupported) {
        throw std::invalid_argument("Selected modem is receive-only");
    }
    if (modem.family == ModemFamily::Wspr) {
        throw std::invalid_argument("WSPR requires a validated scheduled message");
    }
    std::unique_ptr<TransmitModem> transmitter;
    if (modem.family == ModemFamily::Cw) {
        transmitter = std::make_unique<modems::cw::TransmitModem>(
            settings.sampleRate, settings.centerFrequency, settings.cwWordsPerMinute);
    } else if (modem.family == ModemFamily::Rtty) {
        const double baudRate = modem.adjustableBaud
            ? settings.baudRate : modem.fixedBaudRate;
        transmitter = std::make_unique<modems::rtty::RttyTransmitModem>(
            settings.sampleRate, baudRate, settings.centerFrequency,
            modemRangeValue(modem, settings.shift),
            settings.reversePolarity);
    } else if (modem.family == ModemFamily::Mfsk) {
        const modems::mfsk::Parameters parameters{
            modem.fixedBaudRate, modem.fixedRangeValue
        };
        transmitter = std::make_unique<modems::mfsk::TransmitModem>(
            settings.sampleRate, settings.centerFrequency, parameters);
    } else if (modem.family == ModemFamily::DominoEx) {
        transmitter = std::make_unique<modems::dominoex::TransmitModem>(
            settings.sampleRate, settings.centerFrequency);
    } else if (modem.family == ModemFamily::Thor) {
        transmitter = std::make_unique<modems::thor::TransmitModem>(
            settings.sampleRate, settings.centerFrequency,
            modems::thor::Parameters{modem.fixedBaudRate, modem.fixedBaudRate});
    } else if (modem.family == ModemFamily::Mt63) {
        transmitter = std::make_unique<modems::mt63::TransmitModem>(
            settings.sampleRate, settings.centerFrequency);
    } else if (modem.family == ModemFamily::Scamp) {
        transmitter = std::make_unique<modems::scamp::TransmitModem>(
            settings.sampleRate, settings.centerFrequency);
    } else if (modem.family == ModemFamily::Olivia
            || modem.family == ModemFamily::Contestia) {
        transmitter = std::make_unique<modems::olivia::TransmitModem>(
            settings.sampleRate, settings.centerFrequency, modems::olivia::Parameters{
                modem.fixedBaudRate, modem.family == ModemFamily::Contestia
            });
    } else {
        transmitter = std::make_unique<modems::psk::TransmitModem>(
            settings.sampleRate, settings.centerFrequency, modem.fixedBaudRate,
            modem.name == "PSK125R");
    }
    if (settings.transmitRsidEnabled) {
        if (const auto code = rsid::codeForMode(modem.name,
                                                modem.adjustableBaud
                                                    ? settings.baudRate
                                                    : modem.fixedBaudRate)) {
            return std::make_unique<RsidTransmitModem>(std::move(transmitter),
                settings.sampleRate, settings.centerFrequency, *code);
        }
    }
    return transmitter;
}

}  // namespace rtty
