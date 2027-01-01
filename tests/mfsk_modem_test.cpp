#include "rtty/modem_catalog.hpp"
#include "rtty/modems/mfsk/receive.hpp"
#include "rtty/modems/mfsk/transmit.hpp"
#include "rtty/modems/psk/robust.hpp"
#include "rtty/transmit_buffer.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

namespace {

constexpr double kSampleRate = 48000.0;
constexpr double kCenterFrequency = 1500.0;

bool testGrayCode() {
    constexpr std::array<unsigned int, 16> fldigiToneMap = {
        0, 1, 3, 2, 7, 6, 4, 5, 15, 14, 12, 13, 8, 9, 11, 10
    };
    for (unsigned int value = 0; value < 16; ++value) {
        const unsigned int tone =
            rtty::modems::mfsk::mfskToneFromSymbol(value);
        if (tone != fldigiToneMap[value]
                || rtty::modems::mfsk::mfskSymbolFromTone(tone) != value) {
            std::cerr << "MFSK16 tone mapping differs from fldigi\n";
            return false;
        }
    }
    return true;
}

bool testInterleaver() {
    rtty::modems::mfsk::DiagonalInterleaver tx(false);
    rtty::modems::mfsk::DiagonalInterleaver rx(true);
    std::vector<unsigned int> source;
    std::vector<unsigned int> encoded;
    for (unsigned int i = 0; i < 80; ++i) {
        const unsigned int symbol = (i * 7U + 3U) & 0x0fU;
        source.push_back(symbol);
        encoded.push_back(tx.process(symbol));
    }
    std::vector<unsigned int> decoded;
    for (const unsigned int symbol : encoded) {
        decoded.push_back(rx.process(symbol));
    }
    if (!std::equal(source.begin(), source.end() - 30,
                    decoded.begin() + 30)) {
        std::cerr << "MFSK16 diagonal interleaver failed to self-synchronize\n";
        return false;
    }
    return true;
}

bool testFecRoundTrip() {
    std::vector<unsigned int> source;
    std::vector<unsigned int> decoded;
    rtty::modems::mfsk::ViterbiDecoder decoder;
    std::uint8_t encoderState = 0;
    for (unsigned int i = 0; i < 160; ++i) {
        const unsigned int bit = (i * 13U + i / 3U) & 1U;
        source.push_back(bit);
        const auto coded =
            rtty::modems::mfsk::convolutionalBits(encoderState, bit);
        unsigned int recovered = 0;
        if (decoder.process(coded[0], coded[1], recovered)) {
            decoded.push_back(recovered);
        }
    }
    if (decoded.size() < 100
            || !std::equal(source.begin(),
                           source.begin() + decoded.size(),
                           decoded.begin())) {
        std::cerr << "MFSK16 convolutional code did not round-trip\n";
        return false;
    }
    return true;
}

bool testFldigiFecVector() {
    std::uint8_t encoderState = 0;
    std::vector<unsigned int> encoded;
    for (const unsigned int bit : {1U, 0U, 0U, 0U, 0U, 0U, 0U}) {
        const auto pair =
            rtty::modems::mfsk::convolutionalBits(encoderState, bit);
        encoded.insert(encoded.end(), pair.begin(), pair.end());
    }
    const std::vector<unsigned int> expected = {
        1, 1, 0, 1, 1, 1, 1, 1, 0, 0, 1, 0, 1, 1
    };
    if (encoded != expected) {
        std::cerr << "MFSK16 convolutional code differs from fldigi vector\n";
        return false;
    }
    return true;
}

bool testCodedBitPipeline() {
    using namespace rtty::modems::mfsk;
    std::vector<unsigned int> sourceBits;
    std::vector<unsigned int> codedBits;
    std::uint8_t encoderState = 0;
    DiagonalInterleaver interleaver(false);
    for (const char bitCharacter : std::string("1101010010011010")) {
        const unsigned int bit = static_cast<unsigned int>(bitCharacter - '0');
        sourceBits.push_back(bit);
        const auto pair = convolutionalBits(encoderState, bit);
        codedBits.push_back(pair[0]);
        codedBits.push_back(pair[1]);
    }
    for (unsigned int i = 0; i < 107; ++i) {
        const auto pair = convolutionalBits(encoderState, 0);
        codedBits.push_back(pair[0]);
        codedBits.push_back(pair[1]);
    }
    while (codedBits.size() % 4 != 0) {
        const auto pair = convolutionalBits(encoderState, 0);
        codedBits.push_back(pair[0]);
        codedBits.push_back(pair[1]);
    }

    std::vector<unsigned int> tones;
    for (std::size_t offset = 0; offset + 4 <= codedBits.size(); offset += 4) {
        unsigned int nibble = 0;
        for (std::size_t i = 0; i < 4; ++i) {
            nibble = (nibble << 1) | codedBits[offset + i];
        }
        tones.push_back(mfskToneFromSymbol(interleaver.process(nibble)));
    }

    DiagonalInterleaver deinterleaver(true);
    ViterbiDecoder decoder;
    std::vector<unsigned int> decodedBits;
    for (const unsigned int tone : tones) {
        const unsigned int nibble =
            deinterleaver.process(mfskSymbolFromTone(tone));
        for (unsigned int pair = 0; pair < 2; ++pair) {
            const unsigned int first = (nibble >> (3U - pair * 2U)) & 1U;
            const unsigned int second = (nibble >> (2U - pair * 2U)) & 1U;
            unsigned int bit = 0;
            if (decoder.process(first, second, bit)) {
                decodedBits.push_back(bit);
            }
        }
    }
    const auto found = std::search(
        decodedBits.begin(), decodedBits.end(),
        sourceBits.begin(), sourceBits.end());
    if (found == decodedBits.end()) {
        std::cerr << "MFSK16 coded-bit pipeline did not preserve payload\n";
        return false;
    }
    return true;
}

bool testTransmitProgress(const rtty::ModemDescriptor& modem) {
    auto transmitter = rtty::createTransmitModem(
        modem, {kSampleRate, 45.45, kCenterFrequency, 170.0, false});
    std::string error;
    if (!transmitter->enqueueCharacter('A', error)
            || transmitter->queuedCharacters() != 1
            || transmitter->renderedCharacters() != 0) {
        std::cerr << modem.name << " failed initial progress tracking\n";
        return false;
    }

    std::vector<float> buffer(512);
    transmitter->render(buffer.data(), 1);
    if (transmitter->renderedCharacters() != 0) {
        std::cerr << modem.name << " reported a character before its audio\n";
        return false;
    }
    for (unsigned int i = 0;
         i < 3000 && transmitter->renderedCharacters() == 0; ++i) {
        transmitter->render(buffer.data(), buffer.size());
    }
    if (transmitter->renderedCharacters() != 1) {
        std::cerr << modem.name << " did not report its first character\n";
        return false;
    }

    if (!transmitter->enqueueCharacter('B', error)
            || transmitter->queuedCharacters() != 2
            || transmitter->renderedCharacters() != 1) {
        std::cerr << modem.name << " failed live-queue progress tracking\n";
        return false;
    }
    for (unsigned int i = 0;
         i < 3000 && transmitter->renderedCharacters() < 2; ++i) {
        transmitter->render(buffer.data(), buffer.size());
    }
    if (transmitter->renderedCharacters() != 2
            || !transmitter->enqueueCharacter('C', error)) {
        std::cerr << modem.name << " did not report its second character\n";
        return false;
    }
    transmitter->requestStop();
    for (unsigned int i = 0; i < 3000; ++i) {
        if (transmitter->render(buffer.data(), buffer.size())) {
            break;
        }
    }
    if (transmitter->renderedCharacters() != 2) {
        std::cerr << modem.name << " reported discarded text as output\n";
        return false;
    }
    return true;
}

bool testCharacterCompletionBoundary(const rtty::ModemDescriptor& modem) {
    if (modem.family == rtty::ModemFamily::Mfsk) {
        return true;
    }
    auto transmitter = rtty::createTransmitModem(
        modem, {kSampleRate, 45.45, kCenterFrequency, 170.0, false});
    std::string error;
    if (!transmitter->enqueueCharacter('e', error)) {
        std::cerr << modem.name << " rejected progress test character\n";
        return false;
    }
    std::size_t sampleCount = 0;
    if (modem.family == rtty::ModemFamily::Rtty) {
        const double baudRate = modem.adjustableBaud
            ? 45.45 : modem.fixedBaudRate;
        sampleCount = static_cast<std::size_t>(std::llround(kSampleRate * 0.25))
            + static_cast<std::size_t>(
                std::llround(15.0 * kSampleRate / (2.0 * baudRate)));
    } else if (modem.name == "PSK125R") {
        std::string_view code;
        if (!rtty::modems::mfsk::varicode('e', code)) return false;
        const auto inputBits = rtty::modems::psk::kPsk125rPreambleBits
            + rtty::modems::mfsk::kNullCode.size() + code.size()
            + rtty::modems::psk::kPsk125rInterleaverDepth + 6;
        sampleCount = static_cast<std::size_t>(
            std::llround(2.0 * inputBits * kSampleRate / modem.fixedBaudRate));
    } else if (modem.family == rtty::ModemFamily::Cw) {
        sampleCount = static_cast<std::size_t>(std::llround(4.0 * kSampleRate * 1.2 / 20.0));
    } else if (modem.family == rtty::ModemFamily::Scamp) {
        sampleCount = static_cast<std::size_t>(
            std::llround(120.0 * kSampleRate / modem.fixedBaudRate));
    } else if (modem.family == rtty::ModemFamily::Psk) {
        sampleCount = static_cast<std::size_t>(
            std::llround(36.0 * kSampleRate / modem.fixedBaudRate));
    } else if (modem.family == rtty::ModemFamily::DominoEx) {
        sampleCount = static_cast<std::size_t>(
            std::llround(11.0 * kSampleRate / modem.fixedBaudRate));
    } else if (modem.family == rtty::ModemFamily::Contestia) {
        sampleCount = static_cast<std::size_t>(
            std::llround(33.0 * kSampleRate / modem.fixedBaudRate));
    } else if (modem.family == rtty::ModemFamily::Thor) {
        sampleCount = static_cast<std::size_t>(
            std::llround(70.0 * kSampleRate / modem.fixedBaudRate));
    } else if (modem.family == rtty::ModemFamily::Mt63) {
        sampleCount = static_cast<std::size_t>(
            std::llround(148.0 * kSampleRate / modem.fixedBaudRate));
    } else {
        sampleCount = static_cast<std::size_t>(
            std::llround(65.0 * kSampleRate / modem.fixedBaudRate));
    }
    std::vector<float> samples(sampleCount);
    transmitter->render(samples.data(), sampleCount - 1);
    if (transmitter->renderedCharacters() != 0) {
        std::cerr << modem.name << " reported a partially rendered character\n";
        return false;
    }
    transmitter->render(samples.data(), 1);
    if (transmitter->renderedCharacters() != 1) {
        std::cerr << modem.name << " missed the character completion boundary\n";
        return false;
    }
    return true;
}

bool testResumeTransmission(const rtty::ModemDescriptor& modem) {
    const std::string text = "HELLO WORLD TEST";
    rtty::TransmitBuffer buffer;
    for (char character : text) {
        buffer.append(character);
    }
    const rtty::ModemSettings settings{
        kSampleRate, 45.45, kCenterFrequency, 170.0, false
    };
    auto transmitter = rtty::createTransmitModem(modem, settings);
    std::string error;
    if (!buffer.queuePending(*transmitter, error)) {
        std::cerr << modem.name << " could not queue resume test: " << error << '\n';
        return false;
    }
    std::vector<float> samples(512);
    for (int block = 0; block < 20000 && transmitter->renderedCharacters() < 6; ++block) {
        transmitter->render(samples.data(), samples.size());
    }
    const auto written = transmitter->renderedCharacters();
    if (written < 6 || written >= text.size()) {
        std::cerr << modem.name << " did not reach a partial send position\n";
        return false;
    }
    transmitter->requestStop();
    buffer.endTransmission(written);
    const auto view = buffer.view(written);
    const auto sentCount = static_cast<std::size_t>(
        std::count(view.written.begin(), view.written.end(), true));
    if (sentCount != written || view.text != text) {
        std::cerr << modem.name << " did not preserve the send position\n";
        return false;
    }

    transmitter = rtty::createTransmitModem(modem, settings);
    auto receiver = rtty::createReceiveModem(
        modem, {kSampleRate, 45.45, kCenterFrequency + 2.0, 170.0, false});
    std::string decoded;
    receiver->setTextCallback([&decoded](char character) { decoded += character; });
    const std::vector<float> silence(1537, 0.0F);
    receiver->process(silence.data(), silence.size());
    if (!buffer.queuePending(*transmitter, error)) {
        std::cerr << modem.name << " could not queue remaining text: " << error << '\n';
        return false;
    }
    transmitter->finishAfterQueue();
    bool finished = false;
    for (int block = 0; block < 20000 && !finished; ++block) {
        finished = transmitter->render(samples.data(), samples.size());
        receiver->process(samples.data(), samples.size());
    }
    if (!finished || decoded != text.substr(sentCount)) {
        std::cerr << modem.name << " resumed as \"" << decoded
                  << "\", expected \"" << text.substr(sentCount) << "\"\n";
        return false;
    }
    return true;
}

bool testAudioRoundTrip(const rtty::ModemDescriptor& modem,
                        const std::string& expected,
                        double transmitterSampleRate = kSampleRate,
                        bool queueDuringRender = false) {
    const double frequencyScale = transmitterSampleRate / kSampleRate;
    const rtty::ModemSettings settings{
        transmitterSampleRate, 45.45, kCenterFrequency * frequencyScale,
        170.0, false
    };
    auto transmitter = rtty::createTransmitModem(modem, settings);
    auto receiver = rtty::createReceiveModem(
        modem, {kSampleRate, 45.45, kCenterFrequency + 2.0, 170.0, false});
    std::string decoded;
    receiver->setTextCallback([&decoded](char character) {
        decoded.push_back(character);
    });
    const std::vector<float> leadingSilence(1537, 0.0F);
    receiver->process(leadingSilence.data(), leadingSilence.size());
    std::vector<float> buffer(512);

    for (const char character : expected) {
        std::string error;
        if (!transmitter->enqueueCharacter(character, error)) {
            std::cerr << "MFSK encoder rejected text: " << error << '\n';
            return false;
        }
        if (queueDuringRender) {
            for (int i = 0; i < 10; ++i) {
                transmitter->render(buffer.data(), buffer.size());
                receiver->process(buffer.data(), buffer.size());
            }
        }
    }
    transmitter->finishAfterQueue();

    bool finished = false;
    std::size_t generatedSamples = 0;
    while (!finished && generatedSamples < 2000000) {
        finished = transmitter->render(buffer.data(), buffer.size());
        receiver->process(buffer.data(), buffer.size());
        generatedSamples += buffer.size();
    }
    if (!finished) {
        std::cerr << "MFSK transmitter did not finish its queue\n";
        return false;
    }
    if (decoded != expected) {
        std::cerr << "MFSK audio round-trip expected \"" << expected
                  << "\", got \"" << decoded << "\"\n";
        return false;
    }
    const std::vector<float> idleSilence(480000, 0.0F);
    receiver->process(idleSilence.data(), idleSilence.size());
    if (decoded != expected) {
        std::cerr << "MFSK receiver decoded silence during idle\n";
        return false;
    }
    return true;
}

std::vector<float> makeFldigiMFSK32Signal(
        const rtty::ModemDescriptor& modem, const std::string& text,
        double clockScale) {
    using namespace rtty::modems::mfsk;

    std::vector<unsigned int> tones(kPreambleSymbols, 0);
    DiagonalInterleaver interleaver(false);
    std::uint8_t encoderState = 0;
    unsigned int pendingBits = 0;
    unsigned int pendingBitCount = 0;
    auto sendBit = [&](unsigned int bit) {
        const auto coded = convolutionalBits(encoderState, bit);
        for (const unsigned int codedBit : coded) {
            pendingBits = ((pendingBits << 1) | codedBit) & 0x0fU;
            if (++pendingBitCount == 4) {
                tones.push_back(mfskToneFromSymbol(
                    interleaver.process(pendingBits)));
                pendingBits = 0;
                pendingBitCount = 0;
            }
        }
    };
    const auto sendCode = [&](std::string_view code) {
        for (const char bit : code) {
            sendBit(static_cast<unsigned int>(bit == '1'));
        }
    };
    const auto sendCharacter = [&](char character) {
        std::string_view code;
        if (varicode(character, code)) {
            sendCode(code);
        }
    };

    sendCharacter('\r');
    sendCode(kStartTextCode);
    sendCharacter('\r');
    for (const char character : text) {
        sendCharacter(character);
    }
    sendCharacter('\r');
    sendCode(kEndTextCode);
    sendCharacter('\r');
    sendBit(1);
    for (unsigned int bit = 0; bit < 107; ++bit) {
        sendBit(0);
    }

    const double baudRate = modem.fixedBaudRate / clockScale;
    const double toneSpacing = modem.fixedRangeValue / clockScale;
    const double lowestTone = kCenterFrequency - 7.5 * toneSpacing;
    double phase = 0.0;
    double totalSymbols = 0.0;
    std::vector<float> samples(1379, 0.0F);
    for (const unsigned int tone : tones) {
        const auto before = static_cast<std::size_t>(
            std::llround(totalSymbols * kSampleRate / baudRate));
        totalSymbols += 1.0;
        const auto after = static_cast<std::size_t>(
            std::llround(totalSymbols * kSampleRate / baudRate));
        const double frequency = lowestTone
            + static_cast<double>(tone) * toneSpacing;
        const double phaseStep = 2.0 * 3.14159265358979323846
            * frequency / kSampleRate;
        for (std::size_t i = before; i < after; ++i) {
            samples.push_back(static_cast<float>(std::cos(phase)));
            phase += phaseStep;
            if (phase >= 2.0 * 3.14159265358979323846) {
                phase = std::fmod(phase, 2.0 * 3.14159265358979323846);
            }
        }
    }
    samples.insert(samples.end(), 24000, 0.0F);
    return samples;
}

bool testFldigiMFSK32Receive(const rtty::ModemDescriptor& modem,
                             const std::string& expected,
                             double clockScale) {
    auto receiver = rtty::createReceiveModem(
        modem, {kSampleRate, modem.fixedBaudRate,
                kCenterFrequency + 2.0, 170.0, false});
    std::string decoded;
    receiver->setTextCallback([&decoded](char character) {
        decoded.push_back(character);
    });

    const auto signal = makeFldigiMFSK32Signal(modem, expected, clockScale);
    for (std::size_t offset = 0; offset < signal.size(); offset += 512) {
        const std::size_t count = std::min<std::size_t>(
            512, signal.size() - offset);
        receiver->process(signal.data() + offset, count);
    }
    if (decoded != expected) {
        std::cerr << "fldigi-style MFSK32 receive expected \"" << expected
                  << "\", got \"" << decoded << "\"\n";
        return false;
    }
    return true;
}

}  // namespace

int main() {
    const auto& modems = rtty::modemCatalog();
    for (const auto& modem : modems) {
        if (!modem.transmitSupported || modem.family == rtty::ModemFamily::Wspr) continue;
        if (!testTransmitProgress(modem)
                || !testCharacterCompletionBoundary(modem)
                || (modem.receiveSupported && !testResumeTransmission(modem))) {
            return 1;
        }
    }
    const auto mfsk16 = std::find_if(
        modems.begin(), modems.end(), [](const rtty::ModemDescriptor& modem) {
            return modem.name == "MFSK16";
        });
    const auto mfsk32 = std::find_if(
        modems.begin(), modems.end(), [](const rtty::ModemDescriptor& modem) {
            return modem.name == "MFSK32";
        });
    std::string mfsk32LongMessage;
    for (unsigned int repetition = 0; repetition < 6; ++repetition) {
        mfsk32LongMessage += "MFSK32 timing drift test 123.\n";
    }
    constexpr double kClockScale = 1.002;
    std::string_view backspaceCode;
    if (!rtty::modems::mfsk::varicode('\b', backspaceCode)
            || backspaceCode != "10101000") {
        std::cerr << "MFSK backspace code differs from fldigi\n";
        return 1;
    }
    if (!testGrayCode() || !testInterleaver() || !testFecRoundTrip()
            || !testFldigiFecVector() || !testCodedBitPipeline()
            || mfsk16 == modems.end() || mfsk32 == modems.end()
            || !testAudioRoundTrip(*mfsk16, "CQ test 123, MFSK16!\n")
            || !testAudioRoundTrip(*mfsk32, "CQ test 123, MFSK32!\n")
            || !testAudioRoundTrip(*mfsk16, "\babc\b\bde",
                                   kSampleRate, true)
            || !testAudioRoundTrip(*mfsk32, "\babc\b\bde",
                                   kSampleRate, true)
            || !testAudioRoundTrip(
                *mfsk32, mfsk32LongMessage, kSampleRate * kClockScale)
            || !testFldigiMFSK32Receive(
                *mfsk32, "CQ test 123, MFSK32!\n", 1.0)
            || !testFldigiMFSK32Receive(
                *mfsk32, mfsk32LongMessage, kClockScale)) {
        return 1;
    }
    return 0;
}
