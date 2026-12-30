#pragma once

#include <filesystem>
#include <string>

namespace rtty {

bool renderClosingTemplate(const std::filesystem::path& path,
                           const std::string& myCallsign,
                           const std::string& otherCallsign,
                           std::string& text, std::string& error);

bool renderSignoffTemplate(const std::filesystem::path& path,
                           const std::string& myCallsign,
                           const std::string& otherCallsign,
                           std::string& text, std::string& error);

bool renderCqTemplate(const std::filesystem::path& path,
                      const std::string& myCallsign,
                      const std::string& otherCallsign,
                      std::string& text, std::string& error);

bool renderBeaconTemplate(const std::filesystem::path& path,
                          const std::string& myCallsign,
                          const std::string& otherCallsign,
                          std::string& text, std::string& error);

}  // namespace rtty
