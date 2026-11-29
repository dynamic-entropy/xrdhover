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
    uint64_t max_bytes = 0;          // 0 = uncapped by bytes (unless max_bytes_auto)
    bool max_bytes_auto = false;     // compute max_bytes once at start from rate / max_inflight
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

    // Pushgateway — empty disables push. Observability stack is external.
    std::string pushgateway_url;
    std::string pushgateway_job = "xrdhover";
    bool pushgateway_keep = false;  // if true, skip DELETE on exit (debug / short smoke)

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
};

const char* PatternTypeName(PatternType t);

// ---------------------------------------------------------------------------
// Rate / session sizing policy (compile-time; not CLI-tunable).
//
// --max-bytes auto  (ComputeAutoMaxBytes):
//   charge ≈ (target_rate / max_inflight) × kAutoMaxAmortizeSec
//   floor  = kAutoMaxFloorChunks × chunk_size
//   ceil   = min(target_rate × kRateHeadroomSec, kAutoMaxHardCapBytes)
//
// Token-bucket capacity  (ComputeBucketCapacity):
//   one Read (chunk_size) or one VectorRead (chunk × vector_chunks).
//   Refill is target_rate. Inflight grows while Reads are outstanding.
//
// End-of-run drain wait  (RunEngine):
//   min(kDrainWaitCapSec, session_timeout_s + kDrainTimeoutGraceSec)
//   when --session-timeout > 0; else kDrainWaitCapSec.
// ---------------------------------------------------------------------------
inline constexpr double kAutoMaxAmortizeSec = 8.0;
inline constexpr uint32_t kAutoMaxFloorChunks = 4;
inline constexpr uint64_t kAutoMaxHardCapBytes = 32ull * 1000 * 1000;  // 32 MB (SI)
// Seconds of target_rate used as the auto max_bytes aggregate cap.
inline constexpr double kRateHeadroomSec = 2.0;
inline constexpr double kDrainWaitCapSec = 120.0;
inline constexpr double kDrainTimeoutGraceSec = 15.0;

// Per-session byte budget for --max-bytes auto. Requires target_rate_bytes_per_s > 0.
uint64_t ComputeAutoMaxBytes(const RunConfig& cfg);

// Bytes charged for one I/O (Read or VectorRead).
uint64_t ComputeOpBytes(const RunConfig& cfg, bool use_vector);

// Token-bucket capacity: one I/O. Vector/mixed use a VectorRead-sized op.
uint64_t ComputeBucketCapacity(const RunConfig& cfg);

// If max_bytes_auto and rate > 0, fill max_bytes from rate/max_inflight.
// Uncapped (target_rate_bytes_per_s == 0) keeps max_bytes 0 as read-to-EOF.
// max_bytes_auto throws: there is no rate to size a session from.
void ResolveRunConfig(RunConfig& cfg);

// Join endpoint + path into a root:// URL.
std::string JoinUrl(const std::string& endpoint, const std::string& path);

// Load one path per non-empty, non-# line.
std::vector<std::string> LoadFileList(const std::string& path);

}  // namespace xrdhover

#endif  // XRDHOVER_RUN_CONFIG_HH
