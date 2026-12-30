#include "xrdhover/open_backoff.hh"

#include <gtest/gtest.h>

using xrdhover::OpenBackoff;
using std::chrono::milliseconds;

namespace {
const OpenBackoff::Clock::time_point kT0{std::chrono::hours(1)};
}

TEST(OpenBackoff, StartsOpen) {
    OpenBackoff b;
    EXPECT_LE(b.NotBefore(), kT0);
}

TEST(OpenBackoff, DoublesToTheCap) {
    OpenBackoff b;
    auto now = kT0;
    milliseconds want = OpenBackoff::kFirst;
    for (int i = 0; i < 15; ++i) {
        b.OnNoData(now);
        EXPECT_EQ(b.NotBefore() - now, want);
        now = b.NotBefore();
        want = std::min(want * 2, milliseconds(OpenBackoff::kMax));
    }
    EXPECT_EQ(want, milliseconds(OpenBackoff::kMax));
}

TEST(OpenBackoff, FailuresInsideTheDelayCountOnce) {
    OpenBackoff b;
    b.OnNoData(kT0);
    const auto first = b.NotBefore();
    for (int i = 0; i < 16; ++i) b.OnNoData(kT0 + milliseconds(i));
    EXPECT_EQ(b.NotBefore(), first);
}

TEST(OpenBackoff, DataClearsTheDelay) {
    OpenBackoff b;
    b.OnNoData(kT0);
    b.OnNoData(b.NotBefore());
    b.OnData();
    EXPECT_LE(b.NotBefore(), kT0);
    b.OnNoData(kT0);
    EXPECT_EQ(b.NotBefore() - kT0, milliseconds(OpenBackoff::kFirst));
}
