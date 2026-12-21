#include "rtty/modems/wspr/decode.hpp"

#include <fft/kiss_fftr.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// WSPR search, sequential decoding and message unpacking are adapted from
// sdrkit (MIT, Copyright 2026 Thomas Rizos); see third_party/sdrkit-MIT-LICENSE.
namespace rtty::modems::wspr {
namespace {
constexpr int kRate = 12000;
constexpr int kSymbols = 162;
constexpr int kWindow = 8192;
constexpr int kFftSize = 16384;
constexpr int kHop = 2048;
constexpr int kFirstBin = 1706;  // 1249.5 Hz, with two bins per tone
constexpr int kLastBin = 2396;
constexpr int kBins = kLastBin - kFirstBin + 1;
constexpr int kFirstCandidate = 1707;
constexpr int kLastCandidate = 2389;
constexpr char kSync[] =
    "110000001000111000100101111000000010010100000010110011010001101000"
    "011010101010010010110001101010001000001001001110110011010001110000"
    "010100110000000110101100011000";
static_assert(sizeof(kSync) == kSymbols + 1);

bool stopped(const std::function<bool()>& cancelled) {
    return cancelled && cancelled();
}

int reverse8(int value) {
    int reversed = 0;
    for (int bit = 0; bit < 8; ++bit) {
        reversed = (reversed << 1) | (value & 1);
        value >>= 1;
    }
    return reversed;
}

int parity(std::uint32_t value) {
    value ^= value >> 16;
    value ^= value >> 8;
    value ^= value >> 4;
    return (0x6996U >> (value & 15U)) & 1U;
}

struct Node {
    int metric = 0;
    std::uint32_t state = 0;
    std::array<int, 2> branch{};
    std::array<int, 2> bit{};
    int selected = 0;
    int count = 0;
};

bool decodeBits(const std::array<float, kSymbols>& transmitted,
                std::array<int, 50>& bits,
                const std::function<bool()>& cancelled) {
    std::array<float, kSymbols> llr{};
    int input = 0;
    for (int i = 0; i < 256; ++i) {
        const int position = reverse8(i);
        if (position < kSymbols) llr[input++] = transmitted[position];
    }
    std::array<std::array<int, 2>, kSymbols> metrics{};
    for (int i = 0; i < kSymbols; ++i) {
        const float value = std::clamp(llr[i], -25.0F, 25.0F);
        metrics[i][0] = static_cast<int>(
            std::lround((0.5F - std::log2(1.0F + std::exp(-value))) * 16));
        metrics[i][1] = static_cast<int>(
            std::lround((0.5F - std::log2(1.0F + std::exp(value))) * 16));
    }
    std::array<Node, 82> nodes{};
    const auto measure = [&](int position) {
        auto& node = nodes[position];
        std::array<int, 2> score{};
        for (int bit = 0; bit < 2; ++bit) {
            const auto reg = (static_cast<std::uint32_t>(bit) << 31) | node.state;
            score[bit] = metrics[2 * position][parity(reg & 0x8ACA0B4FU)]
                + metrics[2 * position + 1][parity(reg & 0xE23C8627U)];
        }
        node.count = position >= 50 ? 1 : 2;
        const int first = node.count == 1 || score[0] >= score[1] ? 0 : 1;
        node.bit = {first, 1 - first};
        node.branch = {score[first], score[1 - first]};
        node.selected = 0;
    };
    int position = 0;
    int threshold = 0;
    measure(0);
    for (int cycle = 0; cycle < 1620000; ++cycle) {
        if ((cycle & 4095) == 0 && stopped(cancelled)) return false;
        const Node node = nodes[position];
        const int nextMetric = node.metric + node.branch[node.selected];
        if (nextMetric >= threshold) {
            if (node.metric < threshold + 32) {
                while (nextMetric >= threshold + 32) threshold += 32;
            }
            const auto reg = (static_cast<std::uint32_t>(node.bit[node.selected]) << 31)
                | node.state;
            ++position;
            nodes[position].metric = nextMetric;
            nodes[position].state = reg >> 1;
            if (position == 81) {
                for (int i = 0; i < 50; ++i) bits[i] = nodes[i].bit[nodes[i].selected];
                std::uint32_t state = 0;
                int errors = 0;
                for (int i = 0; i < 81; ++i) {
                    const int bit = i < 50 ? bits[i] : 0;
                    const auto value = (static_cast<std::uint32_t>(bit) << 31) | state;
                    errors += (llr[2 * i] < 0) != (parity(value & 0x8ACA0B4FU) != 0);
                    errors += (llr[2 * i + 1] < 0) != (parity(value & 0xE23C8627U) != 0);
                    state = value >> 1;
                }
                return errors <= 48;
            }
            measure(position);
        } else {
            for (;;) {
                if (position == 0 || nodes[position - 1].metric < threshold) {
                    threshold -= 32;
                    nodes[position].selected = 0;
                    break;
                }
                --position;
                if (nodes[position].selected == 0 && nodes[position].count == 2) {
                    nodes[position].selected = 1;
                    break;
                }
            }
        }
    }
    return false;
}

char character37(unsigned value) {
    return value < 10 ? static_cast<char>('0' + value)
        : value < 36 ? static_cast<char>('A' + value - 10) : ' ';
}

std::string trim(std::string text) {
    const auto first = text.find_first_not_of(' ');
    if (first == std::string::npos) return {};
    return text.substr(first, text.find_last_not_of(' ') - first + 1);
}

bool validPower(int power) {
    return power >= 0 && power <= 60
        && (power % 10 == 0 || power % 10 == 3 || power % 10 == 7);
}

std::string unpack(const std::array<int, 50>& bits) {
    std::uint32_t callValue = 0;
    std::uint32_t field = 0;
    for (int i = 0; i < 28; ++i) callValue = (callValue << 1) | bits[i];
    for (int i = 28; i < 50; ++i) field = (field << 1) | bits[i];
    constexpr std::uint32_t kCallBase = 37 * 36 * 10 * 27 * 27 * 27;
    if (callValue >= kCallBase) return {};
    std::string call(6, ' ');
    for (int i = 5; i >= 3; --i) {
        const auto digit = callValue % 27;
        callValue /= 27;
        call[i] = digit == 26 ? ' ' : static_cast<char>('A' + digit);
    }
    call[2] = static_cast<char>('0' + callValue % 10);
    callValue /= 10;
    call[1] = character37(callValue % 36);
    callValue /= 36;
    call[0] = character37(callValue);
    call = trim(call);
    if (call.empty()) return {};
    const std::uint32_t gridValue = field >> 7;
    const int type = static_cast<int>(field & 127) - 64;
    if (validPower(type)) {
        if (gridValue >= 180 * 180) return {};
        const unsigned longitude = 179 - gridValue / 180;
        std::string grid;
        grid += static_cast<char>('A' + longitude / 10);
        grid += static_cast<char>('A' + (gridValue % 180) / 10);
        grid += static_cast<char>('0' + longitude % 10);
        grid += static_cast<char>('0' + gridValue % 10);
        if (call.compare(0, 3, "3D0") == 0) call = "3DA0" + call.substr(3);
        else if (call.size() > 1 && call[0] == 'Q'
                 && call[1] >= 'A' && call[1] <= 'Z') call = "3X" + call.substr(1);
        return call + " " + grid + " " + std::to_string(type) + " dBm";
    }
    if (type > 0) {
        const int digit = type % 10;
        const int extra = (digit == 1 || digit == 4 || digit == 8) ? 0
            : (digit == 2 || digit == 5 || digit == 9) ? 1 : -1;
        if (extra < 0 || !validPower(type - 1 - extra)) return {};
        if (call.compare(0, 3, "3D0") == 0) call = "3DA0" + call.substr(3);
        else if (call.size() > 1 && call[0] == 'Q'
                 && call[1] >= 'A' && call[1] <= 'Z') call = "3X" + call.substr(1);
        unsigned value = gridValue + 32768 * extra;
        if (value < 60000) {
            std::string prefix(3, ' ');
            for (int i = 2; i >= 0; --i) {
                prefix[i] = character37(value % 37);
                value /= 37;
            }
            prefix = trim(prefix);
            if (prefix.empty()) return {};
            call = prefix + "/" + call;
        } else {
            value -= 60000;
            if (value <= 35) call += "/" + std::string(1, character37(value));
            else if (value <= 125) {
                const unsigned suffix = value - 26;
                call += "/" + std::to_string(suffix);
            } else return {};
        }
        return call + " " + std::to_string(type - 1 - extra) + " dBm";
    }
    const int power = -type - 1;
    if (!validPower(power) || call.size() != 6) return {};
    const std::string grid = call.substr(5) + call.substr(0, 5);
    if (grid[0] < 'A' || grid[0] > 'R' || grid[1] < 'A' || grid[1] > 'R'
            || grid[2] < '0' || grid[2] > '9' || grid[3] < '0' || grid[3] > '9'
            || grid[4] < 'A' || grid[4] > 'X' || grid[5] < 'A' || grid[5] > 'X')
        return {};
    return "<...> " + grid + " " + std::to_string(power) + " dBm";
}

struct Candidate {
    int bin;
    int row;
    float score;
};

float logI0(float x) {
    if (x < 3.75F) {
        const float y = (x / 3.75F) * (x / 3.75F);
        return std::log(1.0F + y * (3.5156229F + y * (3.0899424F
            + y * (1.2067492F + y * (0.2659732F + y * (0.0360768F
            + y * 0.0045813F))))));
    }
    const float y = 3.75F / x;
    return x - 0.5F * std::log(x) + std::log(0.39894228F
        + y * (0.01328592F + y * (0.00225319F + y * (-0.00157565F
        + y * (0.00916281F + y * (-0.02057706F + y * (0.02635537F
        + y * (-0.01647633F + y * 0.00392377F))))))));
}

}  // namespace

std::vector<Decode> decodeSlot(const std::vector<float>& audio,
                               const std::function<bool()>& cancelled) {
    if (audio.size() < static_cast<std::size_t>(kWindow + (kSymbols - 1) * 4 * kHop))
        return {};
    const std::size_t rows = 1 + (audio.size() - kWindow) / kHop;
    auto fft = std::unique_ptr<kiss_fftr_state, decltype(&std::free)>(
        kiss_fftr_alloc(kFftSize, 0, nullptr, nullptr), &std::free);
    if (!fft) throw std::bad_alloc();
    std::vector<float> input(kFftSize, 0.0F);
    std::vector<kiss_fft_cpx> output(kFftSize / 2 + 1);
    std::vector<float> power(rows * kBins);
    for (std::size_t row = 0; row < rows; ++row) {
        if (stopped(cancelled)) return {};
        for (int i = 0; i < kWindow; ++i) {
            const float sample = audio[row * kHop + i];
            input[i] = std::isfinite(sample) ? sample : 0.0F;
        }
        kiss_fftr(fft.get(), input.data(), output.data());
        for (int bin = kFirstBin; bin <= kLastBin; ++bin) {
            const auto c = output[bin];
            power[row * kBins + bin - kFirstBin] = c.r * c.r + c.i * c.i;
        }
    }
    const auto at = [&](int row, int bin) {
        return power[static_cast<std::size_t>(row) * kBins + bin - kFirstBin];
    };
    const int maxRow = std::min<int>(40, static_cast<int>(rows) - 1 - (kSymbols - 1) * 4);
    std::vector<Candidate> best;
    for (int bin = kFirstCandidate; bin <= kLastCandidate; ++bin) {
        Candidate candidate{bin, 0, 0.0F};
        for (int start = 0; start <= maxRow; ++start) {
            float numerator = 0.0F;
            float denominator = 0.0F;
            for (int symbol = 0; symbol < kSymbols; ++symbol) {
                const int row = start + symbol * 4;
                const int sync = kSync[symbol] - '0';
                const float right = at(row, bin + 2 * sync) + at(row, bin + 2 * (sync + 2));
                const float wrong = at(row, bin + 2 * (1 - sync))
                    + at(row, bin + 2 * (3 - sync));
                numerator += right - wrong;
                denominator += right + wrong;
            }
            const float score = denominator > 0 ? numerator / denominator : 0;
            if (score > candidate.score) candidate = {bin, start, score};
        }
        best.push_back(candidate);
        if (stopped(cancelled)) return {};
    }
    std::vector<Candidate> candidates;
    for (std::size_t i = 0; i < best.size(); ++i) {
        if (best[i].score < 0.12F) continue;
        const auto begin = i > 3 ? i - 3 : 0;
        const auto end = std::min(best.size(), i + 4);
        bool peak = true;
        for (auto j = begin; j < end; ++j) {
            if (best[j].score > best[i].score || (best[j].score == best[i].score && j < i))
                peak = false;
        }
        if (peak) candidates.push_back(best[i]);
    }
    std::sort(candidates.begin(), candidates.end(),
              [](const Candidate& a, const Candidate& b) { return a.score > b.score; });
    if (candidates.size() > 24) candidates.resize(24);
    std::vector<Decode> result;
    for (const auto& candidate : candidates) {
        if (stopped(cancelled)) return {};
        std::array<float, kSymbols> p0{}, p1{};
        double noise = 0.0;
        double signal = 0.0;
        for (int i = 0; i < kSymbols; ++i) {
            const int sync = kSync[i] - '0';
            const int row = candidate.row + 4 * i;
            p0[i] = at(row, candidate.bin + 2 * sync);
            p1[i] = at(row, candidate.bin + 2 * (sync + 2));
            noise += (at(row, candidate.bin + 2 * (1 - sync))
                + at(row, candidate.bin + 2 * (3 - sync))) / 2;
            signal += std::max(p0[i], p1[i]);
        }
        const double noisePower = std::max(noise / kSymbols, 1.0e-20);
        const double signalPower = std::max(signal / kSymbols - noisePower, 0.05 * noisePower);
        const float scale = static_cast<float>(2 * std::sqrt(signalPower) / noisePower);
        std::array<float, kSymbols> llr{};
        for (int i = 0; i < kSymbols; ++i) {
            const float a = std::min(1000.0F, scale * std::sqrt(p0[i]));
            const float b = std::min(1000.0F, scale * std::sqrt(p1[i]));
            llr[i] = std::clamp(logI0(a) - logI0(b), -25.0F, 25.0F);
        }
        std::array<int, 50> bits{};
        if (!decodeBits(llr, bits, cancelled)) continue;
        auto text = unpack(bits);
        if (text.empty()) continue;
        const double frequency = candidate.bin * static_cast<double>(kRate) / kFftSize;
        const auto duplicate = std::find_if(result.begin(), result.end(),
            [&](const Decode& previous) {
                return previous.text == text && std::abs(previous.frequencyHz - frequency) < 10;
            });
        if (duplicate == result.end()) result.push_back({frequency, std::move(text)});
    }
    return result;
}

}  // namespace rtty::modems::wspr
