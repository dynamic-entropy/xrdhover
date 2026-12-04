#include "xrdhover/token_bucket.hh"

#include <algorithm>
#include <thread>

namespace xrdhover {

TokenBucket::TokenBucket(uint64_t rate_bytes_per_s, uint64_t capacity_bytes,
                         std::optional<uint64_t> initial_bytes)
    : rate_bytes_per_s_(rate_bytes_per_s),
      capacity_(capacity_bytes > 0 ? capacity_bytes : (rate_bytes_per_s > 0 ? rate_bytes_per_s : 1)),
      tokens_(0.0),
      last_(std::chrono::steady_clock::now()) {
    const uint64_t initial = initial_bytes.value_or(capacity_);
    tokens_ = std::min(static_cast<double>(capacity_), static_cast<double>(initial));
}

void TokenBucket::RefillUnlocked(std::chrono::steady_clock::time_point now) {
    if (rate_bytes_per_s_ == 0) return;
    const double dt = std::chrono::duration<double>(now - last_).count();
    if (dt <= 0) return;
    tokens_ = std::min(static_cast<double>(capacity_), tokens_ + dt * static_cast<double>(rate_bytes_per_s_));
    last_ = now;
}

void TokenBucket::SetRate(uint64_t rate_bytes_per_s, uint64_t capacity_bytes, bool drop_bank) {
    std::lock_guard<std::mutex> lock(mu_);
    const auto now = std::chrono::steady_clock::now();
    RefillUnlocked(now);
    rate_bytes_per_s_ = rate_bytes_per_s;
    capacity_ = capacity_bytes > 0 ? capacity_bytes : 1;
    tokens_ = drop_bank ? 0.0 : std::min(tokens_, static_cast<double>(capacity_));
    last_ = now;
}

bool TokenBucket::TryAcquire(uint64_t n) {
    if (n == 0) return true;
    std::lock_guard<std::mutex> lock(mu_);
    if (rate_bytes_per_s_ == 0) return true;
    if (n > capacity_) return false;
    RefillUnlocked(std::chrono::steady_clock::now());
    if (tokens_ < static_cast<double>(n)) return false;
    tokens_ -= static_cast<double>(n);
    return true;
}

bool TokenBucket::AcquireUntil(uint64_t n, std::chrono::steady_clock::time_point deadline) {
    if (n == 0) return true;

    for (;;) {
        uint64_t rate = 0;
        double deficit = 0;
        {
            std::lock_guard<std::mutex> lock(mu_);
            if (rate_bytes_per_s_ == 0) return true;
            // A cut can shrink capacity below n. Re-read after every sleep.
            if (n > capacity_) return false;
            const auto now = std::chrono::steady_clock::now();
            RefillUnlocked(now);
            if (tokens_ >= static_cast<double>(n)) {
                tokens_ -= static_cast<double>(n);
                return true;
            }
            if (now >= deadline) return false;
            deficit = static_cast<double>(n) - tokens_;
            rate = rate_bytes_per_s_;
        }
        if (deficit <= 0) continue;

        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) return false;

        auto sleep_for = std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::duration<double>(deficit / static_cast<double>(rate)));
        sleep_for = std::min(sleep_for, std::chrono::duration_cast<std::chrono::nanoseconds>(deadline - now));
        sleep_for = std::min(sleep_for, std::chrono::nanoseconds(20'000'000));
        if (sleep_for.count() > 0) std::this_thread::sleep_for(sleep_for);
    }
}

double TokenBucket::SecondsUntil(uint64_t n) {
    if (n == 0) return 0.0;
    std::lock_guard<std::mutex> lock(mu_);
    if (rate_bytes_per_s_ == 0) return 0.0;
    if (n > capacity_) return 1e12;
    RefillUnlocked(std::chrono::steady_clock::now());
    if (tokens_ >= static_cast<double>(n)) return 0.0;
    return (static_cast<double>(n) - tokens_) / static_cast<double>(rate_bytes_per_s_);
}

void TokenBucket::Refund(uint64_t n) {
    if (n == 0) return;
    std::lock_guard<std::mutex> lock(mu_);
    if (rate_bytes_per_s_ == 0) return;
    RefillUnlocked(std::chrono::steady_clock::now());
    tokens_ = std::min(static_cast<double>(capacity_), tokens_ + static_cast<double>(n));
}

uint64_t TokenBucket::rate_bytes_per_s() const {
    std::lock_guard<std::mutex> lock(mu_);
    return rate_bytes_per_s_;
}

uint64_t TokenBucket::capacity_bytes() const {
    std::lock_guard<std::mutex> lock(mu_);
    return capacity_;
}

}  // namespace xrdhover
