#include "rtty/psk_reporter.hpp"

#include "rtty/build_info.hpp"
#include "rtty/version.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstring>
#include <limits>
#include <netdb.h>
#include <random>
#include <stdexcept>
#include <sys/socket.h>
#include <unistd.h>
#include <utility>

namespace rtty {
namespace {
using Clock = std::chrono::steady_clock;
constexpr std::size_t kPacketLimit = 1200;
constexpr std::size_t kQueueLimit = 1000;
constexpr std::size_t kStationTextLimit = 64;

std::string upper(std::string text) {
    for (char& ch : text)
        ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    return text;
}

void add16(std::vector<std::uint8_t>& out, std::uint16_t value) {
    out.push_back(static_cast<std::uint8_t>(value >> 8));
    out.push_back(static_cast<std::uint8_t>(value));
}

void add32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    add16(out, static_cast<std::uint16_t>(value >> 16));
    add16(out, static_cast<std::uint16_t>(value));
}

void addString(std::vector<std::uint8_t>& out, const std::string& text) {
    out.push_back(static_cast<std::uint8_t>(text.size()));
    out.insert(out.end(), text.begin(), text.end());
}

void finishSet(std::vector<std::uint8_t>& out, std::size_t start) {
    while ((out.size() - start) % 4 != 0) out.push_back(0);
    const auto length = static_cast<std::uint16_t>(out.size() - start);
    out[start + 2] = static_cast<std::uint8_t>(length >> 8);
    out[start + 3] = static_cast<std::uint8_t>(length);
}

std::size_t recordSize(const ReporterSpot& spot) {
    return 1 + spot.callsign.size() + 4 + 1 + spot.mode.size() + 1
        + 1 + spot.locator.size() + 4 + (spot.snrDb ? 1 : 0);
}

std::size_t packetBaseSize(const ReporterConfig& config) {
    const std::size_t receiver = 4 + 1 + config.callsign.size()
        + 1 + config.locator.size() + 1 + reporterSoftware().size()
        + 1 + config.antenna.size() + 1 + config.rig.size();
    // Reserve room for all templates, sets, and their padding.
    return 16 + 52 + 52 + 60 + ((receiver + 3) & ~std::size_t(3)) + 8 + 6;
}

int openReporterSocket(const std::string& host, const std::string& service,
                       std::string& error) {
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_DGRAM;
    addrinfo* addresses = nullptr;
    const int result = getaddrinfo(host.c_str(), service.c_str(), &hints, &addresses);
    if (result != 0) {
        error = "PSK Reporter DNS: " + std::string(gai_strerror(result));
        return -1;
    }
    int fd = -1;
    for (auto* address = addresses; address != nullptr; address = address->ai_next) {
        fd = socket(address->ai_family, address->ai_socktype, address->ai_protocol);
        if (fd < 0) continue;
        if (connect(fd, address->ai_addr, address->ai_addrlen) == 0) break;
        ::close(fd);
        fd = -1;
    }
    freeaddrinfo(addresses);
    if (fd < 0) error = "PSK Reporter socket: " + std::string(std::strerror(errno));
    return fd;
}
}

bool validReporterCallsign(const std::string& callsign) {
    if (callsign.size() < 3 || callsign.size() > 12
            || callsign.front() == '/' || callsign.back() == '/') return false;
    bool letter = false;
    bool digit = false;
    char previous = 0;
    for (const char ch : upper(callsign)) {
        if (ch >= 'A' && ch <= 'Z') letter = true;
        else if (ch >= '0' && ch <= '9') digit = true;
        else if (ch != '/' || previous == '/') return false;
        previous = ch;
    }
    return letter && digit;
}

bool validReporterLocator(const std::string& locator) {
    const auto grid = upper(locator);
    return (grid.size() == 4 || grid.size() == 6)
        && grid[0] >= 'A' && grid[0] <= 'R'
        && grid[1] >= 'A' && grid[1] <= 'R'
        && grid[2] >= '0' && grid[2] <= '9'
        && grid[3] >= '0' && grid[3] <= '9'
        && (grid.size() == 4 || (grid[4] >= 'A' && grid[4] <= 'X'
                                  && grid[5] >= 'A' && grid[5] <= 'X'));
}

std::string reporterSoftware() {
    return std::string("Modemy (") + kAppVersion + "-" + kBuildCommit + ")";
}

bool validReporterConfig(const ReporterConfig& config, std::string& error) {
    if (config.antenna.size() > kStationTextLimit || config.rig.size() > kStationTextLimit) {
        error = "PSK Reporter antenna and rig text must be at most 64 bytes";
    } else if (!validReporterCallsign(config.callsign)) {
        error = "PSK Reporter requires a valid receiver callsign";
    } else if (!validReporterLocator(config.locator)) {
        error = "PSK Reporter requires a 4- or 6-character Maidenhead locator";
    } else if ((!config.dynamicDial && config.dialHz == 0)
            || config.dialHz > UINT32_MAX - 3000U) {
        error = "PSK Reporter requires a valid USB dial frequency in Hz";
    } else {
        error.clear();
        return true;
    }
    return false;
}

std::vector<std::uint8_t> reporterPacket(const ReporterConfig& config,
        const std::vector<ReporterSpot>& spots, std::uint32_t timestamp,
        std::uint32_t sequence, std::uint32_t sessionId) {
    // Receiver attributes: callsign, locator, software, then optional antenna and rig.
    std::vector<std::pair<std::uint16_t, std::string>> receiver{
        {0x8002, upper(config.callsign)},
        {0x8004, upper(config.locator)},
        {0x8008, reporterSoftware()}
    };
    if (!config.antenna.empty()) receiver.emplace_back(0x8009, config.antenna);
    if (!config.rig.empty()) receiver.emplace_back(0x800d, config.rig);
    static constexpr std::array<std::uint8_t, 52> senderTemplate{{
        0x00,0x02,0x00,0x34,0x99,0x93,0x00,0x06,
        0x80,0x01,0xff,0xff,0x00,0x00,0x76,0x8f,
        0x80,0x05,0x00,0x04,0x00,0x00,0x76,0x8f,
        0x80,0x0a,0xff,0xff,0x00,0x00,0x76,0x8f,
        0x80,0x0b,0x00,0x01,0x00,0x00,0x76,0x8f,
        0x80,0x03,0xff,0xff,0x00,0x00,0x76,0x8f,
        0x00,0x96,0x00,0x04
    }};
    static constexpr std::array<std::uint8_t, 60> senderSnrTemplate{{
        0x00,0x02,0x00,0x3c,0x99,0x94,0x00,0x07,
        0x80,0x01,0xff,0xff,0x00,0x00,0x76,0x8f,
        0x80,0x05,0x00,0x04,0x00,0x00,0x76,0x8f,
        0x80,0x06,0x00,0x01,0x00,0x00,0x76,0x8f,
        0x80,0x0a,0xff,0xff,0x00,0x00,0x76,0x8f,
        0x80,0x0b,0x00,0x01,0x00,0x00,0x76,0x8f,
        0x80,0x03,0xff,0xff,0x00,0x00,0x76,0x8f,
        0x00,0x96,0x00,0x04
    }};
    std::vector<std::uint8_t> out;
    add16(out, 10); add16(out, 0);
    add32(out, timestamp); add32(out, sequence); add32(out, sessionId);
    auto start = out.size();
    add16(out, 3); add16(out, 0);
    add16(out, 0x9992); add16(out, static_cast<std::uint16_t>(receiver.size())); add16(out, 1);
    for (const auto& field : receiver) {
        add16(out, field.first); add16(out, 0xffff); add32(out, 30351);
    }
    finishSet(out, start);
    const auto hasSnr = [&spots](bool present) {
        return std::any_of(spots.begin(), spots.end(), [present](const auto& spot) {
            return spot.snrDb.has_value() == present;
        });
    };
    if (hasSnr(false)) out.insert(out.end(), senderTemplate.begin(), senderTemplate.end());
    if (hasSnr(true)) out.insert(out.end(), senderSnrTemplate.begin(), senderSnrTemplate.end());
    start = out.size();
    add16(out, 0x9992); add16(out, 0);
    for (const auto& field : receiver) addString(out, field.second);
    finishSet(out, start);
    for (const bool withSnr : {false, true}) {
        if (!hasSnr(withSnr)) continue;
        start = out.size();
        add16(out, withSnr ? 0x9994 : 0x9993); add16(out, 0);
        for (const auto& spot : spots) {
            if (spot.snrDb.has_value() != withSnr) continue;
            addString(out, spot.callsign);
            add32(out, spot.frequencyHz);
            if (spot.snrDb) out.push_back(static_cast<std::uint8_t>(*spot.snrDb));
            addString(out, spot.mode);
            out.push_back(1);
            addString(out, spot.locator);
            add32(out, spot.utcSeconds);
        }
        finishSet(out, start);
    }
    out[2] = static_cast<std::uint8_t>(out.size() >> 8);
    out[3] = static_cast<std::uint8_t>(out.size());
    return out;
}

PskReporter::PskReporter(ReporterConfig config)
    : PskReporter(std::move(config), "report.pskreporter.info", "4739",
                  std::chrono::minutes(5)) {}

PskReporter::PskReporter(ReporterConfig config, std::string host, std::string service,
                         std::chrono::milliseconds interval)
    : config_(std::move(config)), host_(std::move(host)), service_(std::move(service)),
      interval_(interval) {
    std::string error;
    if (!validReporterConfig(config_, error)) throw std::invalid_argument(error);
    if (host_.empty() || service_.empty() || interval_ <= std::chrono::milliseconds::zero())
        throw std::invalid_argument("Invalid PSK Reporter endpoint or interval");
    worker_ = std::thread(&PskReporter::run, this);
}

PskReporter::~PskReporter() {
    stop();
}

std::size_t PskReporter::stop() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
    }
    ready_.notify_one();
    if (worker_.joinable()) worker_.join();
    std::lock_guard<std::mutex> lock(mutex_);
    return queue_.size();
}

void PskReporter::submit(const DecodedSpot& spot) {
    submit(spot, config_.dialHz);
}

void PskReporter::submit(const DecodedSpot& spot, std::uint64_t dialHz) {
    if (!validReporterCallsign(spot.callsign)
            || dialHz == 0 || dialHz > UINT32_MAX - 3000U
            || (spot.mode != "FT8" && spot.mode != "FT4" && spot.mode != "WSPR")
            || !std::isfinite(spot.audioFrequencyHz) || spot.audioFrequencyHz < 0
            || spot.audioFrequencyHz > 3000 || spot.utcSeconds <= 0
            || spot.utcSeconds > UINT32_MAX) return;
    const auto now = Clock::now();
    const bool invalidSnr = spot.snrDb && (!std::isfinite(*spot.snrDb)
        || *spot.snrDb <= -128.5 || *spot.snrDb >= 127.5);
    std::optional<std::int8_t> snr;
    if (spot.snrDb && !invalidSnr)
        snr = static_cast<std::int8_t>(std::lround(*spot.snrDb));
    ReporterSpot report{upper(spot.callsign),
        validReporterLocator(spot.locator) ? upper(spot.locator) : "",
        spot.mode, static_cast<std::uint32_t>(std::llround(dialHz + spot.audioFrequencyHz)),
        static_cast<std::uint32_t>(spot.utcSeconds), snr};
    std::lock_guard<std::mutex> lock(mutex_);
    if (stopping_) return;
    for (auto it = recent_.begin(); it != recent_.end();) {
        if (now - it->second >= interval_) it = recent_.erase(it);
        else ++it;
    }
    if (recent_.count(report.callsign) != 0
            || std::any_of(queue_.begin(), queue_.end(), [&](const ReporterSpot& queued) {
                return queued.callsign == report.callsign;
            })) return;
    if (queue_.size() >= kQueueLimit) {
        error_ = "PSK Reporter queue is full; a spot was dropped";
        return;
    }
    if (invalidSnr) error_ = "PSK Reporter SNR out of range; spot queued without SNR";
    recent_[report.callsign] = now;
    queue_.push_back(std::move(report));
    ready_.notify_one();
}

void PskReporter::setStation(bool monitoring, const std::string& rig) {
    std::lock_guard<std::mutex> lock(mutex_);
    config_.rig = rig.substr(0, kStationTextLimit);
    if (monitoring == monitoring_) return;
    monitoring_ = monitoring;
    ready_.notify_one();
}

std::string PskReporter::error() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return error_;
}

bool PskReporter::active() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return !stopping_;
}

void PskReporter::run() {
    int fd = -1;
    std::uint32_t sequence = 0;
    const auto sessionId = static_cast<std::uint32_t>(std::random_device{}());
    auto deadline = Clock::now() + interval_;
    // Announce early (30s by default) rather than waiting a whole interval.
    const auto announceAt = Clock::now() + interval_ / 10;
    bool announced = false;
    bool allowFull = true;
    bool hasSent = false;
    for (;;) {
        std::vector<ReporterSpot> batch;
        ReporterConfig station;
        bool exiting = false;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            const auto full = [this] {
                std::size_t size = packetBaseSize(config_);
                for (const auto& spot : queue_) size += recordSize(spot);
                return size >= kPacketLimit - 40;
            };
            const auto announceDue = [this, &announced, announceAt] {
                return !announced && monitoring_ && Clock::now() >= announceAt;
            };
            const auto wake = !announced && Clock::now() < announceAt
                ? std::min(announceAt, deadline) : deadline;
            ready_.wait_until(lock, wake, [this, &full, &announceDue, &allowFull] {
                return stopping_ || announceDue() || (allowFull && full());
            });
            const bool announce = !stopping_ && announceDue();
            if (!stopping_ && !announce && Clock::now() < deadline
                    && !(allowFull && full())) continue;
            if (stopping_) {
                if (queue_.empty() || (hasSent && Clock::now() < deadline)) break;
                exiting = true;
            }
            allowFull = true;
            if (queue_.empty() && !monitoring_) {
                deadline = Clock::now() + interval_;
                continue;
            }
            station = config_;
            // One startup attempt; the announcement carries no spots.
            announced = announced || announce || !queue_.empty();
            std::size_t size = packetBaseSize(station);
            for (const auto& spot : queue_) {
                if (announce || size + recordSize(spot) + 3 > kPacketLimit) break;
                size += recordSize(spot);
                batch.push_back(spot);
            }
        }
        std::string error;
        if (fd < 0) fd = openReporterSocket(host_, service_, error);
        const auto now = std::chrono::system_clock::to_time_t(
            std::chrono::system_clock::now());
        if (fd >= 0 && (now <= 0 || static_cast<std::uint64_t>(now) > UINT32_MAX))
            error = "PSK Reporter system time is out of range";
        if (fd >= 0 && error.empty()) {
            const auto packet = reporterPacket(station, batch, static_cast<std::uint32_t>(now),
                                               sequence, sessionId);
            const auto count = send(fd, packet.data(), packet.size(), 0);
            if (count < 0 || static_cast<std::size_t>(count) != packet.size())
                error = "PSK Reporter send failed: " + std::string(std::strerror(errno));
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (error.empty()) {
                const auto sent = Clock::now();
                for (const auto& spot : batch) {
                    recent_[spot.callsign] = sent;
                    queue_.pop_front();
                }
                sequence += static_cast<std::uint32_t>(batch.size());
                // Announcements alone must not block flushing spots on exit.
                if (!batch.empty()) hasSent = true;
                error_.clear();
            } else {
                error_ = error;
                allowFull = false;
                if (fd >= 0) {
                    ::close(fd);
                    fd = -1;
                }
            }
        }
        if (exiting) break;
        deadline = Clock::now() + interval_;
    }
    if (fd >= 0) ::close(fd);
}

}  // namespace rtty
