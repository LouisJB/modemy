#pragma once

#include <cstdint>
#include <ctime>
#include <filesystem>
#include <string>
#include <string_view>

namespace rtty {

struct AdifContact {
    std::string callsign;
    std::string stationCallsign;
    std::string modem;
    std::uint64_t dialHz = 0;
    std::uint64_t audioHz = 0;
    std::time_t loggedAt = 0;
};

bool validContactCallsign(std::string_view callsign);
bool adifRecord(const AdifContact& contact, std::string& record,
                std::string& error);
bool appendAdifContact(const std::filesystem::path& path,
                       const AdifContact& contact, std::string& error);

}  // namespace rtty
