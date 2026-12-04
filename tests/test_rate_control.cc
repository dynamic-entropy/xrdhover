#include "xrdhover/rate_control.hh"
#include "xrdhover/rate_fetch.hh"

#include <gtest/gtest.h>

using clock_s = std::chrono::steady_clock;
using sys = std::chrono::system_clock;

namespace {

xrdhover::RateHold HoldAt(uint64_t rate, bool fresh, clock_s::time_point now) {
    xrdhover::RateHold hold;
    hold.applied_bytes_per_s = rate;
    if (fresh) hold.last_fresh = now - std::chrono::seconds(1);
    return hold;
}

}  // namespace

TEST(RateControl, ParsesAFreshDocument) {
    const auto parsed = xrdhover::ParseRateDocument(
        R"({"rate":"1Gbps","updated":"2026-12-04T10:00:00Z"})");
    ASSERT_TRUE(parsed.has_value());
    EXPECT_EQ(parsed->rate_bytes_per_s, 125000000u);
    const auto expected = sys::from_time_t(1796378400);  // 2026-12-04T10:00:00Z
    EXPECT_EQ(parsed->updated, expected);
}

TEST(RateControl, FreshnessAllowsSixtySecondsOfSkew) {
    const auto now = sys::from_time_t(1796378400);
    EXPECT_TRUE(xrdhover::DocumentIsFresh(now, now));
    EXPECT_TRUE(xrdhover::DocumentIsFresh(now - std::chrono::seconds(60), now));
    EXPECT_TRUE(xrdhover::DocumentIsFresh(now + std::chrono::seconds(60), now));
    EXPECT_FALSE(xrdhover::DocumentIsFresh(now - std::chrono::seconds(61), now));
    EXPECT_FALSE(xrdhover::DocumentIsFresh(now + std::chrono::seconds(61), now));
}

TEST(RateControl, RejectsABadDocument) {
    EXPECT_FALSE(xrdhover::ParseRateDocument("[]").has_value());
    EXPECT_FALSE(xrdhover::ParseRateDocument(R"({"rate":"nope","updated":"2026-12-04T10:00:00Z"})").has_value());
    EXPECT_FALSE(xrdhover::ParseRateDocument(R"({"rate":"1Gbps","updated":"Thursday"})").has_value());
}

TEST(RateControl, FreshPollReplacesTheHold) {
    const auto now = clock_s::now();
    const auto hold = HoldAt(10'000'000, true, now);
    const auto up = xrdhover::DecideRate(hold, 10'000'000, 1'048'576, true, 125'000'000, now);
    EXPECT_TRUE(up.fresh);
    EXPECT_TRUE(up.changed);
    EXPECT_FALSE(up.drop_bank);
    EXPECT_EQ(up.applied_bytes_per_s, 125'000'000u);

    const auto down = xrdhover::DecideRate(HoldAt(125'000'000, true, now), 10'000'000, 1'048'576,
                                            true, 10'000'000, now);
    EXPECT_TRUE(down.drop_bank);
    EXPECT_EQ(down.applied_bytes_per_s, 10'000'000u);
}

TEST(RateControl, FailedPollKeepsTheRateInsideTheGrace) {
    const auto now = clock_s::now();
    const auto kept = xrdhover::DecideRate(HoldAt(125'000'000, true, now), 10'000'000, 1'048'576,
                                            false, 0, now);
    EXPECT_FALSE(kept.changed);
    EXPECT_EQ(kept.applied_bytes_per_s, 125'000'000u);
}

TEST(RateControl, GraceExpiryReturnsToTheFallback) {
    const auto now = clock_s::now();
    xrdhover::RateHold hold;
    hold.applied_bytes_per_s = 125'000'000;
    hold.last_fresh = now - std::chrono::seconds(61);
    const auto back = xrdhover::DecideRate(hold, 10'000'000, 1'048'576, false, 0, now);
    EXPECT_TRUE(back.drop_bank);
    EXPECT_EQ(back.applied_bytes_per_s, 10'000'000u);
}

TEST(RateControl, NoFreshDocumentYetStaysOnTheFallback) {
    const auto now = clock_s::now();
    xrdhover::RateHold hold;
    hold.applied_bytes_per_s = 10'000'000;
    const auto stayed = xrdhover::DecideRate(hold, 10'000'000, 1'048'576, false, 0, now);
    EXPECT_FALSE(stayed.changed);
    EXPECT_EQ(stayed.applied_bytes_per_s, 10'000'000u);
}

TEST(RateControl, TooSmallRateIsNotFresh) {
    const auto now = clock_s::now();
    // 20 seconds of 1000 bytes/s is 20000, below a 1 MiB read.
    const auto rejected = xrdhover::DecideRate(HoldAt(10'000'000, true, now), 10'000'000,
                                                1'048'576, true, 1000, now);
    EXPECT_FALSE(rejected.fresh);
    EXPECT_EQ(rejected.applied_bytes_per_s, 10'000'000u);
}

TEST(RateControl, ClampStopsAtTheCeiling) {
    EXPECT_EQ(xrdhover::ClampRate(200'000'000, 125'000'000), 125'000'000u);
    EXPECT_EQ(xrdhover::ClampRate(50'000'000, 125'000'000), 50'000'000u);
}

TEST(RateFetch, ClosedPortIsAFailedGet) {
    const auto body = xrdhover::FetchRateBody("https://127.0.0.1:1/rate/cell.json");
    EXPECT_FALSE(body.has_value());
}
