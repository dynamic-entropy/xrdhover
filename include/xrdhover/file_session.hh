#ifndef XRDHOVER_FILE_SESSION_HH
#define XRDHOVER_FILE_SESSION_HH

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace xrdhover {

class FileSession;

// Input for one Open → Stat → Read/VectorRead loop → Close session.
struct FileSessionOptions {
    std::string url;
    uint32_t chunk_size = 1 << 20;  // bytes per read op (default 1 MiB)
    uint64_t offset = 0;            // starting offset (ignored if random_offset)
    uint64_t max_bytes = 0;         // 0 = no hard byte cap (read whole file)
    uint16_t vector_chunks = 0;     // >0: issue VectorReads of N chunks per op
    bool random_offset = false;     // one random window start, then contiguous reads
    uint64_t offset_seed = 0;       // seeds the one-shot offset RNG
    // Open..Close wall clock (0 = disabled). Armed once at Open. Token-bucket
    // waits count. A shared watchdog aborts via Close.
    double wall_timeout_s = 0.0;
};

// When paced, the run thread pays tokens then Open; OnStat issues the first
// Read. Later Reads are enqueued via on_ready for the engine to IssueNext.
struct FileSessionPacing {
    bool paced = false;
    uint64_t prepaid_op_bytes = 0;
    std::function<void(std::shared_ptr<FileSession>)> on_ready;
    std::function<void(uint64_t bytes)> on_refund;
    std::function<void(double op_seconds, uint64_t bytes, const std::string& data_server)>
        on_read_op;
};

// Client-side timings and counters from one completed (or failed) session.
// Timestamps are taken in XrdCl response handlers (steady_clock).
struct FileSessionResult {
    bool ok = false;
    bool timed_out = false;  // session wall timeout fired (watchdog aborted via Close)
    std::string error;       // non-empty when !ok
    int status_code = 0;
    int err_code = 0;

    std::string url;
    std::string data_server;
    uint64_t file_size = 0;
    size_t open_hosts = 0;

    double open_ms = 0.0;
    double ttfb_ms = 0.0;
    double read_s = 0.0;
    double close_ms = 0.0;
    double total_s = 0.0;

    uint64_t bytes_read = 0;
    uint64_t ops = 0;
    bool vector = false;
    double throughput_Mbps = 0.0;  // SI megabits/sec (bytes/s × 8 / 1e6)

    double op_lat_min_ms = 0.0;
    double op_lat_avg_ms = 0.0;
    double op_lat_max_ms = 0.0;
};

using FileSessionDone = std::function<void(FileSessionResult)>;

uint64_t SessionOpBytes(const FileSessionOptions& opts);

// Run one async file session; blocks until Close (or failure). Unpaced.
FileSessionResult RunFileSession(const FileSessionOptions& opts);

// Fire-and-forget: submit Open and return immediately. Invokes on_done from an
// XrdCl worker thread when the session finishes. The session holds a shared_ptr
// self-reference until it completes and all XrdCl callbacks have run, then
// releases itself. on_done must be safe to call from that thread.
void StartFileSession(const FileSessionOptions& opts, FileSessionDone on_done,
                      FileSessionPacing pacing = {});

// Engine thread (after taking tokens for a continuation Read).
void FileSessionIssueNext(const std::shared_ptr<FileSession>& session);
uint64_t FileSessionNextOpBytes(const std::shared_ptr<FileSession>& session);
void FileSessionCloseNow(const std::shared_ptr<FileSession>& session);
bool FileSessionIsCompleted(const std::shared_ptr<FileSession>& session);

// Stop the shared session-deadline thread. Call after draining sessions (e.g.
// end of `run`) so process exit does not race the watchdog.
void ShutdownSessionWatchdog();

}  // namespace xrdhover

#endif  // XRDHOVER_FILE_SESSION_HH
