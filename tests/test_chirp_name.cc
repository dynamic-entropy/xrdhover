#include "xrdhover/chirp_sink.hh"

#include <gtest/gtest.h>

TEST(PromFileName, JobIdAlreadyCarriesTheLink) {
    const std::string run = "T2_CH_CERN__T1_US_FNAL";
    const std::string job = run + "__9";
    EXPECT_EQ(xrdhover::PromFileName(run, job), "xrdhover_T2_CH_CERN__T1_US_FNAL__9.prom");
    EXPECT_EQ(xrdhover::LegacyPromFileName(run, job),
              "xrdhover_T2_CH_CERN__T1_US_FNAL_T2_CH_CERN__T1_US_FNAL__9.prom");
}

TEST(PromFileName, BareJobIdKeepsTheLink) {
    EXPECT_EQ(xrdhover::PromFileName("T2_CH_CERN__T1_US_FNAL", "slot1"),
              "xrdhover_T2_CH_CERN__T1_US_FNAL_slot1.prom");
    EXPECT_TRUE(xrdhover::LegacyPromFileName("T2_CH_CERN__T1_US_FNAL", "slot1").empty());
}

TEST(PromFileName, JobIdEqualToRunIdIsNotDoubled) {
    EXPECT_EQ(xrdhover::PromFileName("T2_CH_CERN__T1_US_FNAL", "T2_CH_CERN__T1_US_FNAL"),
              "xrdhover_T2_CH_CERN__T1_US_FNAL.prom");
}
