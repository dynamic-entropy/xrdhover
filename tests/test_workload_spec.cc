#include "xrdhover/workload_spec.hh"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>

using xrdhover::ToRunConfig;
using xrdhover::ValidateWorkloadFile;
using xrdhover::ValidateWorkloadJson;
using xrdhover::ValidateResult;
namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

fs::path FixtureDir() {
    // tests/fixtures/workloads relative to repo root or build cwd.
    const fs::path candidates[] = {
        fs::path("tests/fixtures/workloads"),
        fs::path("../tests/fixtures/workloads"),
        fs::path("../../tests/fixtures/workloads"),
    };
    for (const auto& p : candidates) {
        if (fs::exists(p / "valid_minimal.json")) return fs::absolute(p);
    }
    return fs::absolute("tests/fixtures/workloads");
}

bool HasField(const ValidateResult& r, const std::string& field) {
    for (const auto& i : r.issues) {
        if (i.field == field) return true;
    }
    return false;
}

}  // namespace

TEST(WorkloadSpec, ValidMinimalStableHash) {
    const auto path = FixtureDir() / "valid_minimal.json";
    ASSERT_TRUE(fs::exists(path)) << path;
    const auto a = ValidateWorkloadFile(path.string());
    const auto b = ValidateWorkloadFile(path.string());
    ASSERT_TRUE(a.ok) << (a.issues.empty() ? "" : a.issues.front().message);
    ASSERT_TRUE(b.ok);
    EXPECT_EQ(a.workload_hash, b.workload_hash);
    EXPECT_EQ(a.canonical_json, b.canonical_json);
    EXPECT_EQ(a.resolved.schema_version, 1);
    EXPECT_EQ(a.resolved.run_id, "fixture-valid");
    EXPECT_EQ(a.resolved.seed, 42u);
    ASSERT_EQ(a.resolved.targets.size(), 1u);
    EXPECT_EQ(a.resolved.targets[0].files.size(), 1u);
    EXPECT_EQ(a.resolved.targets[0].target_rate_bytes_per_s, 10000000u);
}

TEST(WorkloadSpec, RelativeFilelistIgnoresCwd) {
    const auto fixture = FixtureDir();
    const auto path = fixture / "valid_minimal.json";
    const fs::path tmp = fs::temp_directory_path() / ("xrdhover_wl_" + std::to_string(::getpid()));
    fs::create_directories(tmp);
    const auto cwd = fs::current_path();
    fs::current_path(tmp);
    const auto r = ValidateWorkloadFile(path.string());
    fs::current_path(cwd);
    fs::remove_all(tmp);
    ASSERT_TRUE(r.ok) << (r.issues.empty() ? "" : r.issues.front().field + ": " +
                                                     r.issues.front().message);
}

TEST(WorkloadSpec, BadSchemaVersion) {
    const auto r = ValidateWorkloadFile((FixtureDir() / "bad_schema_version.json").string());
    EXPECT_FALSE(r.ok);
    EXPECT_TRUE(HasField(r, "schema_version"));
}

TEST(WorkloadSpec, UnknownField) {
    const auto r = ValidateWorkloadFile((FixtureDir() / "bad_unknown_field.json").string());
    EXPECT_FALSE(r.ok);
    EXPECT_TRUE(HasField(r, "unexpected"));
}

TEST(WorkloadSpec, DuplicateTargetName) {
    const auto r = ValidateWorkloadFile((FixtureDir() / "bad_duplicate_target.json").string());
    EXPECT_FALSE(r.ok);
    EXPECT_TRUE(HasField(r, "targets[1].name"));
}

TEST(WorkloadSpec, BadEndpointScheme) {
    const auto r = ValidateWorkloadFile((FixtureDir() / "bad_endpoint.json").string());
    EXPECT_FALSE(r.ok);
    EXPECT_TRUE(HasField(r, "targets[0].endpoint"));
}

TEST(WorkloadSpec, UnsupportedAuthMode) {
    const auto r = ValidateWorkloadFile((FixtureDir() / "bad_auth_mode.json").string());
    EXPECT_FALSE(r.ok);
    EXPECT_TRUE(HasField(r, "auth.mode"));
}

TEST(WorkloadSpec, BadRateString) {
    const auto r = ValidateWorkloadFile((FixtureDir() / "bad_rate.json").string());
    EXPECT_FALSE(r.ok);
    EXPECT_TRUE(HasField(r, "targets[0].target_rate"));
}

TEST(WorkloadSpec, ValidUncapped) {
    const auto r = ValidateWorkloadFile((FixtureDir() / "valid_uncapped.json").string());
    ASSERT_TRUE(r.ok) << (r.issues.empty() ? "" : r.issues.front().field + ": " +
                                                     r.issues.front().message);
    ASSERT_EQ(r.resolved.targets.size(), 1u);
    EXPECT_EQ(r.resolved.targets[0].target_rate_bytes_per_s, 0u);
    EXPECT_EQ(r.resolved.targets[0].read_pattern.max_session_bytes, 16ull << 20);
    const auto cfg = ToRunConfig(r.resolved, r.resolved.targets[0]);
    EXPECT_EQ(cfg.target_rate_bytes_per_s, 0u);
    EXPECT_EQ(cfg.max_bytes, 16ull << 20);
    EXPECT_FALSE(cfg.chirp_classads);
}

TEST(WorkloadSpec, UncappedRateTokens) {
    for (const char* rate : {"", "0", "0Mbps", "uncapped", "Uncapped"}) {
        json j = json::parse(R"({
          "schema_version": 1,
          "run_id": "x",
          "duration": "30s",
          "auth": {"mode": "x509"},
          "targets": [{
            "name": "t0",
            "endpoint": "root://localhost:10945/",
            "filelist": "files.txt",
            "target_rate": "PLACEHOLDER",
            "read_pattern": {"read_size": "1MiB", "max_session_bytes": "8MiB", "max_inflight": 4}
          }]
        })");
        j["targets"][0]["target_rate"] = rate;
        const auto r = ValidateWorkloadJson(j, FixtureDir().string());
        ASSERT_TRUE(r.ok) << rate << ": "
                          << (r.issues.empty() ? "" : r.issues.front().message);
        EXPECT_EQ(r.resolved.targets[0].target_rate_bytes_per_s, 0u) << rate;
    }
}

TEST(WorkloadSpec, RejectsZeroAndAutoMaxSessionBytes) {
    for (const char* cap : {"0", "auto"}) {
        json j = json::parse(R"({
          "schema_version": 1,
          "run_id": "x",
          "duration": "30s",
          "auth": {"mode": "x509"},
          "targets": [{
            "name": "t0",
            "endpoint": "root://localhost:10945/",
            "filelist": "files.txt",
            "target_rate": "80Mbps",
            "read_pattern": {"read_size": "1MiB", "max_session_bytes": "PLACEHOLDER", "max_inflight": 4}
          }]
        })");
        j["targets"][0]["read_pattern"]["max_session_bytes"] = cap;
        const auto r = ValidateWorkloadJson(j, FixtureDir().string());
        EXPECT_FALSE(r.ok) << cap;
        EXPECT_TRUE(HasField(r, "targets[0].read_pattern.max_session_bytes")) << cap;
    }
}

TEST(WorkloadSpec, UncappedRejectsAutoMaxBytes) {
    const auto r = ValidateWorkloadFile((FixtureDir() / "bad_uncapped_auto.json").string());
    EXPECT_FALSE(r.ok);
    EXPECT_TRUE(HasField(r, "targets[0].read_pattern.max_session_bytes"));
}

TEST(WorkloadSpec, RejectsOldFieldNames) {
    json j = json::parse(R"({
      "schema_version": 1,
      "run_id": "x",
      "duration": "30s",
      "auth": {"mode": "x509"},
      "sinks": {"site_map": "map.json", "chirp": {"classads": true}},
      "targets": [{
        "name": "t0",
        "endpoint": "root://localhost:10945/",
        "filelist": "files.txt",
        "target_rate": "80Mbps",
        "max_inflight": 4,
        "pattern": {"type": "sequential", "max_bytes": "auto"}
      }]
    })");
    const auto r = ValidateWorkloadJson(j, FixtureDir().string());
    EXPECT_FALSE(r.ok);
    EXPECT_TRUE(HasField(r, "sinks"));
    EXPECT_TRUE(HasField(r, "targets[0].pattern"));
    EXPECT_TRUE(HasField(r, "targets[0].max_inflight"));
}

TEST(WorkloadSpec, MissingFilelist) {
    const auto r = ValidateWorkloadFile((FixtureDir() / "bad_missing_filelist.json").string());
    EXPECT_FALSE(r.ok);
    EXPECT_TRUE(HasField(r, "targets[0].filelist"));
}

TEST(WorkloadSpec, JsonParseErrorReportsPath) {
    const fs::path tmp = fs::temp_directory_path() / ("xrdhover_badjson_" + std::to_string(::getpid()));
    {
        std::ofstream out(tmp);
        out << "{ not json";
    }
    const auto r = ValidateWorkloadFile(tmp.string());
    fs::remove(tmp);
    EXPECT_FALSE(r.ok);
    ASSERT_FALSE(r.issues.empty());
    EXPECT_EQ(r.issues.front().field, tmp.string());
    EXPECT_NE(r.issues.front().message.find("JSON parse error"), std::string::npos);
}

TEST(WorkloadSpec, MaxInflightOutOfRange) {
    json j = json::parse(R"({
      "schema_version": 1,
      "run_id": "x",
      "duration": "30s",
      "auth": {"mode": "x509"},
      "targets": [{
        "name": "t0",
        "endpoint": "root://localhost:10945/",
        "filelist": "files.txt",
        "read_pattern": {"read_size": "1MiB", "max_session_bytes": "1MiB", "max_inflight": 0}
      }]
    })");
    const auto r = ValidateWorkloadJson(j, FixtureDir().string());
    EXPECT_FALSE(r.ok);
    EXPECT_TRUE(HasField(r, "targets[0].read_pattern.max_inflight"));
}

TEST(WorkloadSpec, RejectsUnknownFileFractionKey) {
    json j = json::parse(R"({
      "schema_version": 1,
      "run_id": "x",
      "duration": "30s",
      "auth": {"mode": "x509"},
      "targets": [{
        "name": "t0",
        "endpoint": "root://localhost:10945/",
        "filelist": "files.txt",
        "target_rate": "80Mbps",
        "read_pattern": {"read_size": "1MiB", "max_session_bytes": "1MiB", "file_fraction": 0.5}
      }]
    })");
    const auto r = ValidateWorkloadJson(j, FixtureDir().string());
    EXPECT_FALSE(r.ok);
    EXPECT_TRUE(HasField(r, "targets[0].read_pattern.file_fraction"));
}

TEST(WorkloadSpec, ToRunConfigMapsFields) {
    const auto path = FixtureDir() / "valid_minimal.json";
    const auto r = ValidateWorkloadFile(path.string());
    ASSERT_TRUE(r.ok);
    const auto cfg = ToRunConfig(r.resolved, r.resolved.targets[0]);
    EXPECT_EQ(cfg.run_id, "fixture-valid");
    EXPECT_EQ(cfg.target, "t0");
    EXPECT_EQ(cfg.endpoint, "root://localhost:10945/");
    EXPECT_EQ(cfg.max_inflight, 4u);
    EXPECT_EQ(cfg.target_rate_bytes_per_s, 10000000u);
    EXPECT_EQ(cfg.seed, 42u);
    EXPECT_EQ(cfg.max_bytes, 1ull << 20);
    EXPECT_EQ(cfg.pattern, xrdhover::PatternType::Random);
    EXPECT_FALSE(cfg.files.empty());
    EXPECT_FALSE(cfg.filelist_path.empty());
    EXPECT_DOUBLE_EQ(cfg.session_timeout_s, r.resolved.client_tuning.session_timeout_s);
    EXPECT_EQ(cfg.connection_window_s, r.resolved.client_tuning.connection_window_s);
    EXPECT_EQ(cfg.connection_retry, r.resolved.client_tuning.connection_retry);
    EXPECT_EQ(cfg.request_timeout_s, r.resolved.client_tuning.request_timeout_s);
    EXPECT_FALSE(cfg.write_results);
    EXPECT_TRUE(cfg.site_map_path.empty());
    EXPECT_DOUBLE_EQ(cfg.snapshot_interval_s, 30.0);
    EXPECT_EQ(cfg.job_id, "job-1");
    EXPECT_TRUE(cfg.chirp_classads);
    EXPECT_EQ(cfg.chirp_prom_path, "/tmp/prom");
}

TEST(WorkloadSpec, OmittedRateModeIsStatic) {
    const auto path = FixtureDir() / "valid_minimal.json";
    const auto r = ValidateWorkloadFile(path.string());
    ASSERT_TRUE(r.ok) << (r.issues.empty() ? "" : r.issues.front().message);
    EXPECT_EQ(r.resolved.rate_mode, xrdhover::RateMode::Static);
    EXPECT_TRUE(r.resolved.rate_url.empty());
    EXPECT_EQ(r.resolved.ceiling_rate_bytes_per_s, 0u);
    EXPECT_EQ(r.canonical_json.find("rate_mode"), std::string::npos);
    EXPECT_EQ(r.canonical_json.find("rate_url"), std::string::npos);
    EXPECT_EQ(r.canonical_json.find("ceiling_rate"), std::string::npos);
    const auto cfg = ToRunConfig(r.resolved, r.resolved.targets[0]);
    EXPECT_EQ(cfg.rate_mode, xrdhover::RateMode::Static);
}

TEST(WorkloadSpec, DynamicRequiresUrlAndCeiling) {
    std::ifstream in(FixtureDir() / "valid_minimal.json");
    json j;
    in >> j;
    j["rate_mode"] = "dynamic";
    const auto missing = ValidateWorkloadJson(j, FixtureDir().string());
    EXPECT_FALSE(missing.ok);
    EXPECT_TRUE(HasField(missing, "rate_url"));
    EXPECT_TRUE(HasField(missing, "ceiling_rate"));

    j["rate_url"] = "https://rchauhanservicex.cern.ch:8443/rate/cell.json";
    j["ceiling_rate"] = "1Gbps";
    const auto ok = ValidateWorkloadJson(j, FixtureDir().string());
    ASSERT_TRUE(ok.ok) << (ok.issues.empty() ? "" : ok.issues.front().message);
    EXPECT_EQ(ok.resolved.rate_mode, xrdhover::RateMode::Dynamic);
    EXPECT_EQ(ok.resolved.ceiling_rate_bytes_per_s, 125000000u);
    EXPECT_EQ(ok.resolved.targets[0].target_rate_bytes_per_s, 10000000u);
    const auto cfg = ToRunConfig(ok.resolved, ok.resolved.targets[0]);
    EXPECT_EQ(cfg.rate_mode, xrdhover::RateMode::Dynamic);
    EXPECT_EQ(cfg.rate_url, j["rate_url"]);
    EXPECT_EQ(cfg.ceiling_rate_bytes_per_s, 125000000u);
    EXPECT_EQ(cfg.target_rate_bytes_per_s, 10000000u);
}

TEST(WorkloadSpec, StaticRejectsDynamicKeys) {
    std::ifstream in(FixtureDir() / "valid_minimal.json");
    json j;
    in >> j;
    j["rate_url"] = "https://rchauhanservicex.cern.ch:8443/rate/cell.json";
    const auto r = ValidateWorkloadJson(j, FixtureDir().string());
    EXPECT_FALSE(r.ok);
    EXPECT_TRUE(HasField(r, "rate_url"));
}

TEST(WorkloadSpec, DynamicRejectsZeroFallback) {
    std::ifstream in(FixtureDir() / "valid_uncapped.json");
    json j;
    in >> j;
    j["rate_mode"] = "dynamic";
    j["rate_url"] = "https://rchauhanservicex.cern.ch:8443/rate/cell.json";
    j["ceiling_rate"] = "1Gbps";
    const auto r = ValidateWorkloadJson(j, FixtureDir().string());
    EXPECT_FALSE(r.ok);
    EXPECT_TRUE(HasField(r, "targets[0].target_rate"));
}

struct InvalidCase {
    const char* name;
    const char* file;
    const char* field;
};

class WorkloadInvalidFixture : public ::testing::TestWithParam<InvalidCase> {};

TEST_P(WorkloadInvalidFixture, RejectsWithField) {
    const auto p = GetParam();
    const auto r = ValidateWorkloadFile((FixtureDir() / p.file).string());
    EXPECT_FALSE(r.ok) << p.name;
    EXPECT_TRUE(HasField(r, p.field)) << p.name;
}

INSTANTIATE_TEST_SUITE_P(
    Table, WorkloadInvalidFixture,
    ::testing::Values(InvalidCase{"schema", "bad_schema_version.json", "schema_version"},
                      InvalidCase{"unknown", "bad_unknown_field.json", "unexpected"},
                      InvalidCase{"dup", "bad_duplicate_target.json", "targets[1].name"},
                      InvalidCase{"endpoint", "bad_endpoint.json", "targets[0].endpoint"},
                      InvalidCase{"auth", "bad_auth_mode.json", "auth.mode"},
                      InvalidCase{"rate", "bad_rate.json", "targets[0].target_rate"},
                      InvalidCase{"uncapped_auto", "bad_uncapped_auto.json",
                                  "targets[0].read_pattern.max_session_bytes"},
                      InvalidCase{"filelist", "bad_missing_filelist.json", "targets[0].filelist"}),
    [](const ::testing::TestParamInfo<InvalidCase>& info) {
        return std::string(info.param.name);
    });
