#ifndef XRDHOVER_OPEN_BACKOFF_HH
#define XRDHOVER_OPEN_BACKOFF_HH

#include <algorithm>
#include <chrono>
#include <mutex>

namespace xrdhover {

// Delay before the next open after sessions that moved no bytes. Such a session
// gives its tokens back, so the token bucket does not slow it. The delay doubles
// from kFirst to kMax and any session that read data clears it.
class OpenBackoff {
   public:
    using Clock = std::chrono::steady_clock;
    static constexpr std::chrono::milliseconds kFirst{100};
    static constexpr std::chrono::milliseconds kMax{30000};

    // Sessions that fail together count once: a failure inside the current
    // delay does not extend it.
    void OnNoData(Clock::time_point now) {
        std::lock_guard<std::mutex> lock(mu_);
        if (now < not_before_) return;
        delay_ = delay_.count() == 0 ? kFirst : std::min(delay_ * 2, kMax);
        not_before_ = now + delay_;
    }

    void OnData() {
        std::lock_guard<std::mutex> lock(mu_);
        delay_ = std::chrono::milliseconds{0};
        not_before_ = Clock::time_point{};
    }

    Clock::time_point NotBefore() const {
        std::lock_guard<std::mutex> lock(mu_);
        return not_before_;
    }

   private:
    mutable std::mutex mu_;
    std::chrono::milliseconds delay_{0};
    Clock::time_point not_before_{};
};

}  // namespace xrdhover

#endif  // XRDHOVER_OPEN_BACKOFF_HH
