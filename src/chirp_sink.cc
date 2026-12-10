#include "xrdhover/chirp_sink.hh"

#include "xrdhover/log.hh"
#include "xrdhover/prom_encode.hh"

#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <spawn.h>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace xrdhover {
namespace {

namespace fs = std::filesystem;

constexpr int kChirpTimeoutS = 10;

// Spawn condor_chirp with the given arguments.  Returns true on exit 0.
// Kills the child after kChirpTimeoutS seconds if it hasn't exited.
//
// Uses posix_spawn instead of fork+exec.  In a multithreaded process,
// fork() calls pthread_atfork prepare handlers which try to acquire the
// glibc malloc lock.  If any thread (e.g. XrdCl) is inside malloc() at
// that moment, fork() deadlocks in the *parent* — the timeout code never
// runs.  posix_spawn (glibc ≥ 2.24) uses clone(CLONE_VM|CLONE_VFORK)
// and skips atfork handlers entirely.
bool SpawnChirp(const std::string& binary, const char* const argv[], int argc) {
    std::vector<const char*> av;
    av.reserve(argc + 2);
    av.push_back(binary.c_str());
    for (int i = 0; i < argc; ++i) av.push_back(argv[i]);
    av.push_back(nullptr);

    // Inherit the process env. run_xrdhover.sh applies CMSSW LD_LIBRARY_PATH
    // only, so PATH/Python stay the glidein's (htchirp needs inspect.getargspec).
    // Redirect stdout and stderr to /dev/null in the child.
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_adddup2(&actions, STDOUT_FILENO, STDERR_FILENO);

    pid_t pid = -1;
    int err = posix_spawn(&pid, binary.c_str(), &actions, nullptr,
                          const_cast<char* const*>(av.data()), environ);
    posix_spawn_file_actions_destroy(&actions);

    if (err != 0) {
        XRDHOVER_LOG_ERR("chirp: posix_spawn failed: %s", std::strerror(err));
        return false;
    }

    // Poll with timeout instead of blocking forever.
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::seconds(kChirpTimeoutS);
    for (;;) {
        int status = 0;
        pid_t rc = waitpid(pid, &status, WNOHANG);
        if (rc > 0) {
            if (WIFEXITED(status) && WEXITSTATUS(status) == 0) return true;
            return false;
        }
        if (rc < 0 && errno != EINTR) {
            XRDHOVER_LOG_ERR("chirp: waitpid failed: %s", std::strerror(errno));
            return false;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            XRDHOVER_LOG_ERR("chirp: child pid %d timed out after %ds, killing",
                             static_cast<int>(pid), kChirpTimeoutS);
            kill(pid, SIGKILL);
            waitpid(pid, nullptr, 0);
            return false;
        }
        usleep(50000);  // 50ms
    }
}

std::string TrimTrailingSlash(std::string s) {
    while (!s.empty() && s.back() == '/') s.pop_back();
    return s;
}

}  // namespace

std::string ChirpSink::DiscoverChirpBinary() {
    // 1. $_CONDOR_CHIRP_CONFIG points into the starter's runtime dir.
    //    The condor_chirp binary is typically a sibling.
    if (const char* cfg = std::getenv("_CONDOR_CHIRP_CONFIG"); cfg && *cfg) {
        fs::path dir = fs::path(cfg).parent_path();
        for (const char* name : {"condor_chirp", "../bin/condor_chirp"}) {
            fs::path cand = dir / name;
            std::error_code ec;
            if (fs::exists(cand, ec) && !ec) return fs::canonical(cand, ec).string();
        }
    }
    // 2. Fallback: search PATH.
    if (const char* path_env = std::getenv("PATH"); path_env && *path_env) {
        std::string paths(path_env);
        size_t pos = 0;
        while (pos < paths.size()) {
            size_t sep = paths.find(':', pos);
            if (sep == std::string::npos) sep = paths.size();
            std::string dir = paths.substr(pos, sep - pos);
            pos = sep + 1;
            if (dir.empty()) continue;
            fs::path cand = fs::path(dir) / "condor_chirp";
            std::error_code ec;
            if (fs::exists(cand, ec) && !ec) return cand.string();
        }
    }
    return {};
}

ChirpSink::ChirpSink(std::string chirp_binary, std::string prom_remote_dir,
                       std::string run_id, std::string job_id) {
    chirp_binary_ = chirp_binary.empty() ? DiscoverChirpBinary() : std::move(chirp_binary);
    if (chirp_binary_.empty()) return;

    if (!prom_remote_dir.empty()) {
        prom_remote_dir = TrimTrailingSlash(std::move(prom_remote_dir));
        prom_remote_path_ = prom_remote_dir + "/" + PromFileName(run_id, job_id);
        const std::string legacy = LegacyPromFileName(run_id, job_id);
        if (!legacy.empty()) legacy_remote_path_ = prom_remote_dir + "/" + legacy;
    }
}

bool ChirpSink::RunChirp(const char* const argv[], int argc) const {
    if (chirp_binary_.empty()) return false;
    return SpawnChirp(chirp_binary_, argv, argc);
}

bool ChirpSink::PutFile(const std::string& remote_path, const std::string& body) const {
    // Write body to a temp file, then `condor_chirp put <local> <remote>`.
    const char* tmpdir = std::getenv("TMPDIR");
    if (!tmpdir || !*tmpdir) tmpdir = "/tmp";
    std::string tmp_path = std::string(tmpdir) + "/xrdhover_chirp_XXXXXX";
    int fd = mkstemp(tmp_path.data());
    if (fd < 0) {
        XRDHOVER_LOG_ERR("chirp: mkstemp failed: %s", std::strerror(errno));
        return false;
    }
    ssize_t written = 0;
    while (written < static_cast<ssize_t>(body.size())) {
        ssize_t n = write(fd, body.data() + written, body.size() - written);
        if (n < 0) {
            if (errno == EINTR) continue;
            XRDHOVER_LOG_ERR("chirp: write tmp failed: %s", std::strerror(errno));
            close(fd);
            unlink(tmp_path.c_str());
            return false;
        }
        written += n;
    }
    close(fd);

    const char* argv[] = {"put", tmp_path.c_str(), remote_path.c_str()};
    bool ok = RunChirp(argv, 3);
    unlink(tmp_path.c_str());
    if (!ok) {
        XRDHOVER_LOG_ERR("chirp: put %s failed", remote_path.c_str());
    }
    return ok;
}

bool ChirpSink::RemoveFile(const std::string& remote_path) const {
    const char* argv[] = {"remove", remote_path.c_str()};
    return RunChirp(argv, 2);
}

void ChirpSink::PushPromFile(const MetricsSnapshot& snap) {
    if (prom_remote_path_.empty()) return;
    const std::string body = EncodePrometheusText(snap);
    PutFile(prom_remote_path_, body);
    // The previous name repeated run_id. Drop it once so node_exporter does
    // not scrape the same series from both files.
    if (!legacy_remote_path_.empty() && !legacy_removed_) {
        RemoveFile(legacy_remote_path_);
        legacy_removed_ = true;
    }
}

void ChirpSink::Push(const MetricsSnapshot& snap) {
    if (chirp_binary_.empty()) return;
    PushPromFile(snap);
}

void ChirpSink::Finish(const MetricsSnapshot& final_snap) {
    if (chirp_binary_.empty()) return;
    // Leave the file. tckestrel reads it while the job is still Completed
    // in the queue, then deletes it. Removing it here drops the bytes the
    // setup check needs.
    Push(final_snap);
}

}  // namespace xrdhover
