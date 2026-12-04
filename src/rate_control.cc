#include "xrdhover/rate_control.hh"

#include "xrdhover/run_config.hh"
#include "xrdhover/units.hh"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <ctime>

namespace xrdhover {
namespace {

using json = nlohmann::json;

std::optional<std::chrono::system_clock::time_point> ParseUpdatedUtc(const std::string& s) {
    std::tm tm{};
    if (!strptime(s.c_str(), "%Y-%m-%dT%H:%M:%SZ", &tm)) return std::nullopt;
    const time_t t = timegm(&tm);
    if (t == static_cast<time_t>(-1)) return std::nullopt;
    return std::chrono::system_clock::from_time_t(t);
}

}  // namespace

std::optional<ParsedRate> ParseRateDocument(const std::string& body) {
    json j;
    try {
        j = json::parse(body);
    } catch (const json::exception&) {
        return std::nullopt;
    }
    if (!j.is_object()) return std::nullopt;
    if (!j.contains("rate") || !j.contains("updated")) return std::nullopt;
    if (!j["rate"].is_string() || !j["updated"].is_string()) return std::nullopt;

    ParsedRate out;
    try {
        out.rate_bytes_per_s = ParseTargetRateString(j["rate"].get<std::string>());
    } catch (const std::runtime_error&) {
        return std::nullopt;
    }

    const auto updated = ParseUpdatedUtc(j["updated"].get<std::string>());
    if (!updated.has_value()) return std::nullopt;
    out.updated = *updated;
    return out;
}

bool DocumentIsFresh(std::chrono::system_clock::time_point updated,
                     std::chrono::system_clock::time_point now) {
    const auto delta = (now >= updated) ? (now - updated) : (updated - now);
    return delta <= kRateStaleAfter;
}

uint64_t ClampRate(uint64_t published, uint64_t ceiling) {
    return std::min(published, ceiling);
}

RateUpdate DecideRate(const RateHold& hold, uint64_t fallback, uint64_t chunk_bytes, bool poll_ok,
                      uint64_t polled_rate, std::chrono::steady_clock::time_point now) {
    const bool usable = poll_ok && polled_rate > 0 &&
                        polled_rate * kBucketCapacitySec >= chunk_bytes;

    uint64_t next;
    bool fresh = false;
    if (usable) {
        next = polled_rate;
        fresh = true;
    } else if (!hold.last_fresh.has_value() || (now - *hold.last_fresh) > kRateStaleAfter) {
        next = fallback;
    } else {
        next = hold.applied_bytes_per_s;
    }

    RateUpdate up;
    up.applied_bytes_per_s = next;
    up.fresh = fresh;
    up.changed = (next != hold.applied_bytes_per_s);
    up.drop_bank = (next < hold.applied_bytes_per_s);
    return up;
}

}  // namespace xrdhover