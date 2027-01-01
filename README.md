# xrdhover

XRootD (`root://`) held-rate reader for CMS / WLCG data challenges.

This is the **inner hold process** for [tckestrel](https://github.com/dynamic-entropy/tckestrel):
one process per Condor job, token-bucket capped, metrics via condor_chirp.
tckestrel owns Condor, Rucio, filelists, and the outer fleet loop.

All traffic is tagged `XRD_APPNAME=xrdhover/<version>` so server-side
monitoring (MONIT) can identify it. If `XRD_APPNAME` is already set, that
value is sent instead. An optional workload field `scitag` (65–65535) is
sent on each open as `scitag.flow`. The storage server marks the return
packets when packet marking is configured to honor that CGI.

## Install

From [GitHub Releases](https://github.com/dynamic-entropy/xrdhover/releases).
`linux-amd64` and `linux-aarch64` are **AlmaLinux 9** builds (glibc 2.34, OpenSSL 3).
`linux-amd64` is the CMS Connect / tckestrel WN (`+REQUIRED_OS=rhel9`).
`linux-amd64-el10` and `linux-aarch64-el10` are AlmaLinux 10 builds.
`install.sh` selects `linux-amd64` or `linux-aarch64` from `uname -m`.
Requires `xrootd-client` 6 (`libXrdCl.so.6`) on the host, or CMSSW `LD_LIBRARY_PATH` on the grid.

```sh
curl -fsSL https://github.com/dynamic-entropy/xrdhover/releases/latest/download/install.sh | sudo bash
xrdhover version
```

| Path | Role |
|---|---|
| `/usr/local/bin/xrdhover` | binary |
| `/etc/xrdhover/` | example workloads and filelists |
| `/var/lib/xrdhover/results` | FileSink output |

## Condor / tckestrel

**ABI stack for Condor** (all three must be the same OS family):

| Layer | Pin |
|---|---|
| Glidein | `+REQUIRED_OS=rhel9` (el9) |
| Binary | `linux-amd64` = AlmaLinux 9 + XRootD 6. el10 is `linux-amd64-el10`. |
| `libXrdCl.so.6` | `run_xrdhover.sh` takes `LD_LIBRARY_PATH` from scram runtime of `CMSSW_20_1_0_pre2` (`el9_*`, cmsdist 6.0.2) |

CMS glideins do not ship XrdCl. Do not use CVMFS for the **executable**. Do not
cmsenv a 15.x–20.0 release (XRootD 5) or an el8 `SCRAM_ARCH` on an el9 WN
(`libssl.so.1.1`). The first line of a release's `xrootd.spec` in cmsdist gives
its XRootD version, for example
[CMSSW_20_1_0_pre2](https://raw.githubusercontent.com/cms-sw/cmsdist/REL/CMSSW_20_1_0_pre2/el9_amd64_gcc13/xrootd.spec).

```text
executable           = run_xrdhover.sh
transfer_executable  = true
arguments            = -C CMSSW_20_1_0_pre2 -- run job.json
transfer_input_files = job.json, files.txt, xrdhover
```

Preflight on the schedd (no XRootD I/O):

```sh
xrdhover validate job.json
```

tckestrel writes `job.json` from its controller YAML. The job rate, run length,
and read sizes are under
[`plan`](https://github.com/dynamic-entropy/tckestrel/blob/master/docs/configuration.md#plan), and the
`run_id` / `job_id` rules are in
[monitoring.md](https://github.com/dynamic-entropy/tckestrel/blob/master/docs/monitoring.md#what-the-directory-holds).
Schema is `schema_version: 1`. A target has `read_pattern`
(`read_size`, `max_session_bytes`, `max_inflight`) and the workload has
`metrics` (`job_id`, `interval`, `prom_path`). `read_size` is one
`Read()`. `max_session_bytes` is one Open..Close, read contiguously
from one random offset. `0` and `"auto"` are rejected. `target_rate`
`"0"` skips the token bucket. The scheduler opens every file of
`files.txt` in order, and then starts again.

A grid-shaped example is [workloads/job.json](workloads/job.json).

## Local run

```sh
# terminal 1: throwaway local server (creates a 256 MiB test file)
dev/local-server.sh

# terminal 2
cmake -S . -B build && cmake --build build -j
build/xrdhover read root://localhost:10945//var/tmp/xrdhover-data/test-256M.bin
build/xrdhover run --endpoint root://localhost:10945/ \
  --filelist filelists/local.txt --duration 30s --rate 400Mbps \
  --max-bytes 32MiB
# or: build/xrdhover run workloads/example.json --skip-auth-check
```

tckestrel does not emit a flag line.

## Exit codes

tckestrel treats these as the circuit-breaker contract:

| Code | Meaning |
|---|---|
| 0 | OK (or some sessions failed but at least one succeeded) |
| 1 | All sessions failed |
| 2 | Auth / config / empty filelist / usage |
| 3 | Gave up: nothing could be read for 10 minutes |

When 10 sessions in a row read nothing, `run` tries one session at a time. The
wait between them starts at 1 s and doubles to 60 s, less up to half at random.
Any read that returns data ends this.

Workload `run` checks the x509 proxy: not group/other-writable, remaining TTL
≥ duration + 300s.

## Metrics

The live view is a **link** (`src_dst` = `SOURCE__DEST`). Chirp writes
Prometheus text (`.prom`) and ClassAd gauges. Scrape
`xrdhover_achieved_rate_bytes` (bytes / wall; cumulative) against
`xrdhover_target_rate_bytes` (token-bucket refill). Inflight is
`xrdhover_inflight_reads` vs `xrdhover_max_inflight`. The worker does not
query a disk for its sitename. Disk hosts live in `result.json`. FileSessions rate is PromQL
`rate(xrdhover_sessions_total[2m])`. Open, TTFB, and per-Read latency are
`_sum` and `_count` (the mean is `rate(_sum)/rate(_count)`; token wait is
not included). Percentiles stay in `result.json`.
`job_id` is unique per Condor job so N jobs on one link stay distinct
samples. Grafana sums it away (not a variable or legend).

Import [dashboards/xrdhover-dc27.json](dashboards/xrdhover-dc27.json)
and [dashboards/xrdhover-dc27-per-job.json](dashboards/xrdhover-dc27-per-job.json)
into Grafana. See [dashboards/README.md](dashboards/README.md).

## Build / test / release

Requires CMake ≥ 3.24, C++17, **XRootD 6** client libraries, and OpenSSL.

CI tests and publishes AlmaLinux 9 and 10 on `linux/amd64`. aarch64 CI is paused until the XRootD stable repo publishes an aarch64 repodata.
`linux-amd64` and `linux-aarch64` stay the el9 artifacts tckestrel fetches
(`BUILD_OS` `el9-amd64` and `el9-aarch64`). el10 tarballs use the `-el10` suffix.

```sh
cmake -S . -B build
cmake --build build -j
ctest --test-dir build --output-on-failure
./scripts/build-release.sh                  # el9 amd64 → linux-amd64
ALMA_VERSION=10 ./scripts/build-release.sh  # → linux-amd64-el10
PLATFORM=linux/arm64 ./scripts/build-release.sh  # el9 arm64 → linux-aarch64
```
