#include "rtty/modem_catalog.hpp"

#include "rtty/modems/mfsk/receive.hpp"
#include "rtty/modems/mfsk/transmit.hpp"
#include "rtty/modems/rtty/receive.hpp"
#include "rtty/modems/rtty/transmit.hpp"

namespace rtty {
namespace {

constexpr std::array<ModemDescriptor, 3> kModems = {{
    {
        "RTTY",
        "RTTY RX  |  ITA2  |  Goertzel",
        "RTTY TX  |  ITA2  |  audio only",
        "Mark/space power",
        "Tone state",
        ModemFamily::Rtty,
        true,
        true,
        0.0,
        0.0
    },
    {
        "MFSK16",
        "MFSK16 RX  |  16-FSK  |  FEC",
        "MFSK16 TX  |  16-FSK + FEC  |  audio only",
        "16 tones; soft-noise resistant FEC",
        "Varicode + Viterbi FEC",
        ModemFamily::Mfsk,
        false,
        false,
        modems::mfsk::kMfsk16Parameters.baudRate,
        modems::mfsk::kMfsk16Parameters.toneSpacing
    },
    {
        "MFSK32",
        "MFSK32 RX  |  16-FSK  |  FEC",
        "MFSK32 TX  |  16-FSK + FEC  |  audio only",
        "16 tones; soft-noise resistant FEC",
        "Varicode + Viterbi FEC",
        ModemFamily::Mfsk,
        false,
        false,
        modems::mfsk::kMfsk32Parameters.baudRate,
        modems::mfsk::kMfsk32Parameters.toneSpacing
    }
}};

}  // namespace

const std::array<ModemDescriptor, 3>& modemCatalog() {
    return kModems;
}

double modemHalfSpan(const ModemDescriptor& modem, double rttyShift) {
    return modem.family == ModemFamily::Rtty
        ? rttyShift / 2.0 : 7.5 * modem.fixedToneSpacing;
}

std::unique_ptr<ReceiveModem> createReceiveModem(
        const ModemDescriptor& modem, const ModemSettings& settings) {
    if (modem.family == ModemFamily::Rtty) {
        return std::make_unique<modems::rtty::RttyReceiveModem>(
            settings.sampleRate, settings.baudRate,
            settings.centerFrequency - settings.shift / 2.0,
            settings.shift, settings.reversePolarity);
    }
    const modems::mfsk::Parameters parameters{
        modem.fixedBaudRate, modem.fixedToneSpacing
    };
    return std::make_unique<modems::mfsk::ReceiveModem>(
        settings.sampleRate, settings.centerFrequency, parameters);
}

std::unique_ptr<TransmitModem> createTransmitModem(
        const ModemDescriptor& modem, const ModemSettings& settings) {
    if (modem.family == ModemFamily::Rtty) {
        return std::make_unique<modems::rtty::RttyTransmitModem>(
            settings.sampleRate, settings.baudRate,
            settings.centerFrequency, settings.shift,
            settings.reversePolarity);
    }
    const modems::mfsk::Parameters parameters{
        modem.fixedBaudRate, modem.fixedToneSpacing
    };
    return std::make_unique<modems::mfsk::TransmitModem>(
        settings.sampleRate, settings.centerFrequency, parameters);
}

}  // namespace rtty
