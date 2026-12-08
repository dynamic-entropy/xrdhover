#ifndef XRDHOVER_RUN_CONFIG_HH
#define XRDHOVER_RUN_CONFIG_HH

#include <cstdint>
#include <string>
#include <vector>

namespace xrdhover {

enum class PatternType { Sequential, Random, Vector, Mixed };

struct RunConfig {
    std::string run_id = "run";
    double duration_s = 30.0;
    std::string endpoint;  // e.g. root://localhost:10945/
    std::vector<std::string> files;  // paths relative to endpoint (or absolute LFNs)
    std::string filelist_path;       // source path (for dry-run display)
    uint64_t target_rate_bytes_per_s = 0;  // bytes/sec hold; 0 = uncapped (from Mbps/Gbps input)
    std::string target_rate_input;   // original --rate string (for operator echo)
    uint32_t max_inflight = 16;           // max concurrent FileSessions (outstanding read ops)
    PatternType pattern = PatternType::Sequential;
    uint32_t chunk_size = 1 << 20;   // bytes per read chunk
    uint16_t vector_chunks = 8;      // chunks per VectorRead when vector/mixed
    double vector_fraction = 0.4;    // mixed: fraction of sessions that are vector
    uint64_t max_bytes = 0;          // 0 = read to EOF; CLI default is one Read
    uint64_t seed = 1;
    bool dry_run = false;

    // Bound a stuck XrdCl session / reconnect (0 = disabled).
    double session_timeout_s = 60.0;
    // XrdCl DefaultEnv overrides applied at run start (seconds / counts).
    int connection_window_s = 15;  // default XrdCl is 120 — too long for a worker slot
    int connection_retry = 2;
    int request_timeout_s = 60;

    // Metrics / FileSink
    std::string results_dir = "results";
    double snapshot_interval_s = 15.0;
    std::string job_id;       // empty → LocalHostname() (hostname or "unknown")
    bool write_results = true;  // --no-results disables FileSink
    std::string target = "default";  // label; single-target CLI

    // Chirp — condor_chirp ClassAd updates + .prom file transfer.
    bool chirp_classads = false;        // set_job_attr for control-loop scalars
    std::string chirp_prom_path;        // remote dir on AP for .prom files (empty = disabled)
    std::string chirp_binary;           // explicit path (empty = auto-discover)

    // Workload reproducibility (empty when launched via legacy CLI flags).
    int schema_version = 0;
    std::string auth_mode;               // e.g. "x509"
    std::string workload_hash;           // SHA-256 of canonical resolved JSON
    std::string workload_resolved_json;  // canonical JSON text written beside results

    // Optional JSON host→CMS-site map (override / fallback for sitename query).
    std::string site_map_path;
    // Query each unique DataServer for `config sitename` (cached). Default on.
    bool sitename_query = true;

    // 0 omits scitag.flow. A set value is (expId << 6) | activityId, in [65, 65535].
    int scitag = 0;
};

const char* PatternTypeName(PatternType t);

// ---------------------------------------------------------------------------
// Token bucket (compile-time; not CLI-tunable).
//
// Refill is target_rate_bytes_per_s, which tckestrel copies from
// plan.target_rate_gbps. The bucket starts with one Read of credit and can
// bank twenty seconds. That opening credit is exactly one charge, so the
// first Read goes immediately and a second one waits for refill. A stall
// keeps the unspent credit, up to the cap, and the next reads spend it in a
// spike. Refill is continuous: each sample adds elapsed_seconds * bytes_per_second.
//
//   refill_bytes_per_s = target_rate_bytes_per_s
//   initial_bytes      = one Read (read_size, or one VectorRead)
//   capacity_bytes     = kBucketCapacitySec * refill_bytes_per_s
//
// Campaign default (0.1 Gbps, 16 MiB read):
//   100 Mbps = 12_500_000 bytes/s
//   one Read = 16_777_216 bytes (1.342 s)
//   initial  = 16_777_216 bytes (the first Read goes immediately)
//   capacity = 250_000_000 bytes (20 s, about 14.9 reads)
//   steady pace is still one Read every 1.342 s
//
// A Read larger than the capacity cannot be acquired. ResolveRunConfig fails
// that job.
//
// End-of-run drain wait (RunEngine):
//   min(kDrainWaitCapSec, session_timeout_s + kDrainTimeoutGraceSec)
//   when --session-timeout > 0; else kDrainWaitCapSec.
// ---------------------------------------------------------------------------
inline constexpr uint64_t kBucketCapacitySec = 20;
inline constexpr double kDrainWaitCapSec = 120.0;
inline constexpr double kDrainTimeoutGraceSec = 15.0;

// Bytes charged for one I/O (Read or VectorRead).
uint64_t ComputeOpBytes(const RunConfig& cfg, bool use_vector);

// Token-bucket capacity: twenty seconds of target_rate. 0 when the rate is 0.
uint64_t ComputeBucketCapacity(const RunConfig& cfg);

// Token-bucket refill. 0 when the rate is 0.
uint64_t ComputeBucketRefill(const RunConfig& cfg);

// Opening credit: one Read. 0 when the rate is 0.
uint64_t ComputeBucketInitial(const RunConfig& cfg);

// When the rate is positive, fail if one I/O is larger than the bucket.
// Uncapped (target_rate_bytes_per_s == 0) leaves max_bytes unchanged.
void ResolveRunConfig(RunConfig& cfg);

// Join endpoint + path into a root:// URL.
// scitag in [65, 65535] is the XrdCl CGI parameter scitag.flow.
// 0 leaves the query unchanged. An existing scitag.flow parameter is kept.
std::string JoinUrl(const std::string& endpoint, const std::string& path, int scitag = 0);

// Load one path per non-empty, non-# line.
std::vector<std::string> LoadFileList(const std::string& path);

}  // namespace xrdhover

#endif  // XRDHOVER_RUN_CONFIG_HH
