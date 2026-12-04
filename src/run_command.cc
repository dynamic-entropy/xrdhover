#include "xrdhover/run_command.hh"

#include "xrdhover/error_classifier.hh"
#include "xrdhover/file_session.hh"
#include "xrdhover/chirp_sink.hh"
#include "xrdhover/inflight.hh"
#include "xrdhover/log.hh"
#include "xrdhover/metrics.hh"
#include "xrdhover/rate_control.hh"
#include "xrdhover/rate_fetch.hh"
#include "xrdhover/scheduler.hh"
#include "xrdhover/sitename_resolver.hh"
#include "xrdhover/soft_fault_log.hh"
#include "xrdhover/token_bucket.hh"
#include "xrdhover/units.hh"
#include "xrdhover/xrdcl_env.hh"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cinttypes>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include <curl/curl.h>

namespace xrdhover {
namespace {

using Clock = std::chrono::steady_clock;

// e.g. "4.00 Gbps (from '4Gbps')", or "uncapped".
std::string DescribeTargetRate(const RunConfig& cfg) {
    if (cfg.target_rate_bytes_per_s == 0) return "uncapped";
    std::string s = FormatRate(cfg.target_rate_bytes_per_s);
    if (!cfg.target_rate_input.empty()) s += " (from '" + cfg.target_rate_input + "')";
    return s;
}

void PrintDryRun(const RunConfig& cfg) {
    std::printf("run_id:         %s\n", cfg.run_id.c_str());
    std::printf("job_id:         %s\n", cfg.job_id.empty() ? "(hostname|unknown)" : cfg.job_id.c_str());
    std::printf("duration:       %s\n", FormatDuration(cfg.duration_s).c_str());
    std::printf("endpoint:       %s\n", cfg.endpoint.c_str());
    std::printf("filelist:       %s (%zu files)\n", cfg.filelist_path.c_str(), cfg.files.size());
    std::printf("target_rate:    %s\n", DescribeTargetRate(cfg).c_str());
    std::printf("max_inflight:   %" PRIu32 "\n", cfg.max_inflight);
    std::printf("pattern:        %s\n", PatternTypeName(cfg.pattern));
    std::printf("chunk_size:     %s\n", FormatBytes(cfg.chunk_size).c_str());
    if (cfg.pattern == PatternType::Vector || cfg.pattern == PatternType::Mixed) {
        std::printf("vector_chunks:  %" PRIu16 "\n", cfg.vector_chunks);
        if (cfg.pattern == PatternType::Mixed)
            std::printf("vector_fraction:%.2f\n", cfg.vector_fraction);
    }
    if (cfg.max_bytes > 0) {
        std::printf("max_bytes:      %s\n", FormatBytes(cfg.max_bytes).c_str());
    } else {
        std::printf("max_bytes:      (none)\n");
    }
    std::printf("session_timeout:%s\n",
                cfg.session_timeout_s > 0 ? FormatDuration(cfg.session_timeout_s).c_str() : "off");
    std::printf("conn_window:    %d s (XrdCl)\n", cfg.connection_window_s);
    std::printf("seed:           %" PRIu64 "\n", cfg.seed);
    std::printf("snapshot:       %s\n", FormatDuration(cfg.snapshot_interval_s).c_str());
    std::printf("chirp_classads: %s\n", cfg.chirp_classads ? "on" : "off");
    std::printf("chirp_prom:     %s\n",
                cfg.chirp_prom_path.empty() ? "(disabled)" : cfg.chirp_prom_path.c_str());
    std::printf("sitename_query: %s\n", cfg.sitename_query ? "on" : "off");
    std::printf("dry_run:        true (no I/O)\n");
    if (!cfg.files.empty()) {
        std::printf("example URL:    %s\n", JoinUrl(cfg.endpoint, cfg.files.front()).c_str());
    }
}

int RunEngine(const RunConfig& cfg) {
    // Before the snapshot thread and before XRootD brings up SSL. libcurl
    // requires this on the main thread, once, with no other thread running.
    curl_global_init(CURL_GLOBAL_DEFAULT);

    ApplyXrdClTimeouts(cfg.connection_window_s, cfg.connection_retry, cfg.request_timeout_s,
                       cfg.session_timeout_s);

    SitenameResolver sitename_resolver;
    if (cfg.sitename_query) {
        XRDHOVER_LOG_INFO(
            "sitename_query: on (background thread; independent of I/O and scheduling)");
    }

    // Twenty seconds of target_rate, starting at one Read. Refill is that rate.
    const uint64_t capacity = ComputeBucketCapacity(cfg);
    TokenBucket bucket(cfg.target_rate_bytes_per_s, capacity, ComputeBucketInitial(cfg));
    InFlightSemaphore inflight(cfg.max_inflight);
    Scheduler sched(cfg);

    MetricsRegistry registry;
    const std::string job_id = cfg.job_id.empty() ? LocalHostname() : cfg.job_id;
    registry.SetLabels(cfg.run_id, job_id, cfg.target, cfg.endpoint);
    registry.SetConfigGauges(cfg.target_rate_bytes_per_s, cfg.max_inflight);

    // Never call sync XrdCl Query from a session completion callback — it deadlocks
    // the client event loop (achieved rate sticks at 0). Resolve on the background
    // site thread instead.
    auto fill_cms_sites = [&] {
        const auto missing = registry.DataServersMissingSite();
        for (const auto& ds : missing) {
            if (!cfg.sitename_query) continue;
            const std::string site = sitename_resolver.Resolve(ds);
            if (!site.empty()) registry.SetCmsSite(ds, site);
        }
    };
    SoftFaultLogOut::Install(&registry);
    struct SoftFaultGuard {
        ~SoftFaultGuard() { SoftFaultLogOut::TearDown(); }
    } soft_fault_guard;

    std::unique_ptr<ChirpSink> chirp;
    if (cfg.chirp_classads || !cfg.chirp_prom_path.empty()) {
        chirp = std::make_unique<ChirpSink>(
            cfg.chirp_binary, cfg.chirp_prom_path, cfg.chirp_classads,
            cfg.run_id, job_id);
        if (chirp->Available()) {
            XRDHOVER_LOG_INFO("chirp: classads=%s prom=%s",
                             cfg.chirp_classads ? "on" : "off",
                             cfg.chirp_prom_path.empty() ? "(disabled)" : cfg.chirp_prom_path.c_str());
        } else {
            XRDHOVER_LOG_WARN("chirp: condor_chirp not found; chirp sink disabled");
            chirp.reset();
        }
    }
    if (chirp) registry.SampleProc();

    std::atomic<uint64_t> live{0};
    std::atomic<uint64_t> fail_count{0};
    std::atomic<uint64_t> wall_timeout_count{0};
    std::atomic<bool> stop_pace{false};
    const auto t0 = Clock::now();
    const auto deadline = t0 + std::chrono::duration_cast<Clock::duration>(
                                   std::chrono::duration<double>(cfg.duration_s));

    XRDHOVER_LOG_INFO("run %s: duration=%s rate=%s max_inflight=%" PRIu32
                    " pattern=%s files=%zu bucket_capacity=%s",
                    cfg.run_id.c_str(), FormatDuration(cfg.duration_s).c_str(),
                    DescribeTargetRate(cfg).c_str(), cfg.max_inflight, PatternTypeName(cfg.pattern),
                    cfg.files.size(), FormatBytes(capacity).c_str());

    auto take_snapshot = [&] {
        const auto now = Clock::now();
        registry.SetInflight(live.load(std::memory_order_relaxed));
        const double wall = std::chrono::duration<double>(now - t0).count();
        if (chirp) registry.SampleProc();
        auto snap = registry.Snapshot(wall);
        if (chirp) chirp->Push(snap);
    };

    // Dedicated timer so snapshots continue even if admission is blocked on the
    // token bucket or a full inflight set.
    std::atomic<bool> stop_timer{false};
    std::thread timer([&] {
        const auto interval = std::chrono::duration_cast<Clock::duration>(
            std::chrono::duration<double>(std::max(cfg.snapshot_interval_s, 0.1)));
        auto next = t0 + interval;
        while (!stop_timer.load(std::memory_order_acquire)) {
            const auto now = Clock::now();
            if (now < next) {
                std::this_thread::sleep_for(
                    std::min(std::chrono::duration_cast<std::chrono::milliseconds>(next - now),
                             std::chrono::milliseconds(50)));
                continue;
            }
            take_snapshot();
            next = Clock::now() + interval;
        }
    });

    // Poll thread is independent of the chirp snapshot timer. static never
    // opens the URL and never calls SetRate.
    std::atomic<bool> stop_rate{false};
    std::thread rate_thread;
    if (cfg.rate_mode == RateMode::Dynamic) {
        rate_thread = std::thread([&] {
            RateHold hold;
            hold.applied_bytes_per_s = cfg.target_rate_bytes_per_s;
            const auto interval = std::chrono::duration_cast<Clock::duration>(
                std::chrono::duration<double>(std::max(cfg.snapshot_interval_s, 0.1)));
            while (!stop_rate.load(std::memory_order_acquire)) {
                const auto body = FetchRateBody(cfg.rate_url);
                bool poll_ok = false;
                uint64_t polled = 0;
                if (body) {
                    const auto parsed = ParseRateDocument(*body);
                    const auto now_sys = std::chrono::system_clock::now();
                    if (parsed && DocumentIsFresh(parsed->updated, now_sys)) {
                        poll_ok = true;
                        polled = ClampRate(parsed->rate_bytes_per_s, cfg.ceiling_rate_bytes_per_s);
                    }
                }
                const auto update = DecideRate(hold, cfg.target_rate_bytes_per_s, cfg.chunk_size,
                                                poll_ok, polled, Clock::now());
                if (update.fresh) hold.last_fresh = Clock::now();
                if (update.changed) {
                    const uint64_t capacity = update.applied_bytes_per_s * kBucketCapacitySec;
                    bucket.SetRate(update.applied_bytes_per_s, capacity, update.drop_bank);
                    registry.SetConfigGauges(update.applied_bytes_per_s, cfg.max_inflight);
                }
                hold.applied_bytes_per_s = update.applied_bytes_per_s;
                const auto wake = Clock::now() + interval;
                while (!stop_rate.load(std::memory_order_acquire) && Clock::now() < wake) {
                    const auto now = Clock::now();
                    if (now >= wake) break;
                    std::this_thread::sleep_for(std::min(
                        std::chrono::duration_cast<std::chrono::milliseconds>(wake - now),
                        std::chrono::milliseconds(50)));
                }
            }
        });
    }

    // Sitename queries run on their own thread — never on XrdCl callbacks (deadlock)
    // and never on the snapshot timer (would delay chirp puts).
    std::atomic<bool> stop_sites{false};
    std::thread site_thread;
    if (cfg.sitename_query) {
        site_thread = std::thread([&] {
            while (!stop_sites.load(std::memory_order_acquire)) {
                fill_cms_sites();
                for (int i = 0; i < 20 && !stop_sites.load(std::memory_order_acquire); ++i) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(50));
                }
            }
        });
    }

    std::mutex pace_mu;
    std::condition_variable pace_cv;
    std::deque<std::shared_ptr<FileSession>> ready;

    FileSessionPacing pacing;
    pacing.paced = true;
    pacing.on_ready = [&](std::shared_ptr<FileSession> session) {
        if (stop_pace.load(std::memory_order_acquire)) {
            FileSessionCloseNow(session);
            return;
        }
        {
            std::lock_guard<std::mutex> lock(pace_mu);
            ready.push_back(std::move(session));
        }
        pace_cv.notify_one();
    };
    pacing.on_refund = [&](uint64_t n) {
        bucket.Refund(n);
        pace_cv.notify_one();
    };
    pacing.on_read_op = [&](double op_s) { registry.ObserveReadOp(op_s); };

    auto session_done = [&](FileSessionResult result) {
        // Do not Query sitename here — sync XrdCl from this callback deadlocks.
        if (result.ok) {
            registry.ObserveSessionOk(result.bytes_read, result.ops, result.open_ms / 1000.0,
                                      result.ttfb_ms / 1000.0, result.read_s,
                                      static_cast<double>(result.open_hosts),
                                      result.data_server);
        } else {
            const ErrorClass cls =
                ClassifyXRootDError(result.status_code, result.err_code, result.error);
            registry.ObserveSessionFail(cls, result.data_server);
            const uint64_t nth_fail = fail_count.fetch_add(1, std::memory_order_relaxed) + 1;
            const uint64_t nth_timeout =
                result.timed_out
                    ? wall_timeout_count.fetch_add(1, std::memory_order_relaxed) + 1
                    : 0;
            if (nth_fail <= 5 || (result.timed_out && nth_timeout <= 3)) {
                const char* ds =
                    result.data_server.empty() ? "(unknown)" : result.data_server.c_str();
                std::string file = "(unknown)";
                if (!result.url.empty()) {
                    const auto slash = result.url.rfind('/');
                    file = slash == std::string::npos ? result.url : result.url.substr(slash + 1);
                    if (file.empty()) file = "(unknown)";
                }
                XRDHOVER_LOG_ERR(
                    "session error: %s data_server=%s file=%s "
                    "bytes_read=%" PRIu64 " ops=%" PRIu64 " open_ms=%.0f total_s=%.1f",
                    result.error.c_str(), ds, file.c_str(), result.bytes_read, result.ops,
                    result.open_ms, result.total_s);
            }
        }

        live.fetch_sub(1, std::memory_order_relaxed);
        registry.SetInflight(live.load(std::memory_order_relaxed));
        inflight.Release();
        pace_cv.notify_one();
    };

    while (Clock::now() < deadline) {
        std::shared_ptr<FileSession> cont;
        {
            std::unique_lock<std::mutex> lock(pace_mu);
            const auto can_work = [&] {
                return !ready.empty() ||
                       live.load(std::memory_order_relaxed) < cfg.max_inflight;
            };
            if (!can_work()) {
                if (pace_cv.wait_until(lock, deadline, can_work) == false) break;
            }
            if (!ready.empty()) {
                cont = std::move(ready.front());
                ready.pop_front();
            }
        }

        if (cont) {
            if (FileSessionIsCompleted(cont)) continue;
            const uint64_t n = FileSessionNextOpBytes(cont);
            if (n == 0) {
                FileSessionCloseNow(cont);
                continue;
            }
            if (!bucket.TryAcquire(n)) {
                {
                    std::lock_guard<std::mutex> lock(pace_mu);
                    ready.push_front(std::move(cont));
                }
                const double wait_s = bucket.SecondsUntil(n);
                std::unique_lock<std::mutex> lock(pace_mu);
                const auto until =
                    Clock::now() + std::chrono::duration_cast<Clock::duration>(
                                       std::chrono::duration<double>(wait_s));
                pace_cv.wait_until(lock, std::min(deadline, until));
                continue;
            }
            FileSessionIssueNext(cont);
            continue;
        }

        if (live.load(std::memory_order_relaxed) >= cfg.max_inflight) continue;
        if (!inflight.TryAcquire()) continue;

        WorkItem work = sched.Next();
        const uint64_t n = work.op_bytes;
        if (!bucket.TryAcquire(n)) {
            inflight.Release();
            const double wait_s = bucket.SecondsUntil(n);
            std::unique_lock<std::mutex> lock(pace_mu);
            const auto until =
                Clock::now() + std::chrono::duration_cast<Clock::duration>(
                                   std::chrono::duration<double>(wait_s));
            pace_cv.wait_until(lock, std::min(deadline, until));
            continue;
        }

        live.fetch_add(1, std::memory_order_relaxed);
        registry.SetInflight(live.load(std::memory_order_relaxed));
        FileSessionPacing p = pacing;
        p.prepaid_op_bytes = n;
        StartFileSession(work.session, session_done, std::move(p));
    }

    stop_pace.store(true, std::memory_order_release);
    pace_cv.notify_all();
    {
        std::lock_guard<std::mutex> lock(pace_mu);
        for (auto& s : ready) FileSessionCloseNow(s);
        ready.clear();
    }

    // Drain wait: see kDrainWaitCapSec / kDrainTimeoutGraceSec in run_config.hh.
    double drain_cap_s = kDrainWaitCapSec;
    if (cfg.session_timeout_s > 0) {
        drain_cap_s = std::min(drain_cap_s, cfg.session_timeout_s + kDrainTimeoutGraceSec);
    }
    const auto drain_deadline =
        Clock::now() + std::chrono::duration_cast<Clock::duration>(
                           std::chrono::duration<double>(drain_cap_s));
    while (live.load(std::memory_order_relaxed) > 0 && Clock::now() < drain_deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    if (live.load(std::memory_order_relaxed) > 0) {
        XRDHOVER_LOG_WARN("drain timed out with %" PRIu64 " session(s) still live",
                     live.load(std::memory_order_relaxed));
    }

    stop_timer.store(true, std::memory_order_release);
    stop_rate.store(true, std::memory_order_release);
    if (timer.joinable()) timer.join();
    if (rate_thread.joinable()) rate_thread.join();

    stop_sites.store(true, std::memory_order_release);
    if (site_thread.joinable()) site_thread.join();

    const double elapsed = std::chrono::duration<double>(Clock::now() - t0).count();
    if (chirp) registry.SampleProc();
    registry.SetInflight(live.load(std::memory_order_relaxed));
    fill_cms_sites();
    const MetricsSnapshot final_snap = registry.Snapshot(elapsed);

    if (chirp) {
        chirp->Finish(final_snap);
    }

    std::printf("=== run summary ===\n");
    std::printf("run_id:         %s\n", cfg.run_id.c_str());
    std::printf("job_id:         %s\n", job_id.c_str());
    std::printf("elapsed:        %.3f s\n", elapsed);
    std::printf("sessions:       %" PRIu64 " ok / %" PRIu64 " fail\n", final_snap.sessions_ok,
                final_snap.sessions_fail);
    std::printf("bytes:          %s (%" PRIu64 ")\n",
                FormatBytes(final_snap.bytes_read_total).c_str(), final_snap.bytes_read_total);
    std::printf("ops:            %" PRIu64 "\n", final_snap.read_ops_total);
    std::printf("achieved:       %s\n",
                FormatRate(static_cast<uint64_t>(final_snap.achieved_rate_bytes)).c_str());
    if (cfg.target_rate_bytes_per_s) {
        std::printf("target:         %s\n", DescribeTargetRate(cfg).c_str());
    }
    if (chirp) std::printf("chirp:          classads=%s prom=%s\n",
                           cfg.chirp_classads ? "on" : "off",
                           cfg.chirp_prom_path.empty() ? "(disabled)" : cfg.chirp_prom_path.c_str());
    if (!final_snap.errors_by_class.empty()) {
        std::printf("errors:\n");
        for (const auto& e : final_snap.errors_by_class) {
            std::printf("  %-14s %" PRIu64 "\n", e.first.c_str(), e.second);
        }
    }
    if (!final_snap.soft_faults_by_kind.empty()) {
        std::printf("soft_faults:\n");
        for (const auto& e : final_snap.soft_faults_by_kind) {
            std::printf("  %-14s %" PRIu64 "\n", e.first.c_str(), e.second);
        }
    }

    // Console summary is by CMS site. Per-DataServer series go out in the chirp .prom file.
    if (!final_snap.by_cms_site.empty()) {
        std::printf("by_cms_site:\n");
        for (const auto& kv : final_snap.by_cms_site) {
            const SiteStats& site = kv.second;
            std::printf("  %-24s bytes=%-12s ok=%" PRIu64 " fail=%" PRIu64 "\n",
                        site.cms_site.c_str(), FormatBytes(site.bytes_read).c_str(),
                        site.sessions_ok, site.sessions_fail);
        }
    }

    uint64_t unmapped_bytes = 0;
    uint64_t unmapped_ok = 0;
    uint64_t unmapped_fail = 0;
    size_t unmapped_servers = 0;
    for (const auto& kv : final_snap.by_data_server) {
        if (!kv.second.cms_site.empty()) continue;
        ++unmapped_servers;
        unmapped_bytes += kv.second.bytes_read;
        unmapped_ok += kv.second.sessions_ok;
        unmapped_fail += kv.second.sessions_fail;
    }
    if (unmapped_servers > 0) {
        std::printf("unmapped:       %zu data_server(s) bytes=%s ok=%" PRIu64 " fail=%" PRIu64 "\n",
                    unmapped_servers, FormatBytes(unmapped_bytes).c_str(), unmapped_ok,
                    unmapped_fail);
        if (!cfg.sitename_query) {
            std::printf("hint:          enable sitename query (default) for by_cms_site\n");
        }
    }

    // Join the shared deadline thread before process teardown — a detached
    // forever loop races static destruction and SEGV's on exit.
    ShutdownSessionWatchdog();

    return final_snap.sessions_fail > 0 && final_snap.sessions_ok == 0 ? 1 : 0;
}

}  // namespace

int RunRunCommand(const RunConfig& cfg_in) {
    RunConfig cfg = cfg_in;
    try {
        ResolveRunConfig(cfg);
    } catch (const std::exception& e) {
        XRDHOVER_LOG_ERR("error: %s", e.what());
        return 2;
    }
    if (cfg.endpoint.empty()) {
        XRDHOVER_LOG_ERR("error: --endpoint is required");
        return 2;
    }
    if (cfg.files.empty()) {
        XRDHOVER_LOG_ERR("error: filelist is empty");
        return 2;
    }
    if (cfg.dry_run) {
        PrintDryRun(cfg);
        return 0;
    }
    return RunEngine(cfg);
}

}  // namespace xrdhover
