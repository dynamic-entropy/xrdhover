#include "xrdhover/read_backoff.hh"

#include <gtest/gtest.h>

#include <chrono>

using xrdhover::ReadBackoff;
using Clock = ReadBackoff::Clock;
using namespace std::chrono_literals;

namespace {

const Clock::time_point kStart = Clock::time_point{} + 1h;

void ExpectWait(const ReadBackoff& b, Clock::time_point now, std::chrono::seconds delay) {
    EXPECT_GE(b.RetryAt(), now + delay / 2.0);
    EXPECT_LE(b.RetryAt(), now + delay);
}

void FailTimes(ReadBackoff& b, uint32_t times, Clock::time_point at) {
    for (uint32_t i = 0; i < times; ++i) b.OnFail(at, at);
}

}  // namespace

TEST(ReadBackoff, AFewFailuresAreFree) {
    ReadBackoff b(kStart, 1);
    EXPECT_EQ(b.RetryAt(), Clock::time_point::min());
    FailTimes(b, ReadBackoff::kFreeFailures - 1, kStart);
    EXPECT_EQ(b.RetryAt(), Clock::time_point::min());
    b.OnRead(kStart);
    FailTimes(b, ReadBackoff::kFreeFailures - 1, kStart);
    EXPECT_EQ(b.RetryAt(), Clock::time_point::min());
}

TEST(ReadBackoff, DoublesToTheLimit) {
    ReadBackoff b(kStart, 1);
    auto now = kStart;
    FailTimes(b, ReadBackoff::kFreeFailures, now);
    for (const auto delay : {1s, 2s, 4s, 8s, 16s, 32s, 60s, 60s}) {
        ExpectWait(b, now, delay);
        now = b.RetryAt();
        b.OnFail(now, now);
    }
}

TEST(ReadBackoff, ABurstCountsOnce) {
    ReadBackoff b(kStart, 1);
    for (int i = 0; i < 100; ++i) b.OnFail(kStart, kStart + 1ms * i);
    ExpectWait(b, kStart + 1ms * (ReadBackoff::kFreeFailures - 1), 1s);
}

TEST(ReadBackoff, OneSessionAtATime) {
    ReadBackoff b(kStart, 1);
    b.OnStart();
    EXPECT_EQ(b.RetryAt(), Clock::time_point::min());
    FailTimes(b, ReadBackoff::kFreeFailures, kStart);
    const auto started = b.RetryAt();
    b.OnStart();
    EXPECT_EQ(b.RetryAt(), Clock::time_point::max());
    // A session from before the backoff does not release the next one.
    b.OnFail(kStart - 1s, started + 1s);
    EXPECT_EQ(b.RetryAt(), Clock::time_point::max());
    b.OnFail(started, started + 60s);
    ExpectWait(b, started + 60s, 2s);
}

TEST(ReadBackoff, AReadEndsIt) {
    ReadBackoff b(kStart, 1);
    FailTimes(b, ReadBackoff::kFreeFailures, kStart);
    b.OnStart();
    b.OnRead(kStart + 5s);
    EXPECT_EQ(b.RetryAt(), Clock::time_point::min());
    FailTimes(b, ReadBackoff::kFreeFailures, kStart + 6s);
    ExpectWait(b, kStart + 6s, 1s);
}

TEST(ReadBackoff, GivesUpTenMinutesAfterTheLastRead) {
    ReadBackoff b(kStart, 1);
    EXPECT_EQ(b.GiveUpAt(), Clock::time_point::max());
    b.OnFail(kStart + 1s, kStart + 1s);
    EXPECT_EQ(b.GiveUpAt(), kStart + 10min);
    b.OnRead(kStart + 5min);
    EXPECT_EQ(b.GiveUpAt(), Clock::time_point::max());
    b.OnFail(kStart + 6min, kStart + 6min);
    EXPECT_EQ(b.GiveUpAt(), kStart + 15min);
}
