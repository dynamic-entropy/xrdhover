#include "xrdhover/file_session.hh"
#include "xrdhover/run_config.hh"
#include "xrdhover/token_bucket.hh"

#include <stdexcept>

#include <gtest/gtest.h>

using xrdhover::ComputeBucketCapacity;
using xrdhover::ComputeBucketRefill;
using xrdhover::ComputeOpBytes;
using xrdhover::ResolveRunConfig;
using xrdhover::RunConfig;
using xrdhover::TokenBucket;

TEST(BucketRefill, TwoPercentAboveConfiguredRate) {
    RunConfig cfg;
    cfg.target_rate_bytes_per_s = 12500000;  // 100 Mbps, the 0.1 Gbps job
    EXPECT_EQ(ComputeBucketRefill(cfg), 12750000u);
    EXPECT_EQ(ComputeBucketCapacity(cfg), 250000000u);
}

TEST(BucketRefill, UncappedStaysUncapped) {
    RunConfig cfg;
    cfg.target_rate_bytes_per_s = 0;
    EXPECT_EQ(ComputeBucketRefill(cfg), 0u);
}

TEST(BucketCapacity, TwentySecondsOfTargetRate) {
    RunConfig cfg;
    cfg.target_rate_bytes_per_s = 12500000;  // 100 Mbps
    cfg.chunk_size = 16777216;               // 16 MiB
    cfg.max_inflight = 16;
    cfg.max_bytes = 32ull << 20;
    cfg.pattern = xrdhover::PatternType::Sequential;
    EXPECT_EQ(ComputeBucketCapacity(cfg), cfg.target_rate_bytes_per_s * xrdhover::kBucketCapacitySec);
    EXPECT_EQ(ComputeBucketCapacity(cfg), 250000000u);
    EXPECT_EQ(xrdhover::ComputeBucketInitial(cfg), cfg.chunk_size);
    EXPECT_EQ(ComputeOpBytes(cfg, false), cfg.chunk_size);
    EXPECT_GT(ComputeBucketCapacity(cfg), cfg.chunk_size * 10);
}

TEST(BucketCapacity, VectorChargeDoesNotChangeCapacity) {
    RunConfig cfg;
    cfg.target_rate_bytes_per_s = 12500000;
    cfg.chunk_size = 1 << 20;
    cfg.vector_chunks = 8;
    cfg.pattern = xrdhover::PatternType::Vector;
    EXPECT_EQ(ComputeBucketCapacity(cfg), cfg.target_rate_bytes_per_s * 20);
    EXPECT_EQ(xrdhover::ComputeBucketInitial(cfg), cfg.chunk_size * cfg.vector_chunks);
    EXPECT_EQ(ComputeOpBytes(cfg, true), cfg.chunk_size * cfg.vector_chunks);
}

TEST(BucketCapacity, UncappedIsZero) {
    RunConfig cfg;
    cfg.target_rate_bytes_per_s = 0;
    cfg.chunk_size = 1 << 20;
    EXPECT_EQ(ComputeBucketCapacity(cfg), 0u);
    ResolveRunConfig(cfg);
    EXPECT_EQ(cfg.max_bytes, 0u);
}

TEST(BucketCapacity, ChargeLargerThanTwentySecondsFails) {
    RunConfig cfg;
    cfg.target_rate_bytes_per_s = 12500000;
    cfg.chunk_size = 300000000;  // 300 MB is more than twenty seconds at 100 Mbps
    cfg.pattern = xrdhover::PatternType::Sequential;
    EXPECT_GT(ComputeOpBytes(cfg, false), ComputeBucketCapacity(cfg));
    EXPECT_THROW(ResolveRunConfig(cfg), std::runtime_error);
}

TEST(BucketCapacity, ExplicitSessionSizeIsUnchanged) {
    RunConfig cfg;
    cfg.target_rate_bytes_per_s = 12500000;
    cfg.chunk_size = 1 << 20;
    cfg.max_bytes = 32ull << 20;
    ResolveRunConfig(cfg);
    EXPECT_EQ(cfg.max_bytes, 32ull << 20);
}

TEST(BucketCapacity, UncappedKeepsExplicitMaxBytes) {
    RunConfig cfg;
    cfg.max_bytes = 32ull << 20;
    cfg.target_rate_bytes_per_s = 0;
    ResolveRunConfig(cfg);
    EXPECT_EQ(cfg.max_bytes, 32ull << 20);
}

TEST(TokenBucket, StartsAtOneReadAndBanksAStall) {
    constexpr uint64_t kRate = 12500000;
    constexpr uint64_t kRead = 16777216;
    constexpr uint64_t kCap = kRate * 20;
    TokenBucket bucket(kRate, kCap, kRead);
    EXPECT_EQ(bucket.capacity_bytes(), kCap);
    EXPECT_EQ(bucket.SecondsUntil(kRead), 0.0);
    EXPECT_TRUE(bucket.TryAcquire(kRead));
    const double wait = bucket.SecondsUntil(kRead);
    const double one_read = static_cast<double>(kRead) / static_cast<double>(kRate);
    EXPECT_NEAR(wait, one_read, 0.05);
    EXPECT_GT(bucket.SecondsUntil(kCap), 10.0);
}

TEST(SessionOpBytes, ReadAndVector) {
    xrdhover::FileSessionOptions o;
    o.chunk_size = 8 << 20;
    o.vector_chunks = 0;
    EXPECT_EQ(xrdhover::SessionOpBytes(o), 8u << 20);
    o.vector_chunks = 4;
    EXPECT_EQ(xrdhover::SessionOpBytes(o), 32u << 20);
}
