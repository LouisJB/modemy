#include "rtty/squelch.hpp"

#include <cmath>
#include <iostream>

namespace {

bool check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << message << '\n';
    }
    return condition;
}

double amplitude(double db) {
    return std::pow(10.0, db / 20.0);
}

}

int main() {
    rtty::Squelch squelch;
    squelch.process(0, 480, 48000);
    if (!check(squelch.allowsText(), "Disabled squelch suppressed text")
            || !check(!squelch.setThreshold(-81) && !squelch.setThreshold(1),
                      "Invalid threshold was accepted")
            || !check(squelch.setThreshold(-40), "Threshold rejected")) {
        return 1;
    }
    squelch.setEnabled(true);
    squelch.process(amplitude(-41), 480, 48000);
    if (!check(!squelch.allowsText(), "Below-threshold signal opened squelch")) {
        return 1;
    }
    squelch.process(amplitude(-39), 480, 48000);
    if (!check(squelch.allowsText() && squelch.status().open,
               "Above-threshold signal did not open squelch")) {
        return 1;
    }
    squelch.process(amplitude(-42), 48000, 48000);
    if (!check(squelch.allowsText(), "Hysteresis did not keep squelch open")) {
        return 1;
    }
    squelch.process(amplitude(-50), 9600, 48000);
    if (!check(squelch.allowsText(), "Squelch closed before hold time")) {
        return 1;
    }
    squelch.process(amplitude(-50), 4800, 48000);
    if (!check(!squelch.allowsText(), "Squelch did not close after hold time")) {
        return 1;
    }
    squelch.process(amplitude(-39), 480, 48000);
    squelch.process(amplitude(-50), 9600, 48000);
    squelch.process(amplitude(-39), 480, 48000);
    squelch.process(amplitude(-50), 9600, 48000);
    if (!check(squelch.allowsText(), "Signal did not reset the hold time")) {
        return 1;
    }
    squelch.reset();
    if (!check(!squelch.allowsText(), "Reset left squelch open")) {
        return 1;
    }
    squelch.setEnabled(false);
    if (!check(squelch.allowsText(), "Disabling squelch did not restore output")) {
        return 1;
    }
    return 0;
}
