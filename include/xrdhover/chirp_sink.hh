#ifndef XRDHOVER_CHIRP_SINK_HH
#define XRDHOVER_CHIRP_SINK_HH

#include "xrdhover/metrics.hh"

#include <chrono>
#include <string>
#include <sys/types.h>

namespace xrdhover {

// Publishes metrics via condor_chirp put: the Prometheus text file in a
// directory on the access point (node_exporter textfile collector). The
// control loop reads that file. There is no set_job_attr.
//
// Degrades gracefully: if condor_chirp is not found (local dev runs,
// non-Condor execution), all calls become no-ops.

// Wait until pid exits, or until timeout. On timeout, SIGKILL and poll
// waitpid(WNOHANG) for 2s. stuck is that pid when the poll does not reap it.
struct ChirpWaitResult {
    bool ok = false;
    pid_t stuck = -1;
};

ChirpWaitResult WaitChirpChild(pid_t pid, std::chrono::milliseconds timeout);

// Reap *stuck when it has exited and clear it. False while that pid is alive,
// which is the signal not to spawn another condor_chirp.
bool ChirpChildFinished(pid_t* stuck);

// Basename of the textfile. tckestrel's job_id is already "{run_id}__{index}",
// so that form is used once. A job_id that does not start with run_id keeps
// both, so a hostname label stays unique across links.
inline std::string PromFileName(const std::string& run_id, const std::string& job_id) {
    const bool covered =
        !run_id.empty() &&
        (job_id == run_id ||
         (job_id.size() > run_id.size() && job_id.compare(0, run_id.size(), run_id) == 0 &&
          job_id[run_id.size()] == '_'));
    std::string stem;
    if (covered || run_id.empty()) stem = job_id;
    else if (job_id.empty()) stem = run_id;
    else stem = run_id + "_" + job_id;
    return "xrdhover_" + stem + ".prom";
}

// Previous basename, "{run_id}_{job_id}", which repeated the link. Empty when
// there is nothing to retire.
inline std::string LegacyPromFileName(const std::string& run_id, const std::string& job_id) {
    if (run_id.empty() || job_id.empty()) return {};
    const std::string legacy = "xrdhover_" + run_id + "_" + job_id + ".prom";
    if (legacy == PromFileName(run_id, job_id)) return {};
    return legacy;
}

class ChirpSink {
public:
    // chirp_binary: explicit path to condor_chirp (empty = auto-discover).
    // prom_remote_dir: AP directory for .prom files (empty = prom disabled).
    // run_id / job_id: used to construct the .prom filename.
    ChirpSink(std::string chirp_binary, std::string prom_remote_dir,
              std::string run_id, std::string job_id);

    ChirpSink(const ChirpSink&) = delete;
    ChirpSink& operator=(const ChirpSink&) = delete;

    // Called every snapshot_interval from the timer thread.
    void Push(const MetricsSnapshot& snap);

    // Called on clean exit: write the final snapshot and leave the file.
    // tckestrel deletes it after the job leaves the queue, so the setup
    // check can still read bytes.
    void Finish(const MetricsSnapshot& final_snap);

    bool Available() const { return !chirp_binary_.empty(); }

private:
    bool RunChirp(const char* const argv[], int argc);
    bool PutFile(const std::string& remote_path, const std::string& body);
    bool RemoveFile(const std::string& remote_path);

    void PushPromFile(const MetricsSnapshot& snap);

    static std::string DiscoverChirpBinary();

    std::string chirp_binary_;
    std::string prom_remote_path_;
    std::string legacy_remote_path_;
    bool legacy_removed_ = false;
    // Child that survived SIGKILL. The next Push reaps it or skips the spawn.
    pid_t stuck_pid_ = -1;
};

}  // namespace xrdhover

#endif  // XRDHOVER_CHIRP_SINK_HH
