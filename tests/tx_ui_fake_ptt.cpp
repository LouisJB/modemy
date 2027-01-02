#include "rtty/ptt.hpp"

#include <utility>

namespace rtty {

SerialRtsPtt::SerialRtsPtt(std::string device) : device_(std::move(device)) {}
SerialRtsPtt::~SerialRtsPtt() = default;

bool SerialRtsPtt::key(std::string& error) {
    if (fd_ >= 0) {
        error = "PTT already keyed";
        return false;
    }
    fd_ = 1;
    rtsAttempted_ = true;
    return true;
}

bool SerialRtsPtt::unkey(std::string&) {
    if (rtsAttempted_) rtsAttempted_ = false;
    fd_ = -1;
    return true;
}

}  // namespace rtty
