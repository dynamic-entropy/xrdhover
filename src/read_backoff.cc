#include "xrdhover/read_backoff.hh"

#include <algorithm>

namespace xrdhover {

ReadBackoff::ReadBackoff(Clock::time_point start, uint64_t seed) : rng_(seed), last_read_(start) {}

void ReadBackoff::OnRead(Clock::time_point now) {
    std::lock_guard<std::mutex> lock(mu_);
    last_read_ = now;
    failures_ = 0;
    delay_ = std::chrono::seconds{0};
    retry_at_ = Clock::time_point::min();
}

void ReadBackoff::OnFail(Clock::time_point started, Clock::time_point now) {
    std::lock_guard<std::mutex> lock(mu_);
    ++failures_;
    if (failures_ < kFreeFailures) return;
    // Sessions that were already in flight when the delay was raised say
    // nothing new. Without this, one burst would go straight to kMaxDelay.
    if (delay_.count() > 0 && started < delayed_at_) return;
    delay_ = delay_.count() == 0 ? kFirstDelay : std::min(delay_ * 2, kMaxDelay);
    delayed_at_ = now;
    const std::chrono::duration<double> wait =
        delay_ * std::uniform_real_distribution<double>(0.5, 1.0)(rng_);
    retry_at_ = now + std::chrono::duration_cast<Clock::duration>(wait);
}

void ReadBackoff::OnStart() {
    std::lock_guard<std::mutex> lock(mu_);
    if (delay_.count() > 0) retry_at_ = Clock::time_point::max();
}

ReadBackoff::Clock::time_point ReadBackoff::RetryAt() const {
    std::lock_guard<std::mutex> lock(mu_);
    return retry_at_;
}

ReadBackoff::Clock::time_point ReadBackoff::GiveUpAt() const {
    std::lock_guard<std::mutex> lock(mu_);
    return failures_ == 0 ? Clock::time_point::max() : last_read_ + kGiveUpAfter;
}

}  // namespace xrdhover
