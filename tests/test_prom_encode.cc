#include "xrdhover/metrics.hh"
#include "xrdhover/prom_encode.hh"

#include <gtest/gtest.h>

#include <sstream>
#include <string>
#include <vector>

using xrdhover::EncodePrometheusText;
using xrdhover::ErrorClass;
using xrdhover::MetricsRegistry;

TEST(PromEncode, ContainsCoreSeriesAndHistogramBuckets) {
    MetricsRegistry reg;
    reg.SetLabels("run-a", "host1", "default", "root://localhost/");
    reg.SetConfigGauges(10 * 1024 * 1024, 4);
    reg.ObserveRead(0.01, 1024, "srv-a:1094");
    reg.ObserveRead(0.01, 0, "srv-a:1094");
    reg.ObserveSessionOk(0.01, 0.02, 0.5, 1.0, "srv-a:1094");
    reg.ObserveSessionFail(ErrorClass::Timeout, "srv-a:1094");
    reg.SetInflight(1);
    reg.SampleProc();

    auto snap1 = reg.Snapshot(1.25);
    EXPECT_NEAR(snap1.achieved_rate_bytes, 1024.0 / 1.25, 1e-6);

    reg.ObserveRead(0.01, 1024, "srv-b:1094");
    reg.ObserveSessionOk(0.01, 0.02, 0.5, 1.0, "srv-b:1094");
    auto snap2 = reg.Snapshot(2.25);
    EXPECT_NEAR(snap2.wall_s, 2.25, 1e-9);
    EXPECT_NEAR(snap2.achieved_rate_bytes, 2048.0 / 2.25, 1e-6);

    const std::string text = EncodePrometheusText(snap2);
    EXPECT_NE(text.find("xrdhover_bytes_read_total{"), std::string::npos);
    EXPECT_NE(text.find("src_dst=\"run-a\""), std::string::npos);
    EXPECT_NE(text.find("job_id=\"host1\""), std::string::npos);
    EXPECT_NE(text.find("host=\""), std::string::npos);
    EXPECT_NE(text.find("xrdhover_sessions_total{"), std::string::npos);
    EXPECT_NE(text.find("result=\"ok\""), std::string::npos);
    EXPECT_NE(text.find("result=\"fail\""), std::string::npos);
    EXPECT_NE(text.find("# TYPE xrdhover_open_seconds histogram"), std::string::npos);
    EXPECT_NE(text.find("# TYPE xrdhover_ttfb_seconds histogram"), std::string::npos);
    EXPECT_NE(text.find("# TYPE xrdhover_read_op_seconds histogram"), std::string::npos);
    EXPECT_NE(text.find("le=\"+Inf\""), std::string::npos);
    EXPECT_EQ(text.find("le=\"0.001\""), std::string::npos);
    EXPECT_EQ(text.find("le=\"30\""), std::string::npos);
    EXPECT_NE(text.find("xrdhover_open_seconds_sum{"), std::string::npos);
    EXPECT_NE(text.find("xrdhover_open_seconds_count{"), std::string::npos);
    EXPECT_NE(text.find("xrdhover_ttfb_seconds_sum{"), std::string::npos);
    EXPECT_NE(text.find("xrdhover_ttfb_seconds_count{"), std::string::npos);
    EXPECT_NE(text.find("xrdhover_read_op_seconds_sum{"), std::string::npos);
    EXPECT_NE(text.find("xrdhover_read_op_seconds_count{"), std::string::npos);
    EXPECT_NE(text.find("class=\"timeout\""), std::string::npos);
    EXPECT_NE(text.find("xrdhover_target_rate_bytes{"), std::string::npos);
    EXPECT_NE(text.find("xrdhover_achieved_rate_bytes{"), std::string::npos);
    EXPECT_NE(text.find("xrdhover_push_time_seconds{"), std::string::npos);
    EXPECT_NE(text.find("xrdhover_inflight_reads{"), std::string::npos);
    EXPECT_NE(text.find("xrdhover_max_inflight{"), std::string::npos);
    EXPECT_EQ(text.find("xrdhover_site_sessions_total{"), std::string::npos);
    EXPECT_EQ(text.find("cms_site=\"unmapped\""), std::string::npos);
    EXPECT_EQ(text.find("xrdhover_read_ops_total"), std::string::npos);
    EXPECT_EQ(text.find("xrdhover_read_seconds"), std::string::npos);
    EXPECT_EQ(text.find("xrdhover_redirects_per_open"), std::string::npos);
    EXPECT_EQ(text.find("xrdhover_cpu_seconds_total"), std::string::npos);
    EXPECT_EQ(text.find("xrdhover_process_resident_memory_bytes"), std::string::npos);
    EXPECT_EQ(text.find("xrdhover_wall_seconds"), std::string::npos);
    EXPECT_EQ(text.find("xrdhover_site_bytes_total"), std::string::npos);
    auto bucket_lines = [](const std::string& body, const char* name) {
        size_t n = 0;
        const std::string needle = std::string(name) + "_bucket{";
        for (size_t pos = 0; (pos = body.find(needle, pos)) != std::string::npos; pos += 1) {
            ++n;
        }
        return n;
    };
    EXPECT_EQ(bucket_lines(text, "xrdhover_open_seconds"), 1u);
    EXPECT_EQ(bucket_lines(text, "xrdhover_ttfb_seconds"), 1u);
    EXPECT_EQ(bucket_lines(text, "xrdhover_read_op_seconds"), 1u);
}

TEST(PromEncode, DataServerStaysOffTheScrape) {
    MetricsRegistry reg;
    reg.SetLabels("T2_CH_CERN__T1_US_FNAL", "job-1", "link", "root://eoscms.cern.ch:1094/");
    reg.SetConfigGauges(12'500'000, 16);
    reg.ObserveRead(0.01, 1000, "st-001.cern.ch:1095", "T2_CH_CERN");
    reg.ObserveSessionOk(0.01, 0.02, 0.1, 1.0, "st-001.cern.ch:1095", "T2_CH_CERN");
    reg.ObserveRead(0.01, 3000, "st-002.cern.ch:1095", "T2_CH_CERN");
    reg.ObserveSessionOk(0.01, 0.02, 0.1, 1.0, "st-002.cern.ch:1095", "T2_CH_CERN");
    reg.ObserveSessionFail(ErrorClass::Timeout, "st-003.cern.ch:1095");

    const auto snap = reg.Snapshot(2.0);
    EXPECT_EQ(snap.bytes_read_total, 4000u);
    EXPECT_EQ(snap.by_data_server.size(), 3u);
    EXPECT_EQ(snap.by_cms_site.at("T2_CH_CERN").bytes_read, 4000u);

    const std::string text = EncodePrometheusText(snap);
    EXPECT_EQ(text.find("xrdhover_server_"), std::string::npos);
    EXPECT_EQ(text.find("data_server="), std::string::npos);
    EXPECT_EQ(text.find("xrdhover_site_bytes_total"), std::string::npos);
    EXPECT_EQ(text.find("xrdhover_site_achieved_rate_bytes{"), std::string::npos);
    EXPECT_EQ(text.find("xrdhover_site_sessions_total{"), std::string::npos);
    EXPECT_EQ(text.find("cms_site=\"T2_CH_CERN\""), std::string::npos);
    EXPECT_EQ(text.find("cms_site=\"unmapped\""), std::string::npos);
    EXPECT_EQ(text.find("xrdhover_bytes_read_total{"), text.rfind("xrdhover_bytes_read_total{"));
}

TEST(PromEncode, HostLabel) {
    MetricsRegistry reg;
    reg.SetLabels("run-a", "job-1", "default", "root://localhost/");
    reg.SetHost("wn42.fnal.gov");
    const std::string text = EncodePrometheusText(reg.Snapshot(1.0));
    EXPECT_NE(text.find("host=\"wn42.fnal.gov\""), std::string::npos);
    EXPECT_NE(text.find("xrdhover_achieved_rate_bytes{"), std::string::npos);
}

TEST(PromEncode, SourceDestFromRunId) {
    MetricsRegistry reg;
    reg.SetLabels("T2_CH_CERN__T1_DE_KIT", "T2_CH_CERN__T1_DE_KIT", "T2_CH_CERN__T1_DE_KIT",
                  "root://eoscms.cern.ch:1094/");
    const std::string text = EncodePrometheusText(reg.Snapshot(1.0));
    EXPECT_NE(text.find("source=\"T2_CH_CERN\""), std::string::npos);
    EXPECT_NE(text.find("dest=\"T1_DE_KIT\""), std::string::npos);
}

TEST(PromEncode, AllMetricNamesUseXrdhoverPrefix) {
    MetricsRegistry reg;
    reg.SetLabels("run-a", "host1", "default", "root://localhost/");
    reg.SetConfigGauges(10 * 1024 * 1024, 4);
    reg.ObserveRead(0.01, 1024, "srv-a:1094", "T2_UK_SGrid");
    reg.ObserveRead(0.01, 0, "srv-a:1094", "T2_UK_SGrid");
    reg.ObserveSessionOk(0.01, 0.02, 0.5, 1.0, "srv-a:1094", "T2_UK_SGrid");
    reg.ObserveSessionFail(ErrorClass::Timeout, "srv-a:1094", "T2_UK_SGrid");
    reg.ObserveSoftFault("connection");
    reg.SetInflight(1);
    reg.SampleProc();

    const std::string text = EncodePrometheusText(reg.Snapshot(1.25));
    EXPECT_EQ(text.find("cms_site=\"T2_UK_SGrid\""), std::string::npos);
    EXPECT_EQ(text.find("xrdhover_site_"), std::string::npos);
    std::istringstream in(text);
    std::string line;
    std::vector<std::string> names;
    while (std::getline(in, line)) {
        constexpr char kHelp[] = "# HELP ";
        if (line.compare(0, sizeof(kHelp) - 1, kHelp) != 0) continue;
        const std::string rest = line.substr(sizeof(kHelp) - 1);
        const auto space = rest.find(' ');
        ASSERT_NE(space, std::string::npos) << line;
        names.push_back(rest.substr(0, space));
    }
    ASSERT_FALSE(names.empty());
    for (const auto& name : names) {
        EXPECT_EQ(name.compare(0, 9, "xrdhover_"), 0) << name;
        EXPECT_NE(name.compare(0, 8, "process_"), 0) << name;
        EXPECT_NE(name.compare(0, 3, "go_"), 0) << name;
    }
}
