#pragma once

#include "rtty/modem.hpp"
#include "rtty/modems/mfsk/wire.hpp"

#include <array>
#include <memory>
#include <string_view>

namespace rtty {

enum class ModemFamily {
    Rtty,
    Mfsk,
    Psk,
    DominoEx,
    Olivia,
    Contestia,
    Thor,
    Mt63,
    Scamp,
    Ft8,
    Ft4,
    Wspr,
    Cw
};

struct ModemDescriptor {
    std::string_view name;
    std::string_view receiveTitle;
    std::string_view transmitTitle;
    std::string_view signalDescription;
    std::string_view detectorDescription;
    std::string_view rangeLabel;
    ModemFamily family;
    bool adjustableBaud;
    bool adjustablePolarity;
    double fixedBaudRate;
    double fixedRangeValue;
    double fixedHalfSpan;
    bool transmitSupported = true;
    bool receiveSupported = true;
};

struct ModemSettings {
    double sampleRate;
    double baudRate;
    double centerFrequency;
    double shift;
    bool reversePolarity;
    bool transmitRsidEnabled = false;
    double cwWordsPerMinute = 20.0;
};

const std::array<ModemDescriptor, 21>& modemCatalog();
double modemRangeValue(const ModemDescriptor& modem, double rttyShift);
double modemHalfSpan(const ModemDescriptor& modem, double rttyShift);
std::unique_ptr<ReceiveModem> createReceiveModem(
    const ModemDescriptor& modem, const ModemSettings& settings);
// WSPR TX requires a validated message and is constructed separately.
std::unique_ptr<TransmitModem> createTransmitModem(
    const ModemDescriptor& modem, const ModemSettings& settings);

}  // namespace rtty
