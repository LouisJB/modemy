#include "rtty/ptt.hpp"

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <iostream>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#include <utility>

namespace rtty {

SerialRtsPtt::SerialRtsPtt(std::string device) : device_(std::move(device)) {}

SerialRtsPtt::~SerialRtsPtt() {
    if (fd_ >= 0) {
        std::string error;
        if (!unkey(error)) {
            std::cerr << "PTT cleanup failed: " << error << '\n';
        }
    }
}

bool SerialRtsPtt::key(std::string& error) {
    if (fd_ >= 0) {
        error = "PTT serial port is already open";
        return false;
    }
    fd_ = ::open(device_.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (fd_ < 0) {
        error = "Cannot open PTT port " + device_ + ": " + std::strerror(errno);
        return false;
    }
    if (::isatty(fd_) == 0) {
        error = "PTT port is not a serial terminal: " + device_;
        return false;
    }
    // Opening some serial drivers can itself assert RTS.
    rtsAttempted_ = true;
    termios options{};
    if (::tcgetattr(fd_, &options) != 0) {
        error = "Cannot inspect PTT port " + device_ + ": " + std::strerror(errno);
        return false;
    }
#ifdef CRTSCTS
    if ((options.c_cflag & CRTSCTS) != 0) {
        error = "RTS hardware flow control is enabled on PTT port " + device_;
        return false;
    }
#endif
    int rts = TIOCM_RTS;
    if (::ioctl(fd_, TIOCMBIS, &rts) != 0) {
        error = "Cannot assert RTS on " + device_ + ": " + std::strerror(errno);
        return false;
    }
    return true;
}

bool SerialRtsPtt::unkey(std::string& error) {
    if (fd_ < 0) {
        return true;
    }
    bool success = true;
    if (rtsAttempted_) {
        int rts = TIOCM_RTS;
        if (::ioctl(fd_, TIOCMBIC, &rts) != 0) {
            error = "Cannot release RTS on " + device_ + ": " + std::strerror(errno)
                + "; radio PTT may still be keyed";
            success = false;
        }
    }
    if (::close(fd_) != 0) {
        if (!error.empty()) {
            error += "; ";
        }
        error += "Cannot close PTT port " + device_ + ": " + std::strerror(errno);
        success = false;
    }
    fd_ = -1;
    rtsAttempted_ = false;
    return success;
}

}  // namespace rtty
