#include "rtty/ptt.hpp"

#include <iostream>
#include <string>

int main() {
    std::string error;
    rtty::SerialRtsPtt missing("/dev/modemy-ptt-device-does-not-exist");
    if (missing.key(error) || error.empty() || !missing.unkey(error)) {
        std::cerr << "Missing PTT device did not fail safely\n";
        return 1;
    }
    error.clear();
    rtty::SerialRtsPtt nonSerial("/dev/null");
    if (nonSerial.key(error) || error.empty() || !nonSerial.unkey(error)) {
        std::cerr << "Non-serial PTT device did not fail safely\n";
        return 1;
    }
    return 0;
}
