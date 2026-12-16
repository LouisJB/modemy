#include "rtty/modems/mfsk16/receive.hpp"
#include "rtty/modems/mfsk16/transmit.hpp"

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
            rtty::modems::mfsk16::mfskToneFromSymbol(value);
        if (tone != fldigiToneMap[value]
                || rtty::modems::mfsk16::mfskSymbolFromTone(tone) != value) {
            std::cerr << "MFSK16 tone mapping differs from fldigi\n";
            return false;
        }
    }
    return true;
}

bool testInterleaver() {
    rtty::modems::mfsk16::DiagonalInterleaver tx(false);
    rtty::modems::mfsk16::DiagonalInterleaver rx(true);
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
    rtty::modems::mfsk16::ViterbiDecoder decoder;
    std::uint8_t encoderState = 0;
    for (unsigned int i = 0; i < 160; ++i) {
        const unsigned int bit = (i * 13U + i / 3U) & 1U;
        source.push_back(bit);
        const auto coded =
            rtty::modems::mfsk16::convolutionalBits(encoderState, bit);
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
            rtty::modems::mfsk16::convolutionalBits(encoderState, bit);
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
    using namespace rtty::modems::mfsk16;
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

bool testAudioRoundTrip() {
    rtty::modems::mfsk16::TransmitModem transmitter(
        kSampleRate, kCenterFrequency);
    rtty::modems::mfsk16::ReceiveModem receiver(
        kSampleRate, kCenterFrequency + 2.0);
    std::string decoded;
    receiver.setTextCallback([&decoded](char character) {
        decoded.push_back(character);
    });
    const std::vector<float> leadingSilence(1537, 0.0F);
    receiver.process(leadingSilence.data(), leadingSilence.size());

    const std::string expected = "CQ test 123, MFSK16!\n";
    for (const char character : expected) {
        std::string error;
        if (!transmitter.enqueueCharacter(character, error)) {
            std::cerr << "MFSK16 encoder rejected text: " << error << '\n';
            return false;
        }
    }
    transmitter.finishAfterQueue();

    std::vector<float> buffer(512);
    bool finished = false;
    std::size_t generatedSamples = 0;
    while (!finished && generatedSamples < 1000000) {
        finished = transmitter.render(buffer.data(), buffer.size());
        receiver.process(buffer.data(), buffer.size());
        generatedSamples += buffer.size();
    }
    if (!finished) {
        std::cerr << "MFSK16 transmitter did not finish its queue\n";
        return false;
    }
    if (decoded != expected) {
        std::cerr << "MFSK16 audio round-trip expected \"" << expected
                  << "\", got \"" << decoded << "\"\n";
        return false;
    }
    const std::vector<float> idleSilence(480000, 0.0F);
    receiver.process(idleSilence.data(), idleSilence.size());
    if (decoded != expected) {
        std::cerr << "MFSK16 receiver decoded silence during idle\n";
        return false;
    }
    return true;
}

}  // namespace

int main() {
    if (!testGrayCode() || !testInterleaver() || !testFecRoundTrip()
            || !testFldigiFecVector() || !testCodedBitPipeline()
            || !testAudioRoundTrip()) {
        return 1;
    }
    return 0;
}
