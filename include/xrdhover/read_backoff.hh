#ifndef XRDHOVER_READ_BACKOFF_HH
#define XRDHOVER_READ_BACKOFF_HH

#include <chrono>
#include <cstdint>
#include <mutex>
#include <random>

namespace xrdhover {

// Process exit code when a run ends early because nothing could be read.
// tckestrel waits before it submits that index again.
inline constexpr int kExitNoReads = 3;

// Slows down new sessions while none of them can read.
//
// A failed session gives its tokens back, so the token bucket does not limit
// failures. After kFreeFailures in a row, one session is tried at a time. The
// wait before it starts at kFirstDelay and doubles to kMaxDelay. Any read that
// returns data ends the backoff, so a list with some bad files keeps its rate.
//
// Each wait is 50 to 100% of the delay, so jobs that started together do not
// retry together. Thread-safe.
class ReadBackoff {
   public:
    using Clock = std::chrono::steady_clock;

    static constexpr uint32_t kFreeFailures = 10;
    static constexpr std::chrono::seconds kFirstDelay{1};
    static constexpr std::chrono::seconds kMaxDelay{60};
    static constexpr std::chrono::seconds kGiveUpAfter{600};

    ReadBackoff(Clock::time_point start, uint64_t seed);

    // A read returned data.
    void OnRead(Clock::time_point now);

    // A session that started at `started` ended without reading anything.
    void OnFail(Clock::time_point started, Clock::time_point now);

    // A new session starts now.
    void OnStart();

    // Earliest time for a new session. time_point::min() when there is no
    // backoff, max() while the one session being tried has not ended.
    Clock::time_point RetryAt() const;

    // kGiveUpAfter past the last read, or past the start of the run. max()
    // when nothing has failed since then.
    Clock::time_point GiveUpAt() const;

   private:
    mutable std::mutex mu_;
    std::mt19937_64 rng_;
    Clock::time_point last_read_;
    Clock::time_point delayed_at_{};  // when delay_ was last raised
    Clock::time_point retry_at_ = Clock::time_point::min();
    std::chrono::seconds delay_{0};  // 0 when there is no backoff
    uint32_t failures_ = 0;          // in a row
};

}  // namespace xrdhover

#endif  // XRDHOVER_READ_BACKOFF_HH
