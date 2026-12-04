#include "xrdhover/workload_spec.hh"

#include "xrdhover/units.hh"

#include <openssl/evp.h>

#include <filesystem>
#include <fstream>
#include <set>
#include <stdexcept>

namespace xrdhover {
namespace {

namespace fs = std::filesystem;
using json = nlohmann::json;

void AddIssue(ValidateResult& r, std::string field, std::string message) {
    r.issues.push_back(ValidationIssue{std::move(field), std::move(message)});
}

bool IsObject(const json& j) { return j.is_object(); }

void RejectUnknown(ValidateResult& r, const json& obj, const std::set<std::string>& allowed,
                   const std::string& path) {
    if (!obj.is_object()) return;
    for (auto it = obj.begin(); it != obj.end(); ++it) {
        if (!allowed.count(it.key())) {
            AddIssue(r, path.empty() ? it.key() : path + "." + it.key(), "unknown field");
        }
    }
}

bool RequireString(ValidateResult& r, const json& parent, const char* key, const std::string& path,
                   std::string& out) {
    if (!parent.contains(key)) {
        AddIssue(r, path, "required field missing");
        return false;
    }
    if (!parent[key].is_string()) {
        AddIssue(r, path, "must be a string");
        return false;
    }
    out = parent[key].get<std::string>();
    return true;
}

bool OptionalString(ValidateResult& r, const json& parent, const char* key, const std::string& path,
                    std::string& out) {
    if (!parent.contains(key)) return true;
    if (!parent[key].is_string()) {
        AddIssue(r, path, "must be a string");
        return false;
    }
    out = parent[key].get<std::string>();
    return true;
}

bool OptionalUint(ValidateResult& r, const json& parent, const char* key, const std::string& path,
                  uint64_t& out) {
    if (!parent.contains(key)) return true;
    if (!parent[key].is_number_integer() || parent[key].get<json::number_integer_t>() < 0) {
        AddIssue(r, path, "must be a non-negative integer");
        return false;
    }
    out = parent[key].get<uint64_t>();
    return true;
}

bool OptionalInt(ValidateResult& r, const json& parent, const char* key, const std::string& path,
                 int& out, int min_v, int max_v) {
    if (!parent.contains(key)) return true;
    if (!parent[key].is_number_integer()) {
        AddIssue(r, path, "must be an integer");
        return false;
    }
    const auto v = parent[key].get<json::number_integer_t>();
    if (v < min_v || v > max_v) {
        AddIssue(r, path, "out of range");
        return false;
    }
    out = static_cast<int>(v);
    return true;
}


std::string ParentDir(const std::string& path) {
    fs::path p(path);
    auto parent = p.parent_path();
    if (parent.empty()) return ".";
    return parent.string();
}

std::string ResolveRelative(const std::string& base_dir, const std::string& rel) {
    fs::path p(rel);
    if (p.is_absolute()) return p.lexically_normal().string();
    return (fs::path(base_dir) / p).lexically_normal().string();
}

std::string Sha256Hex(const std::string& data) {
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int digest_len = 0;
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    if (!ctx) throw std::runtime_error("EVP_MD_CTX_new failed");
    if (EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr) != 1 ||
        EVP_DigestUpdate(ctx, data.data(), data.size()) != 1 ||
        EVP_DigestFinal_ex(ctx, digest, &digest_len) != 1) {
        EVP_MD_CTX_free(ctx);
        throw std::runtime_error("SHA-256 digest failed");
    }
    EVP_MD_CTX_free(ctx);

    static const char* hex = "0123456789abcdef";
    std::string out;
    out.resize(digest_len * 2);
    for (unsigned int i = 0; i < digest_len; ++i) {
        out[2 * i] = hex[(digest[i] >> 4) & 0xf];
        out[2 * i + 1] = hex[digest[i] & 0xf];
    }
    return out;
}

json ReadPatternToJson(const ReadPatternSpec& p) {
    json j = json::object();
    j["max_inflight"] = p.max_inflight;
    j["max_session_bytes"] = p.max_session_bytes_input;
    j["max_session_bytes_resolved"] = p.max_session_bytes;
    j["read_size"] = p.read_size_input;
    j["read_size_bytes"] = p.chunk_size;
    return j;
}

json TargetToJson(const TargetSpec& t) {
    // Use the original filelist string (not the resolved absolute path) so the
    // workload hash is stable across hosts and working directories.
    json j = json::object();
    j["endpoint"] = t.endpoint;
    j["file_count"] = t.files.size();
    j["filelist"] = t.filelist_input;
    j["files"] = t.files;
    j["name"] = t.name;
    j["read_pattern"] = ReadPatternToJson(t.read_pattern);
    j["target_rate"] = t.target_rate_input;
    j["target_rate_bytes_per_s"] = t.target_rate_bytes_per_s;
    return j;
}

json WorkloadToCanonicalJson(const WorkloadSpec& wl) {
    json targets = json::array();
    for (const auto& t : wl.targets) targets.push_back(TargetToJson(t));

    json metrics = json::object();
    metrics["interval"] = wl.metrics.interval_input;
    metrics["interval_s"] = wl.metrics.interval_s;
    metrics["job_id"] = wl.metrics.job_id;
    metrics["prom_path"] = wl.metrics.prom_path;

    json tuning = json::object();
    tuning["connection_retry"] = wl.client_tuning.connection_retry;
    tuning["connection_window"] = wl.client_tuning.connection_window_s;
    tuning["request_timeout"] = wl.client_tuning.request_timeout_s;
    tuning["session_timeout"] = wl.client_tuning.session_timeout_input;
    tuning["session_timeout_s"] = wl.client_tuning.session_timeout_s;

    json auth = json::object();
    auth["mode"] = wl.auth.mode;

    json j = json::object();
    j["auth"] = auth;
    j["client_tuning"] = tuning;
    j["duration"] = wl.duration_input;
    j["duration_s"] = wl.duration_s;
    j["run_id"] = wl.run_id;
    j["metrics"] = metrics;
    j["schema_version"] = wl.schema_version;
    j["seed"] = wl.seed;
    if (wl.rate_mode == RateMode::Dynamic) {
        j["ceiling_rate"] = wl.ceiling_rate_input;
        j["rate_mode"] = "dynamic";
        j["rate_url"] = wl.rate_url;
    }
    j["targets"] = targets;
    return j;
}

}  // namespace

ValidateResult ValidateWorkloadJson(const json& root, const std::string& workload_dir) {
    ValidateResult r;
    WorkloadSpec wl;

    if (!IsObject(root)) {
        AddIssue(r, "", "workload root must be a JSON object");
        return r;
    }

    static const std::set<std::string> top_allowed = {
        "schema_version", "run_id", "duration", "seed", "auth", "targets", "client_tuning",
        "metrics", "rate_mode", "rate_url", "ceiling_rate"};
    RejectUnknown(r, root, top_allowed, "");

    // schema_version
    if (!root.contains("schema_version")) {
        AddIssue(r, "schema_version", "required field missing");
    } else if (!root["schema_version"].is_number_integer()) {
        AddIssue(r, "schema_version", "must be an integer");
    } else {
        wl.schema_version = root["schema_version"].get<int>();
        if (wl.schema_version != 1) {
            AddIssue(r, "schema_version", "unsupported schema_version (expected 1)");
        }
    }

    if (!RequireString(r, root, "run_id", "run_id", wl.run_id)) {
        // issue already recorded
    } else if (wl.run_id.empty()) {
        AddIssue(r, "run_id", "must be non-empty");
    }

    if (!RequireString(r, root, "duration", "duration", wl.duration_input)) {
        // issue
    } else {
        try {
            wl.duration_s = ParseDurationString(wl.duration_input);
            if (wl.duration_s <= 0.0) AddIssue(r, "duration", "must be > 0");
        } catch (const std::exception& e) {
            AddIssue(r, "duration", e.what());
        }
    }

    OptionalUint(r, root, "seed", "seed", wl.seed);

    // auth
    if (!root.contains("auth")) {
        AddIssue(r, "auth", "required field missing");
    } else if (!root["auth"].is_object()) {
        AddIssue(r, "auth", "must be an object");
    } else {
        const json& auth = root["auth"];
        RejectUnknown(r, auth, {"mode"}, "auth");
        std::string mode;
        if (RequireString(r, auth, "mode", "auth.mode", mode)) {
            if (mode != "x509") {
                AddIssue(r, "auth.mode",
                         "unsupported auth mode (only \"x509\" / X509_USER_PROXY in v1; "
                         "bearer tokens deferred until after Phases 3–6)");
            } else {
                wl.auth.mode = mode;
            }
        }
    }

    // client_tuning (optional; defaults match RunConfig)
    if (root.contains("client_tuning")) {
        if (!root["client_tuning"].is_object()) {
            AddIssue(r, "client_tuning", "must be an object");
        } else {
            const json& ct = root["client_tuning"];
            RejectUnknown(r, ct,
                          {"session_timeout", "connection_window", "connection_retry",
                           "request_timeout"},
                          "client_tuning");
            if (OptionalString(r, ct, "session_timeout", "client_tuning.session_timeout",
                               wl.client_tuning.session_timeout_input)) {
                if (ct.contains("session_timeout")) {
                    try {
                        wl.client_tuning.session_timeout_s =
                            ParseDurationString(wl.client_tuning.session_timeout_input);
                        if (wl.client_tuning.session_timeout_s < 0.0) {
                            AddIssue(r, "client_tuning.session_timeout", "must be >= 0");
                        }
                    } catch (const std::exception& e) {
                        AddIssue(r, "client_tuning.session_timeout", e.what());
                    }
                }
            }
            OptionalInt(r, ct, "connection_window", "client_tuning.connection_window",
                        wl.client_tuning.connection_window_s, 1, 86400);
            OptionalInt(r, ct, "connection_retry", "client_tuning.connection_retry",
                        wl.client_tuning.connection_retry, 0, 1000);
            OptionalInt(r, ct, "request_timeout", "client_tuning.request_timeout",
                        wl.client_tuning.request_timeout_s, 1, 86400);
        }
    }

    // metrics (optional). prom_path enables ClassAd chirps; there is no classads field.
    if (root.contains("metrics")) {
        if (!root["metrics"].is_object()) {
            AddIssue(r, "metrics", "must be an object");
        } else {
            const json& metrics = root["metrics"];
            RejectUnknown(r, metrics, {"job_id", "interval", "prom_path"}, "metrics");
            OptionalString(r, metrics, "job_id", "metrics.job_id", wl.metrics.job_id);
            if (OptionalString(r, metrics, "interval", "metrics.interval", wl.metrics.interval_input)) {
                if (metrics.contains("interval")) {
                    try {
                        wl.metrics.interval_s = ParseDurationString(wl.metrics.interval_input);
                        if (wl.metrics.interval_s <= 0.0) {
                            AddIssue(r, "metrics.interval", "must be > 0");
                        }
                    } catch (const std::exception& e) {
                        AddIssue(r, "metrics.interval", e.what());
                    }
                }
            }
            OptionalString(r, metrics, "prom_path", "metrics.prom_path", wl.metrics.prom_path);
        }
    }

    // targets
    if (!root.contains("targets")) {
        AddIssue(r, "targets", "required field missing");
    } else if (!root["targets"].is_array()) {
        AddIssue(r, "targets", "must be an array");
    } else if (root["targets"].empty()) {
        AddIssue(r, "targets", "must contain at least one target");
    } else {
        std::set<std::string> names;
        size_t idx = 0;
        for (const auto& tj : root["targets"]) {
            const std::string base = "targets[" + std::to_string(idx) + "]";
            TargetSpec t;
            if (!tj.is_object()) {
                AddIssue(r, base, "must be an object");
                ++idx;
                continue;
            }
            RejectUnknown(r, tj,
                          {"name", "endpoint", "filelist", "target_rate", "read_pattern"}, base);

            if (!RequireString(r, tj, "name", base + ".name", t.name) || t.name.empty()) {
                if (tj.contains("name") && tj["name"].is_string() && t.name.empty()) {
                    AddIssue(r, base + ".name", "must be non-empty");
                }
            } else if (!names.insert(t.name).second) {
                AddIssue(r, base + ".name", "duplicate target name");
            }

            if (RequireString(r, tj, "endpoint", base + ".endpoint", t.endpoint)) {
                if (t.endpoint.compare(0, 7, "root://") != 0) {
                    AddIssue(r, base + ".endpoint", "must start with root://");
                }
            }

            if (RequireString(r, tj, "filelist", base + ".filelist", t.filelist_input)) {
                t.filelist = ResolveRelative(workload_dir, t.filelist_input);
                try {
                    t.files = LoadFileList(t.filelist);
                } catch (const std::exception& e) {
                    AddIssue(r, base + ".filelist", e.what());
                }
            }

            if (tj.contains("target_rate")) {
                if (!tj["target_rate"].is_string()) {
                    AddIssue(r, base + ".target_rate", "must be a string");
                } else {
                    t.target_rate_input = tj["target_rate"].get<std::string>();
                    try {
                        // "0" (and the historical zero tokens) means no token bucket.
                        t.target_rate_bytes_per_s = ParseTargetRateString(t.target_rate_input);
                    } catch (const std::exception& e) {
                        AddIssue(r, base + ".target_rate", e.what());
                    }
                }
            }

            if (!tj.contains("read_pattern")) {
                AddIssue(r, base + ".read_pattern", "required field missing");
            } else if (!tj["read_pattern"].is_object()) {
                AddIssue(r, base + ".read_pattern", "must be an object");
            } else {
                const json& pj = tj["read_pattern"];
                const std::string pbase = base + ".read_pattern";
                RejectUnknown(r, pj, {"read_size", "max_session_bytes", "max_inflight"}, pbase);
                if (OptionalString(r, pj, "read_size", pbase + ".read_size",
                                   t.read_pattern.read_size_input)) {
                    if (pj.contains("read_size")) {
                        try {
                            const uint64_t sz = ParseSizeString(t.read_pattern.read_size_input);
                            if (sz == 0 || sz > 0xffffffffu) {
                                AddIssue(r, pbase + ".read_size", "out of range");
                            } else {
                                t.read_pattern.chunk_size = static_cast<uint32_t>(sz);
                            }
                        } catch (const std::exception& e) {
                            AddIssue(r, pbase + ".read_size", e.what());
                        }
                    }
                }
                if (!pj.contains("max_session_bytes")) {
                    t.read_pattern.max_session_bytes = t.read_pattern.chunk_size;
                    t.read_pattern.max_session_bytes_input = t.read_pattern.read_size_input;
                } else if (!pj["max_session_bytes"].is_string()) {
                    AddIssue(r, pbase + ".max_session_bytes", "must be a string");
                } else {
                    t.read_pattern.max_session_bytes_input =
                        pj["max_session_bytes"].get<std::string>();
                    if (t.read_pattern.max_session_bytes_input == "auto" ||
                        t.read_pattern.max_session_bytes_input == "0") {
                        AddIssue(r, pbase + ".max_session_bytes",
                                 "must be a size >= 1 byte; \"0\" and \"auto\" are rejected");
                    } else {
                        try {
                            t.read_pattern.max_session_bytes =
                                ParseSizeString(t.read_pattern.max_session_bytes_input);
                            if (t.read_pattern.max_session_bytes < 1) {
                                AddIssue(r, pbase + ".max_session_bytes", "must be >= 1 byte");
                            }
                        } catch (const std::exception& e) {
                            AddIssue(r, pbase + ".max_session_bytes", e.what());
                        }
                    }
                }
                if (pj.contains("max_inflight")) {
                    if (!pj["max_inflight"].is_number_integer() ||
                        pj["max_inflight"].get<json::number_integer_t>() < 1 ||
                        pj["max_inflight"].get<json::number_integer_t>() > 100000) {
                        AddIssue(r, pbase + ".max_inflight", "must be an integer in [1, 100000]");
                    } else {
                        t.read_pattern.max_inflight =
                            static_cast<uint32_t>(pj["max_inflight"].get<uint64_t>());
                    }
                }
            }

            wl.targets.push_back(std::move(t));
            ++idx;
        }
    }

    if (root.contains("rate_mode")) {
        if (!root["rate_mode"].is_string()) {
            AddIssue(r, "rate_mode", "must be a string");
        } else {
            const std::string mode = root["rate_mode"].get<std::string>();
            if (mode == "static") wl.rate_mode = RateMode::Static;
            else if (mode == "dynamic") wl.rate_mode = RateMode::Dynamic;
            else AddIssue(r, "rate_mode", "must be static or dynamic");
        }
    }
    if (root.contains("rate_url")) {
        if (!root["rate_url"].is_string()) AddIssue(r, "rate_url", "must be a string");
        else wl.rate_url = root["rate_url"].get<std::string>();
    }
    if (root.contains("ceiling_rate")) {
        if (!root["ceiling_rate"].is_string()) {
            AddIssue(r, "ceiling_rate", "must be a string");
        } else {
            wl.ceiling_rate_input = root["ceiling_rate"].get<std::string>();
            try {
                wl.ceiling_rate_bytes_per_s = ParseTargetRateString(wl.ceiling_rate_input);
            } catch (const std::exception& e) {
                AddIssue(r, "ceiling_rate", e.what());
            }
        }
    }
    if (wl.rate_mode == RateMode::Static) {
        if (root.contains("rate_url")) AddIssue(r, "rate_url", "only valid when rate_mode is dynamic");
        if (root.contains("ceiling_rate")) AddIssue(r, "ceiling_rate", "only valid when rate_mode is dynamic");
    } else {
        if (wl.rate_url.compare(0, 8, "https://") != 0) {
            AddIssue(r, "rate_url", "must start with https://");
        }
        if (wl.ceiling_rate_bytes_per_s == 0) {
            AddIssue(r, "ceiling_rate", "must be > 0");
        }
        for (size_t i = 0; i < wl.targets.size(); ++i) {
            const auto& t = wl.targets[i];
            const std::string field = "targets[" + std::to_string(i) + "].target_rate";
            if (t.target_rate_bytes_per_s == 0) AddIssue(r, field, "dynamic fallback must be > 0");
            else if (wl.ceiling_rate_bytes_per_s > 0 &&
                     wl.ceiling_rate_bytes_per_s < t.target_rate_bytes_per_s) {
                AddIssue(r, "ceiling_rate", "must be >= target_rate");
            }
        }
    }

    if (!r.issues.empty()) return r;

    r.resolved = std::move(wl);
    r.canonical_json = WorkloadToCanonicalJson(r.resolved).dump(2) + "\n";
    r.workload_hash = Sha256Hex(r.canonical_json);
    r.ok = true;
    return r;
}

ValidateResult ValidateWorkloadFile(const std::string& path) {
    ValidateResult r;
    std::ifstream in(path);
    if (!in) {
        AddIssue(r, path, "cannot open workload file");
        return r;
    }
    json root;
    try {
        in >> root;
    } catch (const json::parse_error& e) {
        AddIssue(r, path, std::string("JSON parse error: ") + e.what());
        return r;
    }
    return ValidateWorkloadJson(root, ParentDir(path));
}

RunConfig ToRunConfig(const WorkloadSpec& wl, const TargetSpec& target) {
    RunConfig cfg;
    cfg.run_id = wl.run_id;
    cfg.duration_s = wl.duration_s;
    cfg.endpoint = target.endpoint;
    cfg.files = target.files;
    cfg.filelist_path = target.filelist;
    cfg.target_rate_bytes_per_s = target.target_rate_bytes_per_s;
    cfg.target_rate_input = target.target_rate_input;
    cfg.max_inflight = target.read_pattern.max_inflight;
    // One random window per open, then contiguous read_size chunks.
    cfg.pattern = PatternType::Random;
    cfg.chunk_size = target.read_pattern.chunk_size;
    cfg.vector_chunks = 0;
    cfg.max_bytes = target.read_pattern.max_session_bytes;
    cfg.seed = wl.seed;
    cfg.session_timeout_s = wl.client_tuning.session_timeout_s;
    cfg.connection_window_s = wl.client_tuning.connection_window_s;
    cfg.connection_retry = wl.client_tuning.connection_retry;
    cfg.request_timeout_s = wl.client_tuning.request_timeout_s;
    cfg.snapshot_interval_s = wl.metrics.interval_s;
    cfg.job_id = wl.metrics.job_id;
    cfg.write_results = false;
    cfg.target = target.name;
    cfg.chirp_classads = !wl.metrics.prom_path.empty();
    cfg.chirp_prom_path = wl.metrics.prom_path;
    cfg.schema_version = wl.schema_version;
    cfg.auth_mode = wl.auth.mode;
    cfg.rate_mode = wl.rate_mode;
    cfg.rate_url = wl.rate_url;
    cfg.ceiling_rate_input = wl.ceiling_rate_input;
    cfg.ceiling_rate_bytes_per_s = wl.ceiling_rate_bytes_per_s;
    return cfg;
}

}  // namespace xrdhover
