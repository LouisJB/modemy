#pragma once

#include "rtty/modem.hpp"
#include "rtty/text_edit.hpp"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace rtty {

class TransmitBuffer {
public:
    struct View {
        std::string text;
        std::vector<bool> written;
    };

    View view(std::uint64_t writtenCharacters) const {
        View result;
        for (const auto& operation : operations_) {
            if (operation.character == '\b') {
                if (erasePreviousCharacter(result.text)) {
                    result.written.pop_back();
                }
            } else {
                result.text.push_back(operation.character);
                result.written.push_back(isWritten(operation, writtenCharacters));
            }
        }
        return result;
    }

    void append(char character, std::uint64_t ordinal = 0) {
        operations_.push_back({character, ordinal, false});
    }

    bool erasePendingTail() {
        if (operations_.empty() || operations_.back().written
                || operations_.back().ordinal != 0
                || operations_.back().character == '\b') {
            return false;
        }
        operations_.pop_back();
        return true;
    }

    bool queuePending(TransmitModem& modem, std::string& error) {
        std::vector<std::uint64_t> ordinals;
        for (const auto& operation : operations_) {
            if (operation.written) {
                continue;
            }
            if ((operation.character == '\n'
                    && !modem.enqueueCharacter('\r', error))
                    || !modem.enqueueCharacter(operation.character, error)) {
                return false;
            }
            ordinals.push_back(modem.queuedCharacters());
        }
        std::size_t next = 0;
        for (auto& operation : operations_) {
            if (!operation.written) {
                operation.ordinal = ordinals[next++];
            }
        }
        return true;
    }

    void endTransmission(std::uint64_t writtenCharacters) {
        compactWritten(writtenCharacters);
        for (auto& operation : operations_) {
            operation.written = isWritten(operation, writtenCharacters);
            operation.ordinal = 0;
        }
    }

    void compactWritten(std::uint64_t writtenCharacters) {
        std::size_t prefix = 0;
        bool newlyWritten = false;
        while (prefix < operations_.size()
                && isWritten(operations_[prefix], writtenCharacters)) {
            newlyWritten = newlyWritten || !operations_[prefix].written;
            ++prefix;
        }
        if (!newlyWritten) {
            return;
        }
        std::vector<Operation> compacted;
        for (std::size_t i = 0; i < prefix; ++i) {
            const char character = operations_[i].character;
            if (character == '\b') {
                if (!compacted.empty() && compacted.back().character != '\n'
                        && compacted.back().character != '\r') {
                    compacted.pop_back();
                }
            } else {
                compacted.push_back({character, 0, true});
            }
        }
        compacted.insert(compacted.end(), operations_.begin() + prefix,
                         operations_.end());
        operations_ = std::move(compacted);
    }

    std::size_t operationCount() const {
        return operations_.size();
    }

    void clear() {
        operations_.clear();
    }

private:
    struct Operation {
        char character;
        std::uint64_t ordinal;
        bool written;
    };

    static bool isWritten(const Operation& operation,
                          std::uint64_t writtenCharacters) {
        return operation.written
            || (operation.ordinal != 0 && operation.ordinal <= writtenCharacters);
    }

    std::vector<Operation> operations_;
};

}  // namespace rtty
