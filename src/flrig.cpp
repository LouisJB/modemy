#include "rtty/flrig.hpp"

#include <arpa/inet.h>
#include <curl/curl.h>
#include <libxml/parser.h>
#include <libxml/tree.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <limits>
#include <stdexcept>
#include <utility>

namespace rtty {
namespace {

constexpr auto kMaxAge = std::chrono::seconds(3);
constexpr auto kHistory = std::chrono::minutes(10);
constexpr std::size_t kMaxResponse = 8192;
size_t receive(char* data, size_t size, size_t count, void* context) {
    if (size != 0 && count > kMaxResponse / size) return 0;
    const auto length = size * count;
    auto& response = *static_cast<std::string*>(context);
    if (length > kMaxResponse - response.size()) return 0;
    response.append(data, length);
    return length;
}

xmlNode* element(xmlNode* node, const char* name) {
    if (node == nullptr) return nullptr;
    for (node = node->children; node != nullptr; node = node->next) {
        if (node->type == XML_ELEMENT_NODE
                && xmlStrEqual(node->name, BAD_CAST name)) return node;
    }
    return nullptr;
}

enum class ResponseType { String, Integer, StringOrInteger, Any };

std::optional<std::string> parseResponse(const std::string& response, ResponseType type) {
    xmlDoc* document = xmlReadMemory(response.data(), static_cast<int>(response.size()),
                                    "flrig.xml", nullptr,
                                    XML_PARSE_NONET | XML_PARSE_NOERROR | XML_PARSE_NOWARNING);
    if (document == nullptr) return std::nullopt;
    const auto root = xmlDocGetRootElement(document);
    xmlNode* value = nullptr;
    if (document->intSubset == nullptr && document->extSubset == nullptr && root != nullptr
            && xmlStrEqual(root->name, BAD_CAST "methodResponse")
            && element(root, "fault") == nullptr) {
        value = element(element(element(root, "params"), "param"), "value");
    }
    xmlNode* string = nullptr;
    bool invalidType = false;
    if (value != nullptr) {
        for (xmlNode* child = value->children; child != nullptr; child = child->next) {
            if (child->type != XML_ELEMENT_NODE) continue;
            const bool isString = xmlStrEqual(child->name, BAD_CAST "string");
            const bool isInteger = xmlStrEqual(child->name, BAD_CAST "i4")
                || xmlStrEqual(child->name, BAD_CAST "int");
            const bool accepted = type == ResponseType::Any
                || (type != ResponseType::Integer && isString)
                || (type != ResponseType::String && isInteger);
            if (string != nullptr || !accepted) {
                invalidType = true;
                break;
            }
            string = child;
        }
    }
    xmlChar* content = value != nullptr && !invalidType
        ? xmlNodeGetContent(string != nullptr ? string : value) : nullptr;
    std::optional<std::string> result;
    if (content != nullptr) {
        result = reinterpret_cast<const char*>(content);
        xmlFree(content);
    }
    xmlFreeDoc(document);
    return result;
}

std::optional<std::string> request(CURL* curl, const char* method, std::string& failure,
                                   ResponseType type = ResponseType::String,
                                   const std::string& params = "<params/>") {
    std::string response;
    const std::string body = std::string("<?xml version=\"1.0\"?><methodCall><methodName>")
        + method + "</methodName>" + params + "</methodCall>";
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(body.size()));
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
    const CURLcode result = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    if (result != CURLE_OK)
        failure = std::string(method) + ": " + curl_easy_strerror(result);
    else if (status != 200)
        failure = std::string(method) + ": HTTP error " + std::to_string(status);
    else {
        auto value = parseResponse(response, type);
        if (value) return value;
        failure = std::string(method) + ": invalid XML-RPC response";
    }
    return std::nullopt;
}

bool setPtt(const std::string& endpoint, bool keyed, std::string& failure) {
    CURL* curl = curl_easy_init();
    if (curl == nullptr) {
        failure = "Cannot initialize flrig PTT request";
        return false;
    }
    const std::string url = "http://" + endpoint + "/RPC2";
    curl_slist* headers = curl_slist_append(nullptr, "Content-Type: text/xml");
    bool success = false;
    if (headers == nullptr) {
        failure = "Cannot allocate flrig PTT request headers";
    } else {
        curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl, CURLOPT_PROXY, "");
        curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, 1000L);
        curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, 3000L);
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, receive);
        const std::string params = std::string("<params><param><value><i4>")
            + (keyed ? "1" : "0") + "</i4></value></param></params>";
        success = request(curl, "rig.set_ptt", failure, ResponseType::Any, params).has_value();
        curl_slist_free_all(headers);
    }
    curl_easy_cleanup(curl);
    if (!success && failure.empty()) failure = "flrig PTT request failed";
    return success;
}

std::optional<FlrigMeter> readMeter(CURL* curl, bool transmitting) {
    std::string ignored;
    // Short timeout so a slow meter cannot age out the VFO samples.
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, 500L);
    if (!transmitting) {
        const auto ptt = request(curl, "rig.get_ptt", ignored, ResponseType::Integer);
        if (!ptt || (*ptt != "0" && *ptt != "1")) return std::nullopt;
        transmitting = *ptt == "1";
    }
    const auto text = request(curl, transmitting ? "rig.get_swrmeter" : "rig.get_smeter", ignored);
    if (!text) return std::nullopt;
    int value = 0;
    const auto parsed = std::from_chars(text->data(), text->data() + text->size(), value);
    if (parsed.ec != std::errc{} || parsed.ptr != text->data() + text->size()
            || value < 0 || value > 100) return std::nullopt;
    return FlrigMeter{transmitting, value};
}

std::optional<double> readPowerWatts(CURL* curl) {
    std::string ignored;
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, 250L);
    const auto scaleText = request(curl, "rig.get_pwrmeter_scale", ignored,
                                   ResponseType::StringOrInteger);
    if (!scaleText) return std::nullopt;
    int scale = 0;
    const auto parsedScale = std::from_chars(
        scaleText->data(), scaleText->data() + scaleText->size(), scale);
    if (parsedScale.ec != std::errc{} || parsedScale.ptr != scaleText->data() + scaleText->size()
            || scale <= 0) return std::nullopt;
    const auto powerText = request(curl, "rig.get_pwrmeter", ignored);
    if (!powerText) return std::nullopt;
    int power = 0;
    const auto parsedPower = std::from_chars(
        powerText->data(), powerText->data() + powerText->size(), power);
    if (parsedPower.ec != std::errc{} || parsedPower.ptr != powerText->data() + powerText->size()
            || power < 0) return std::nullopt;
    return static_cast<double>(power) / scale;
}

struct CurlGlobal {
    CURLcode result = curl_global_init(CURL_GLOBAL_DEFAULT);
    ~CurlGlobal() { if (result == CURLE_OK) curl_global_cleanup(); }
};

}  // namespace

bool validFlrigEndpoint(const std::string& endpoint) {
    if (endpoint.empty()) return true;
    std::size_t colon = endpoint.rfind(':');
    if (colon == std::string::npos || colon == 0 || colon + 1 == endpoint.size())
        return false;
    const auto host = endpoint.substr(0, colon);
    const auto port = endpoint.substr(colon + 1);
    unsigned number = 0;
    const auto parsed = std::from_chars(port.data(), port.data() + port.size(), number);
    if (parsed.ec != std::errc{} || parsed.ptr != port.data() + port.size()
            || number == 0 || number > 65535) return false;
    if (host.front() == '[' && host.back() == ']') {
        in6_addr address{};
        return inet_pton(AF_INET6, host.substr(1, host.size() - 2).c_str(), &address) == 1;
    }
    return host.size() <= 253 && std::all_of(host.begin(), host.end(), [](unsigned char ch) {
        return std::isalnum(ch) || ch == '.' || ch == '-';
    });
}

FlrigVfo::FlrigVfo(std::string endpoint, FlrigVfoId vfo)
    : endpoint_(std::move(endpoint)), vfo_(vfo) {
    if (endpoint_.empty() || !validFlrigEndpoint(endpoint_))
        throw std::invalid_argument("Invalid flrig endpoint");
    if (vfo_ != FlrigVfoId::A && vfo_ != FlrigVfoId::B)
        throw std::invalid_argument("Invalid flrig VFO");
    static CurlGlobal curl;
    if (curl.result != CURLE_OK) throw std::runtime_error("Cannot initialize libcurl");
    if ((curl_version_info(CURLVERSION_NOW)->features & CURL_VERSION_ASYNCHDNS) == 0)
        throw std::runtime_error("flrig requires libcurl with asynchronous DNS");
    worker_ = std::thread(&FlrigVfo::run, this);
}

FlrigVfo::~FlrigVfo() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
    }
    ready_.notify_one();
    if (worker_.joinable()) worker_.join();
}

std::optional<std::uint64_t> FlrigVfo::frequency() const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!error_.empty() || samples_.empty()
            || std::chrono::system_clock::now() - samples_.back().time > kMaxAge
            || std::chrono::system_clock::now() < samples_.back().time) return std::nullopt;
    return samples_.back().frequency;
}

std::optional<std::uint64_t> FlrigVfo::lastFrequency() const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto sample = std::find_if(samples_.rbegin(), samples_.rend(),
        [](const Sample& value) { return value.frequency != 0; });
    return sample == samples_.rend()
        ? std::nullopt : std::optional<std::uint64_t>(sample->frequency);
}

std::optional<std::uint64_t> FlrigVfo::frequencyForSlot(std::int64_t start, int seconds) const {
    const auto begin = std::chrono::system_clock::time_point(std::chrono::seconds(start));
    const auto end = begin + std::chrono::seconds(seconds);
    std::lock_guard<std::mutex> lock(mutex_);
    if (seconds <= 0 || samples_.empty()) {
        return std::nullopt;
    }
    const auto edgeTolerance = std::chrono::seconds(std::min(2, seconds / 4));
    const auto coreBegin = begin + edgeTolerance;
    const auto coreEnd = end - edgeTolerance;
    auto it = std::lower_bound(samples_.begin(), samples_.end(), coreBegin,
        [](const Sample& sample, const auto& time) { return sample.time < time; });
    if (it == samples_.end() || it->time - coreBegin > kMaxAge || it->frequency == 0) {
        return std::nullopt;
    }
    const auto hz = it->frequency;
    auto last = it->time;
    // Ignore short edge transitions between RX and TX; attribute the stable slot interior.
    for (++it; it != samples_.end() && it->time < coreEnd; ++it) {
        if (it->frequency != hz || it->time - last > kMaxAge) return std::nullopt;
        last = it->time;
    }
    if (coreEnd - last > kMaxAge) return std::nullopt;
    return hz;
}

std::string FlrigVfo::error() const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!error_.empty()) return error_;
    if (samples_.empty() || std::chrono::system_clock::now() - samples_.back().time > kMaxAge)
        return "flrig VFO " + std::string(vfo_ == FlrigVfoId::A ? "A" : "B")
            + " reading expired";
    return {};
}

std::optional<std::string> FlrigVfo::mode() const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto now = std::chrono::system_clock::now();
    if (!error_.empty() || !modeError_.empty() || !mode_ || samples_.empty()
            || now < modeTime_ || now - modeTime_ > kMaxAge
            || now < samples_.back().time || now - samples_.back().time > kMaxAge)
        return std::nullopt;
    return mode_;
}

std::string FlrigVfo::transceiver() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return transceiver_;
}

std::optional<FlrigMeter> FlrigVfo::meter() const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto now = std::chrono::system_clock::now();
    if (!error_.empty() || !meter_ || now < meterTime_ || now - meterTime_ > kMaxAge
            || (transmitting_ && !meter_->transmitting))
        return std::nullopt;
    return meter_;
}

std::optional<double> FlrigVfo::powerWatts() const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto now = std::chrono::system_clock::now();
    if (!transmitting_ || !error_.empty() || !powerWatts_
            || now < powerTime_ || now - powerTime_ > kMaxAge)
        return std::nullopt;
    return powerWatts_;
}

void FlrigVfo::setTransmitting(bool transmitting) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (transmitting_ != transmitting) {
        ++transmitGeneration_;
        powerWatts_.reset();
    }
    transmitting_ = transmitting;
}

bool FlrigVfo::key(std::string& failure) {
    if (!setPtt(endpoint_, true, failure)) return false;
    setTransmitting(true);
    return true;
}

bool FlrigVfo::unkey(std::string& failure) {
    if (!setPtt(endpoint_, false, failure)) return false;
    setTransmitting(false);
    return true;
}

std::string FlrigVfo::modeError() const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!error_.empty()) return error_;
    if (!modeError_.empty()) return modeError_;
    const auto now = std::chrono::system_clock::now();
    if (!mode_ || samples_.empty() || now < modeTime_ || now - modeTime_ > kMaxAge
            || now < samples_.back().time || now - samples_.back().time > kMaxAge)
        return "flrig mode reading expired";
    return {};
}

void FlrigVfo::run() {
    for (;;) {
        std::string failure;
        std::string modeFailure;
        std::optional<std::uint64_t> hz;
        std::optional<std::string> rigMode;
        std::string rigName;
        auto sampleTime = std::chrono::system_clock::now();
        std::chrono::system_clock::time_point modeTime{};
        std::optional<FlrigMeter> meter;
        double powerWatts = 0.0;
        bool powerAvailable = false;
        bool transmitting = false;
        std::uint64_t transmitGeneration = 0;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            transmitting = transmitting_;
            transmitGeneration = transmitGeneration_;
        }
        CURL* curl = curl_easy_init();
        if (curl == nullptr) {
            failure = "Cannot initialize flrig request";
        } else {
            const std::string url = "http://" + endpoint_ + "/RPC2";
            curl_slist* headers = curl_slist_append(nullptr, "Content-Type: text/xml");
            if (headers == nullptr) {
                failure = "Cannot allocate flrig request headers";
            } else {
                curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
                curl_easy_setopt(curl, CURLOPT_PROXY, "");
                curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
                curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, 1000L);
                curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, 3000L);
                curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
                curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, receive);
                const auto before = request(curl, "rig.get_xcvr", failure);
                if (before && before->empty()) failure = "flrig transceiver is offline";
                if (before && !before->empty()) {
                    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, 1000L);
                    rigMode = request(curl, vfo_ == FlrigVfoId::A
                        ? "rig.get_modeA" : "rig.get_modeB", modeFailure);
                    modeTime = std::chrono::system_clock::now();
                    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, 3000L);
                    if (rigMode && (rigMode->empty() || rigMode->size() > 32
                            || !std::all_of(rigMode->begin(), rigMode->end(), [](unsigned char ch) {
                                return ch >= 0x20 && ch <= 0x7e;
                            })
                            || std::all_of(rigMode->begin(), rigMode->end(),
                                [](unsigned char ch) { return ch == ' '; }))) {
                        rigMode.reset();
                        modeFailure = "Invalid flrig VFO mode";
                    }
                    const auto value = request(curl, vfo_ == FlrigVfoId::A
                        ? "rig.get_vfoA" : "rig.get_vfoB", failure);
                    sampleTime = std::chrono::system_clock::now();
                    if (value) {
                        std::uint64_t frequency = 0;
                        const auto parsed = std::from_chars(
                            value->data(), value->data() + value->size(), frequency);
                        if (parsed.ec != std::errc{} || parsed.ptr != value->data() + value->size()
                                || frequency == 0 || frequency > UINT32_MAX - 3000U) {
                            failure = std::string("Invalid flrig VFO ")
                                + (vfo_ == FlrigVfoId::A ? "A" : "B") + " frequency";
                        } else {
                            const auto after = request(curl, "rig.get_xcvr", failure);
                            if (after && *after == *before) {
                                hz = frequency;
                                rigName = *before;
                                meter = readMeter(curl, transmitting);
                                if (transmitting) {
                                    if (const auto reading = readPowerWatts(curl)) {
                                        powerWatts = *reading;
                                        powerAvailable = true;
                                    }
                                }
                            }
                            else if (after) failure = "flrig transceiver changed or went offline";
                        }
                    }
                }
                curl_slist_free_all(headers);
            }
            curl_easy_cleanup(curl);
        }
        std::unique_lock<std::mutex> lock(mutex_);
        const auto now = std::chrono::system_clock::now();
        if (!hz) sampleTime = now;
        if (!samples_.empty() && sampleTime < samples_.back().time) samples_.clear();
        samples_.push_back({sampleTime, hz.value_or(0)});
        while (!samples_.empty() && now - samples_.front().time > kHistory)
            samples_.pop_front();
        error_ = std::move(failure);
        mode_ = hz ? std::move(rigMode) : std::nullopt;
        modeError_ = hz ? std::move(modeFailure) : error_;
        modeTime_ = modeTime;
        meter_ = meter;
        meterTime_ = now;
        if (transmitting && transmitting_ && transmitGeneration == transmitGeneration_
                && powerAvailable) {
            powerWatts_ = powerWatts;
        } else {
            powerWatts_.reset();
        }
        powerTime_ = now;
        if (!rigName.empty()) transceiver_ = std::move(rigName);
        ready_.notify_all();
        if (ready_.wait_for(lock, std::chrono::seconds(1), [this] { return stopping_; })) return;
    }
}

}  // namespace rtty
