#pragma once

#include <string>

namespace rtty {

class Ptt {
public:
    virtual ~Ptt() = default;
    virtual bool key(std::string& error) = 0;
    virtual bool unkey(std::string& error) = 0;
};

class SerialRtsPtt : public Ptt {
public:
    explicit SerialRtsPtt(std::string device);
    ~SerialRtsPtt() override;

    SerialRtsPtt(const SerialRtsPtt&) = delete;
    SerialRtsPtt& operator=(const SerialRtsPtt&) = delete;

    bool key(std::string& error) override;
    bool unkey(std::string& error) override;

private:
    std::string device_;
    int fd_ = -1;
    bool rtsAttempted_ = false;
};

}  // namespace rtty
