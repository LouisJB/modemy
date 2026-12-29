#pragma once

#include "rtty/decoded_spot.hpp"

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace rtty {

struct ReporterConfig {
    std::string callsign;
    std::string locator;
    std::uint64_t dialHz = 0;
    bool dynamicDial = false;
    std::string antenna = {};
    std::string rig = {};
};

struct ReporterSpot {
    std::string callsign;
    std::string locator;
    std::string mode;
    std::uint32_t frequencyHz;
    std::uint32_t utcSeconds;
    std::optional<std::int8_t> snrDb = std::nullopt;
};

std::string reporterSoftware();
bool validReporterConfig(const ReporterConfig& config, std::string& error);
bool validReporterCallsign(const std::string& callsign);
bool validReporterLocator(const std::string& locator);
std::vector<std::uint8_t> reporterPacket(const ReporterConfig& config,
    const std::vector<ReporterSpot>& spots, std::uint32_t timestamp,
    std::uint32_t sequence, std::uint32_t sessionId);

class PskReporter {
public:
    explicit PskReporter(ReporterConfig config);
    PskReporter(ReporterConfig config, std::string host, std::string service,
                std::chrono::milliseconds interval);
    ~PskReporter();
    PskReporter(const PskReporter&) = delete;
    PskReporter& operator=(const PskReporter&) = delete;

    void submit(const DecodedSpot& spot);
    void submit(const DecodedSpot& spot, std::uint64_t dialHz);
    // While monitoring, the receiver is announced even when there are no spots.
    void setStation(bool monitoring, const std::string& rig);
    std::size_t stop();
    bool active() const;
    std::string error() const;

private:
    void run();

    ReporterConfig config_;
    const std::string host_;
    const std::string service_;
    const std::chrono::milliseconds interval_;
    mutable std::mutex mutex_;
    std::condition_variable ready_;
    std::deque<ReporterSpot> queue_;
    std::map<std::string, std::chrono::steady_clock::time_point> recent_;
    std::string error_;
    bool monitoring_ = false;
    bool stopping_ = false;
    std::thread worker_;
};

}  // namespace rtty
