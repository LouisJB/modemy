#pragma once

#include <cstddef>
#include <functional>
#include <string>

#include "rtty/transmit_progress.hpp"

namespace rtty {

class ReceiveModem {
public:
    // Text callbacks can include '\b' to erase a previous displayed character.
    using TextCallback = std::function<void(char)>;

    virtual ~ReceiveModem() = default;

    virtual void process(const float* samples, std::size_t count) = 0;
    virtual void reset() = 0;
    virtual void setCenterFrequency(double centerFrequency) = 0;
    virtual void setTextCallback(TextCallback callback) = 0;
};

class TransmitModem {
public:
    virtual ~TransmitModem() = default;

    virtual bool enqueueCharacter(char character, std::string& error) = 0;
    virtual void finishAfterQueue() = 0;
    virtual void requestStop() = 0;
    virtual bool render(float* samples, std::size_t count) = 0;

    virtual std::uint64_t queuedCharacters() const {
        return progress_.queuedCharacters();
    }
    virtual std::uint64_t renderedCharacters() const {
        return progress_.completedCharacters();
    }

protected:
    TransmitProgress progress_;
};

}  // namespace rtty
