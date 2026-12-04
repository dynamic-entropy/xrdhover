#ifndef XRDHOVER_TOKEN_BUCKET_HH
#define XRDHOVER_TOKEN_BUCKET_HH

#include <chrono>
#include <cstdint>
#include <mutex>
#include <optional>

namespace xrdhover {

// Bytes/sec token bucket. Thread-safe. rate_bytes_per_s == 0 → uncapped.
// Refill adds elapsed seconds times rate_bytes_per_s, and never stores more
// than capacity_bytes. initial_bytes defaults to a full bucket. Acquire of
// n > capacity fails immediately.
class TokenBucket {
   public:
    explicit TokenBucket(uint64_t rate_bytes_per_s, uint64_t capacity_bytes = 0,
                         std::optional<uint64_t> initial_bytes = std::nullopt);

    // Non-blocking take. Returns true if n tokens were taken.
    bool TryAcquire(uint64_t n);

    // Block until n tokens available or deadline (steady_clock) passes.
    bool AcquireUntil(uint64_t n, std::chrono::steady_clock::time_point deadline);

    void Refund(uint64_t n);

    // Seconds until n tokens are available (0 if already). Huge if n > capacity.
    double SecondsUntil(uint64_t n);

    // drop_bank clears credit after refilling at the old rate.
    // A rise leaves the credit in place and only raises the cap.
    void SetRate(uint64_t rate_bytes_per_s, uint64_t capacity_bytes, bool drop_bank);

    uint64_t rate_bytes_per_s() const;
    uint64_t capacity_bytes() const;

   private:
    void RefillUnlocked(std::chrono::steady_clock::time_point now);

    uint64_t rate_bytes_per_s_;
    uint64_t capacity_;
    double tokens_ = 0.0;
    std::chrono::steady_clock::time_point last_;
    mutable std::mutex mu_;
};

}  // namespace xrdhover

#endif  // XRDHOVER_TOKEN_BUCKET_HH
