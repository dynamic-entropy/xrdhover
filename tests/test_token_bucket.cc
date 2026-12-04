#include "xrdhover/token_bucket.hh"

#include <gtest/gtest.h>

#include <chrono>
#include <thread>

using xrdhover::TokenBucket;
using Clock = std::chrono::steady_clock;

TEST(TokenBucket, Uncapped) {
    TokenBucket b(0);
    EXPECT_TRUE(b.TryAcquire(1ull << 40));
}

TEST(TokenBucket, AcquireAndRefund) {
    TokenBucket b(1 << 20, 1 << 20);  // 1 MiB/s, capacity 1 MiB
    EXPECT_TRUE(b.TryAcquire(512 * 1024));
    EXPECT_TRUE(b.TryAcquire(512 * 1024));
    EXPECT_FALSE(b.TryAcquire(1));
    b.Refund(100);
    EXPECT_TRUE(b.TryAcquire(100));
}

TEST(TokenBucket, Refills) {
    TokenBucket b(10 * 1024 * 1024, 1024);  // fast refill, small capacity
    EXPECT_TRUE(b.TryAcquire(1024));
    EXPECT_FALSE(b.TryAcquire(1024));
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    EXPECT_TRUE(b.TryAcquire(1024));
}

TEST(TokenBucket, AcquireUntilDeadline) {
    TokenBucket b(1, 1);  // 1 byte/s
    EXPECT_TRUE(b.TryAcquire(1));
    const auto deadline = Clock::now() + std::chrono::milliseconds(5);
    EXPECT_FALSE(b.AcquireUntil(1000000, deadline));
}

TEST(TokenBucket, ChargeLargerThanCapacityFailsFast) {
    TokenBucket b(50ull << 20, 50ull << 20);  // 50 MiB/s, 50 MiB capacity
    const auto deadline = Clock::now() + std::chrono::milliseconds(50);
    EXPECT_FALSE(b.AcquireUntil(100ull << 20, deadline));  // 100 MiB > capacity
}

TEST(TokenBucket, SecondsUntil) {
    TokenBucket b(1 << 20, 1 << 20);  // 1 MiB/s, 1 MiB capacity
    EXPECT_EQ(b.SecondsUntil(1 << 20), 0.0);
    EXPECT_TRUE(b.TryAcquire(1 << 20));
    const double wait = b.SecondsUntil(1 << 20);
    EXPECT_GT(wait, 0.9);
    EXPECT_LT(wait, 1.1);
    EXPECT_GT(b.SecondsUntil(1ull << 40), 1e6);  // larger than capacity
}

TEST(TokenBucket, CutDropsTheBank) {
    xrdhover::TokenBucket bucket(1000, 20'000, 5'000);
    bucket.SetRate(100, 2'000, true);
    EXPECT_EQ(bucket.rate_bytes_per_s(), 100u);
    EXPECT_EQ(bucket.capacity_bytes(), 2'000u);
    EXPECT_FALSE(bucket.TryAcquire(1));
}

TEST(TokenBucket, RiseKeepsTheBank) {
    xrdhover::TokenBucket bucket(100, 2'000, 500);
    bucket.SetRate(1000, 20'000, false);
    EXPECT_EQ(bucket.rate_bytes_per_s(), 1000u);
    EXPECT_EQ(bucket.capacity_bytes(), 20'000u);
    EXPECT_TRUE(bucket.TryAcquire(500));
    EXPECT_FALSE(bucket.TryAcquire(500));
}
