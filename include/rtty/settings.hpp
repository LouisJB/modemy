#pragma once

#include "rtty/squelch.hpp"

#include <filesystem>
#include <cstdint>
#include <string>
#include <vector>

namespace rtty {

struct AppSettings {
    int deviceIndex = -1;
    std::string deviceLabel;
    std::string modem = "RTTY";
    double baudRate = 45.45;
    double centerFrequency = 2210.0;
    double shift = 170.0;
    bool reversePolarity = false;
    bool afcEnabled = false;
    bool squelchEnabled = false;
    int squelchThresholdDbfs = kSquelchDefaultDbfs;
    SquelchMode squelchMode = SquelchMode::Wideband;
    int squelchBandThresholdDbfs = kSquelchDefaultDbfs;
    int squelchRelativeThresholdDb = kSquelchDefaultRelativeDb;
    double waterfallRangeDb = 75.0;
    bool txRsidEnabled = false;
    std::string callSign;
    std::string reporterLocator;
    std::uint64_t reporterDialHz = 0;
    bool pskReporterEnabled = false;
    double outputLevelPercent = 35.0;
    std::string pttPort;
};

struct SettingsDevice {
    int index;
    std::string label;
};

bool settingsDirectory(std::filesystem::path& directory, std::string& error);
bool loadSettings(const std::filesystem::path& path, AppSettings& settings,
                  bool& found, std::string& error);
bool saveSettings(const std::filesystem::path& path, const AppSettings& settings,
                  std::string& error);
bool resolveSavedDevice(const AppSettings& settings,
                        const std::vector<SettingsDevice>& devices,
                        int& index, std::string& error);
bool saveReceivedText(const std::filesystem::path& directory,
                      const std::string& text, std::filesystem::path& savedPath,
                      std::string& error);

}  // namespace rtty
