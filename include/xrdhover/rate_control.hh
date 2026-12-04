#ifndef XRDHOVER_RATE_CONTROL_HH
#define XRDHOVER_RATE_CONTROL_HH

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>

namespace xrdhover {

inline constexpr std::chrono::seconds kRateStaleAfter{60};

struct ParsedRate {
    uint64_t rate_bytes_per_s = 0;
    std::chrono::system_clock::time_point updated{};
};

struct RateHold {
    uint64_t applied_bytes_per_s = 0;
    std::optional<std::chrono::steady_clock::time_point> last_fresh;
};

struct RateUpdate {
    uint64_t applied_bytes_per_s = 0;
    bool drop_bank = false;
    bool changed = false;
    bool fresh = false;
};

std::optional<ParsedRate> ParseRateDocument(const std::string& body);
bool DocumentIsFresh(std::chrono::system_clock::time_point updated,
                     std::chrono::system_clock::time_point now);
uint64_t ClampRate(uint64_t published, uint64_t ceiling);
RateUpdate DecideRate(const RateHold& hold, uint64_t fallback, uint64_t chunk_bytes,
                      bool poll_ok, uint64_t polled_rate,
                      std::chrono::steady_clock::time_point now);

}  // namespace xrdhover

#endif  // XRDHOVER_RATE_CONTROL_HH