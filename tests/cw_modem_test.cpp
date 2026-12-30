#include "rtty/modem_catalog.hpp"
#include "rtty/modems/cw/transmit.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
constexpr double kRate = 8000.0;
constexpr std::size_t kDit = 480;

bool check(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}

std::vector<float> encode(const std::string& text, double wpm = 20.0) {
    rtty::modems::cw::TransmitModem modem(kRate, 1000.0, wpm);
    std::string error;
    for (char c : text) {
        if (!modem.enqueueCharacter(c, error)) throw std::runtime_error(error);
    }
    modem.finishAfterQueue();
    std::vector<float> samples;
    for (std::size_t i = 0; i < 200000; ++i) {
        float sample = 0;
        if (modem.render(&sample, 1)) return samples;
        samples.push_back(sample);
    }
    throw std::runtime_error("CW queue did not finish");
}

double energy(const std::vector<float>& data, std::size_t first, std::size_t last) {
    double sum = 0;
    for (std::size_t i = first; i < last; ++i) sum += data[i] * data[i];
    return sum / (last - first);
}

bool testTiming() {
    const auto samples = encode("E E");
    if (!check(samples.size() == 12 * kDit, "Incorrect CW word spacing")
            || !check(energy(samples, kDit / 4, 3 * kDit / 4) > 0.4,
                      "First CW dit missing")
            || !check(energy(samples, kDit, 8 * kDit) == 0.0,
                      "CW word gap is not silent")
            || !check(energy(samples, 8 * kDit + kDit / 4, 8 * kDit + 3 * kDit / 4) > 0.4,
                      "Second CW dit missing")
            || !check(energy(samples, 9 * kDit, 12 * kDit) == 0.0,
                      "CW character gap is not silent")
            || !check(encode("PARIS ").size() == 50 * kDit,
                      "CW PARIS timing does not match 20 WPM")
            || !check(encode("PARIS ", 40.0).size() == 25 * kDit,
                      "CW speed setting did not change timing")
            || !check(encode("a/b") == encode("A/B"), "CW case conversion failed")
            || !check(encode("E \r\n E") == samples, "Repeated whitespace changed CW timing"))
        return false;
    const auto a = encode("A");
    return check(a.size() == 8 * kDit, "CW A dot-dash duration incorrect")
        && check(energy(a, kDit, 2 * kDit) == 0.0, "CW intra-character gap incorrect")
        && check(energy(a, 2 * kDit + 100, 5 * kDit - 100) > 0.4,
                 "CW dash duration incorrect")
        && check(std::abs(a.front()) < 1e-6 && std::abs(a[kDit - 1]) < 1e-6,
                 "CW tone edges are not shaped");
}

bool testProgressAndStop() {
    rtty::modems::cw::TransmitModem modem(kRate, 1000.0, 20.0);
    std::string error;
    if (!check(modem.enqueueCharacter('E', error) && modem.enqueueCharacter(' ', error)
            && modem.enqueueCharacter('T', error), "Could not queue CW")
            || !check(!modem.enqueueCharacter('^', error) && !error.empty(),
                      "Unsupported CW character accepted")) return false;
    std::vector<float> block(4 * kDit);
    modem.render(block.data(), block.size() - 1);
    if (!check(modem.renderedCharacters() == 0, "CW progress advanced early")) return false;
    modem.render(block.data(), 1);
    if (!check(modem.renderedCharacters() == 1, "CW character boundary missed")) return false;
    modem.render(block.data(), block.size());
    if (!check(modem.renderedCharacters() == 2, "CW space progress missed")) return false;
    modem.render(block.data(), 100);
    modem.requestStop();
    if (!check(modem.render(block.data(), 100), "CW stop did not finish promptly")
            || !check(modem.renderedCharacters() == 2, "Stopped CW counted unsent text")
            || !check(!modem.enqueueCharacter('E', error), "CW accepted text after stop"))
        return false;
    return true;
}

bool testCatalog() {
    const auto& catalog = rtty::modemCatalog();
    const auto entry = std::find_if(catalog.begin(), catalog.end(),
        [](const auto& modem) { return modem.name == "CW"; });
    if (!check(entry != catalog.end() && entry->transmitSupported && !entry->receiveSupported,
               "CW catalog capabilities incorrect")) return false;
    try {
        rtty::createReceiveModem(*entry, {kRate, 45.45, 1000, 170, false});
    } catch (const std::invalid_argument&) {
        return true;
    }
    return check(false, "CW receiver unexpectedly available");
}
}

int main() {
    return testTiming() && testProgressAndStop() && testCatalog() ? 0 : 1;
}
