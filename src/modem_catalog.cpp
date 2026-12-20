#include "rtty/modem_catalog.hpp"

#include "rtty/modems/dominoex/receive.hpp"
#include "rtty/modems/dominoex/transmit.hpp"
#include "rtty/modems/dominoex/wire.hpp"
#include "rtty/modems/mfsk/receive.hpp"
#include "rtty/modems/mfsk/transmit.hpp"
#include "rtty/modems/olivia/receive.hpp"
#include "rtty/modems/olivia/transmit.hpp"
#include "rtty/modems/psk/receive.hpp"
#include "rtty/modems/psk/transmit.hpp"
#include "rtty/modems/psk/wire.hpp"
#include "rtty/modems/rtty/receive.hpp"
#include "rtty/modems/rtty/transmit.hpp"
#include "rtty/modems/thor/receive.hpp"
#include "rtty/modems/thor/transmit.hpp"

namespace rtty {
namespace {

constexpr std::array<ModemDescriptor, 11> kModems = {{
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
        "Olivia 8/250 RX  |  experimental",
        "Olivia 8/250 TX  |  experimental",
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
        "Olivia 8/500 RX  |  experimental",
        "Olivia 8/500 TX  |  experimental",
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
    }
}};

}  // namespace

const std::array<ModemDescriptor, 11>& modemCatalog() {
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
            settings.sampleRate, settings.centerFrequency);
    }
    if (modem.family == ModemFamily::Olivia || modem.family == ModemFamily::Contestia) {
        return std::make_unique<modems::olivia::ReceiveModem>(
            settings.sampleRate, settings.centerFrequency, modems::olivia::Parameters{
                modem.fixedBaudRate, modem.family == ModemFamily::Contestia
            });
    }
    return std::make_unique<modems::psk::ReceiveModem>(
        settings.sampleRate, settings.centerFrequency, modem.fixedBaudRate);
}

std::unique_ptr<TransmitModem> createTransmitModem(
        const ModemDescriptor& modem, const ModemSettings& settings) {
    if (modem.family == ModemFamily::Rtty) {
        const double baudRate = modem.adjustableBaud
            ? settings.baudRate : modem.fixedBaudRate;
        return std::make_unique<modems::rtty::RttyTransmitModem>(
            settings.sampleRate, baudRate, settings.centerFrequency,
            modemRangeValue(modem, settings.shift),
            settings.reversePolarity);
    }
    if (modem.family == ModemFamily::Mfsk) {
        const modems::mfsk::Parameters parameters{
            modem.fixedBaudRate, modem.fixedRangeValue
        };
        return std::make_unique<modems::mfsk::TransmitModem>(
            settings.sampleRate, settings.centerFrequency, parameters);
    }
    if (modem.family == ModemFamily::DominoEx) {
        return std::make_unique<modems::dominoex::TransmitModem>(
            settings.sampleRate, settings.centerFrequency);
    }
    if (modem.family == ModemFamily::Thor) {
        return std::make_unique<modems::thor::TransmitModem>(
            settings.sampleRate, settings.centerFrequency);
    }
    if (modem.family == ModemFamily::Olivia || modem.family == ModemFamily::Contestia) {
        return std::make_unique<modems::olivia::TransmitModem>(
            settings.sampleRate, settings.centerFrequency, modems::olivia::Parameters{
                modem.fixedBaudRate, modem.family == ModemFamily::Contestia
            });
    }
    return std::make_unique<modems::psk::TransmitModem>(
        settings.sampleRate, settings.centerFrequency, modem.fixedBaudRate);
}

}  // namespace rtty
