#include "rtty/qso_template.hpp"

#include <fstream>
#include <string_view>

namespace rtty {
namespace {
constexpr std::string_view kDefaultTemplate =
    "btu $otherCallsign de $myCallsign k";
constexpr std::string_view kDefaultSignoff =
    "73 $otherCallsign de $myCallsign sk";
constexpr std::string_view kDefaultCq =
    "cq cq cq\ncq cq cq\n\nde $myCallsign $myCallsign pse k";
constexpr std::string_view kDefaultBeacon = "beacon de $myCallsign $myCallsign";
constexpr std::size_t kMaximumTemplateSize = 8192;

struct TemplateKind {
    std::string_view defaultText;
    const char* name;
    const char* title;
};

constexpr TemplateKind kClosing{kDefaultTemplate, "closing", "Closing"};
constexpr TemplateKind kSignoff{kDefaultSignoff, "sign-off", "Sign-off"};
constexpr TemplateKind kCq{kDefaultCq, "CQ", "CQ"};
constexpr TemplateKind kBeacon{kDefaultBeacon, "beacon", "Beacon"};

bool variableCharacter(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
        || (c >= '0' && c <= '9') || c == '_';
}
bool renderTemplate(const std::filesystem::path& path,
                    const std::string& myCallsign,
                    const std::string& otherCallsign,
                    std::string& text, std::string& error, const TemplateKind& kind) {
    const std::string name = kind.name;
    const std::string title = kind.title;
    text.clear();
    error.clear();
    if (myCallsign.empty()) {
        error = "Configure your callsign before using the " + name + " template";
        return false;
    }

    std::error_code ec;
    const auto status = std::filesystem::symlink_status(path, ec);
    if (ec && ec != std::errc::no_such_file_or_directory) {
        error = "Cannot inspect " + name + " template: " + ec.message();
        return false;
    }
    std::string source;
    if (!std::filesystem::exists(status)) {
        source = kind.defaultText;
    } else {
        std::ifstream input(path, std::ios::binary);
        if (!input) {
            error = "Cannot open " + name + " template: " + path.string();
            return false;
        }
        char ch;
        while (input.get(ch)) {
            if (source.size() == kMaximumTemplateSize) {
                error = title + " template exceeds 8192 bytes";
                return false;
            }
            source.push_back(ch);
        }
        if (!input.eof()) {
            error = "Cannot read " + name + " template: " + path.string();
            return false;
        }
        if (!source.empty() && source.back() == '\n') {
            source.pop_back();
            if (!source.empty() && source.back() == '\r') source.pop_back();
        }
    }
    if (source.empty()) {
        error = title + " template is empty";
        return false;
    }

    for (std::size_t i = 0; i < source.size();) {
        if (source[i] != '$') {
            const unsigned char ch = static_cast<unsigned char>(source[i]);
            if (ch == '\r' && i + 1 < source.size() && source[i + 1] == '\n') {
                text.push_back('\n');
                i += 2;
            } else if (ch == '\n' || (ch >= 32 && ch <= 126)) {
                text.push_back(static_cast<char>(ch));
                ++i;
            } else {
                error = title + " template must contain printable ASCII or newlines";
                text.clear();
                return false;
            }
            continue;
        }
        const auto start = ++i;
        while (i < source.size() && variableCharacter(source[i])) ++i;
        const std::string_view variable(source.data() + start, i - start);
        if (variable == "myCallsign") {
            text += myCallsign;
        } else if (variable == "otherCallsign") {
            text += otherCallsign;
            if (otherCallsign.empty()) {
                if (i < source.size() && source[i] == ' '
                        && (text.empty() || text.back() == ' ')) {
                    ++i;
                } else if ((i == source.size() || source[i] == '\n'
                            || source[i] == '\r')
                           && !text.empty() && text.back() == ' ') {
                    text.pop_back();
                }
            }
        } else {
            error = "Unknown " + name + " template variable: $" + std::string(variable);
            text.clear();
            return false;
        }
    }
    if (text.size() > kMaximumTemplateSize) {
        error = "Expanded " + name + " template exceeds 8192 characters";
        text.clear();
        return false;
    }
    if (text.empty()) {
        error = title + " template expands to empty text";
        return false;
    }
    return true;
}
}

bool renderClosingTemplate(const std::filesystem::path& path,
                           const std::string& myCallsign,
                           const std::string& otherCallsign,
                           std::string& text, std::string& error) {
    return renderTemplate(path, myCallsign, otherCallsign, text, error, kClosing);
}

bool renderSignoffTemplate(const std::filesystem::path& path,
                           const std::string& myCallsign,
                           const std::string& otherCallsign,
                           std::string& text, std::string& error) {
    return renderTemplate(path, myCallsign, otherCallsign, text, error, kSignoff);
}

bool renderCqTemplate(const std::filesystem::path& path,
                      const std::string& myCallsign,
                      const std::string& otherCallsign,
                      std::string& text, std::string& error) {
    return renderTemplate(path, myCallsign, otherCallsign, text, error, kCq);
}

bool renderBeaconTemplate(const std::filesystem::path& path,
                          const std::string& myCallsign,
                          const std::string& otherCallsign,
                          std::string& text, std::string& error) {
    return renderTemplate(path, myCallsign, otherCallsign, text, error, kBeacon);
}

}  // namespace rtty
