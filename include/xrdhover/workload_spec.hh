#ifndef XRDHOVER_WORKLOAD_SPEC_HH
#define XRDHOVER_WORKLOAD_SPEC_HH

#include "xrdhover/run_config.hh"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace xrdhover {

struct AuthSpec {
    std::string mode = "x509";
};

struct ReadPatternSpec {
    std::string read_size_input = "1MiB";
    uint32_t chunk_size = 1 << 20;
    std::string max_session_bytes_input = "1MiB";
    uint64_t max_session_bytes = 1 << 20;
    uint32_t max_inflight = 16;
};

struct TargetSpec {
    std::string name;
    std::string endpoint;
    std::string filelist;             // resolved path used for LoadFileList
    std::string filelist_input;       // original JSON string
    std::vector<std::string> files;
    std::string target_rate_input;    // "0" = uncapped
    uint64_t target_rate_bytes_per_s = 0;
    ReadPatternSpec read_pattern;
};

struct ClientTuningSpec {
    std::string session_timeout_input = "60s";
    double session_timeout_s = 60.0;
    int connection_window_s = 15;
    int connection_retry = 2;
    int request_timeout_s = 60;
};

// A non-empty prom_path turns ClassAd chirps on. There is no classads field.
struct MetricsSpec {
    std::string job_id;
    std::string interval_input = "30s";
    double interval_s = 30.0;
    std::string prom_path;
};

struct WorkloadSpec {
    int schema_version = 1;
    std::string run_id = "run";
    std::string duration_input = "30s";
    double duration_s = 30.0;
    uint64_t seed = 1;
    RateMode rate_mode = RateMode::Static;
    std::string rate_url;
    std::string ceiling_rate_input;
    uint64_t ceiling_rate_bytes_per_s = 0;
    AuthSpec auth;
    std::vector<TargetSpec> targets;
    ClientTuningSpec client_tuning;
    MetricsSpec metrics;
};

struct ValidationIssue {
    std::string field;
    std::string message;
};

struct ValidateResult {
    bool ok = false;
    std::vector<ValidationIssue> issues;
    WorkloadSpec resolved;
    std::string canonical_json;
    std::string workload_hash;
};

// Validate a workload JSON document. filelists resolve relative to workload_dir.
// Performs no XRootD I/O.
ValidateResult ValidateWorkloadJson(const nlohmann::json& j, const std::string& workload_dir);

// Read + parse + validate a workload file. Relative filelists resolve against the
// workload file's parent directory.
ValidateResult ValidateWorkloadFile(const std::string& path);

// Map one target into the existing engine RunConfig (used by workload-driven run).
RunConfig ToRunConfig(const WorkloadSpec& wl, const TargetSpec& target);

}  // namespace xrdhover

#endif  // XRDHOVER_WORKLOAD_SPEC_HH
