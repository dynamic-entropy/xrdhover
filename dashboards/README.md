# Grafana dashboards

Importable JSON. The observability stack is **not** shipped here — only
dashboard definitions. The collector is the schedd node_exporter:
[tckestrel monitoring](../../tckestrel/docs/monitoring.md).

| File | Story |
|---|---|
| [`xrdhover-dc27.json`](xrdhover-dc27.json) | **Chirp** (node_exporter textfile on the schedd): achieved throughput by source–dest (with target overlay), success rate, open/TTFB mean, Read-op mean, CMS-site attribution, FileSessions **rate**, then inflight vs max and hard/soft errors side by side. Freshness keeps the host with the newest `xrdhover_push_time_seconds` per `job_id`, and that push must be under 120s. The JSON defaults `job` to `si`, the CMS monitoring label for the vocms059 scrape. |
| [`xrdhover-dc27-per-job.json`](xrdhover-dc27-per-job.json) | **Chirp, one series per job** (`job_id` = `{source}__{dest}__{index}`, for example `T2_CH_CERN__T1_US_FNAL__0`; `host` = worker `gethostname()`). Rate per job and per host, inflight, bytes, read-op mean. `source` and `dest` are independent multi-selects, then `host` and `job_id`. Freshness is `and on (job, src_dst, job_id, host)` so one live worker does not keep another host's series. The fleet board sums these away and keeps the newest host for each `job_id`. |

tckestrel campaign ClassAds: [`tckestrel/dashboards/tckestrel-dc27.json`](../../tckestrel/dashboards/tckestrel-dc27.json) (`tckestrel_*`, same Prometheus `job` as the chirp scrape).

**Hard vs soft:** `xrdhover_errors_total` = failed sessions;
`xrdhover_soft_faults_total` = XrdCl Error log lines (e.g. connection reset)
even when the session still completes.

## What Prometheus is for

The live view is a **link** (`src_dst` = `SOURCE__DEST`): hold rate, inflight,
errors, latency. CMS sitename is in the chirp `.prom` file. Disk hosts are
on the snapshot and in `result.json`, not in the scrape. ClassAds stay the
link totals (`ChirpXrdhoverBytesTotal` and the other scalars).

| Layer | Metrics | Labels beyond the link |
|---|---|---|
| Link | `xrdhover_bytes_read_total`, `xrdhover_sessions_total`, `xrdhover_achieved_rate_bytes`, `xrdhover_target_rate_bytes`, `xrdhover_inflight_reads`, `xrdhover_max_inflight`, errors, open/TTFB/read-op `_sum` and `_count` | none (these are the ClassAd scalars) |
| CMS site | `xrdhover_site_sessions_total`, `xrdhover_site_achieved_rate_bytes` | `cms_site` (`unmapped` when sitename is missing) |

The Inflight panel is live `xrdhover_inflight_reads` vs configured
`xrdhover_max_inflight`. The legend shows the mean over the window.

## Rates

Time-series panels use the **Bin** dropdown: Auto (default, floor 1m), 1m, 5m, or 15m. Each point is `avg_over_time` of that panel's query over Grafana's step (`$__interval`), sampled every 30 seconds inside the bin. A 1-minute bin is the average of two scrapes. The line holds flat across the bin. The per-link achieved series and the CMS-site series use `sum_over_time` divided by the number of 30-second steps in the bin, so a site missing from part of the bin counts as zero and the site stack equals the link. Stats stay on the latest sample. `rate(...[2m])` and the 120-second freshness join stay inside that average. The 120-second check applies to each 30-second sample. A bin that still contains one fresh sample keeps the series, so the line can stay up for one bin after the check has failed.

**Bytes / hold:** use the gauges `xrdhover_achieved_rate_bytes` and
`xrdhover_site_achieved_rate_bytes` (`bytes / wall`). Do **not** prefer
`rate(*_bytes_total)` — a series that idles makes PromQL `rate()` noisy.

Grafana 12 treats each Prom series as a **data stream**. Achieved rate and
Target rate stats are range-only `sum()` (one number). Throughput Query B
is that same target sum (one dashed hold line). Query C is achieved sum.
Query A is per-link achieved so you can see which `src_dst` is at 0.
Do not use legend calc `sum` — that integrates one stream over time.

A live job whose achieved rate is 0 is still in the target sum and is
a 0 slice of achieved. That is payload, not Grafana.

**FileSessions:** plot `rate(xrdhover_sessions_total[2m])` (link) and
`rate(xrdhover_site_sessions_total[2m])` (CMS site). Those counters have
stable labels (`src_dst`, `cms_site`, `result`), so `rate()` is the sessions/s
the token bucket is chewing — not a lifetime staircase, not live inflight.
Inflight is `xrdhover_inflight_reads`.

Hard errors, soft faults, Open/TTFB, Read-op RTT,
and the session-success stat use the same `[2m]` window and the same
120s newest-host join. A job that has left the throughput row has left
those panels too.

The achieved-throughput panel overlays `xrdhover_target_rate_bytes` (dashed)
next to `xrdhover_achieved_rate_bytes` (`bytes / wall`) so the hold can be
compared to the token-bucket refill. Series are labeled `src_dst`
(`SOURCE__DEST`).

Read-op, open, and TTFB panels draw the mean, `rate(_sum[2m]) / rate(_count[2m])`.
Read-op is issue→complete per Read (not ICMP). TTFB is first Read submit →
first byte (token-queue wait is not included). The scrape keeps one
`le="+Inf"` bucket so the family stays a histogram. Percentiles stay in
`result.json`.

## `job_id` (not a fleet-board dimension)

tckestrel holds a cell rate `R` with `N` jobs at `R/N`. Those jobs share
`run_id` / Prom `src_dst` (`SOURCE__DEST`). Each job carries a distinct
`job_id` label (`{source}__{dest}__{campaign_id}__{index}`, including index 0) so the
samples stay separate.
The fleet board sums them with `sum by (source, dest, src_dst)`.

**Do not surface `job_id` on the fleet board.** No template variable, no
`{{job_id}}` legend. `job_id` stays on the series so the N files in one
`:9100` scrape stay distinct samples. The per-job dashboard is the one that splits on it.

Gauge panels only draw a group that is **fresh**: encode time
(`xrdhover_push_time_seconds`) younger than **120s**, and only the host
whose push is the newest for that `job_id`. Both the gauge and the push
timestamp use `last_over_time(...[2m])`. The join is
`on (job, src_dst, job_id, host)`. Joining without `host` keeps the
previous worker for the whole lookback once the new worker pushes, so
Target and Achieved step up by that job's rate (100 jobs at 100 Mbps
read 13 Gbps while 30 indexes still had the old host). Freshness on
`push_time` alone is not enough — an instant gauge selector still drops
that job from the `sum` when one scrape is missed (Target 600→500 Mbps
for a single step). `or vector(0)` is only the all-jobs-idle floor;
it is not those one-job dips. Each sample drops a group once its encode
is 120s old. Removing the `.prom` file stops new encodes; the group
stays until that last encode is 120s old. A bin that still contains one
fresh sample keeps the series. The series leaves on the following bin.
120s is past `sinks.snapshot_interval` (**30s** when chirp is set) plus a
missed scrape. A 5m/300s window kept one-shot series in Target until they
overlapped late starters (3.77→3.98→3.78 Gbps). A 30s lookback is one
chirp period, so one late put drops that job for a step.
On clean exit the `.prom` file stays. tckestrel deletes it once the job
has left the queue. `condor_rm` / crash leaves the last file as well.
Each sample drops those after 120s.
The drawn bin can keep them until the next bin.
Stat queries use `… or vector(0)` at each step and Grafana calc **last**
(not lastNotNull): a range window would otherwise keep the last live rate
for the whole dashboard interval. Throughput `spanNulls` is off so a dead
series does not draw through to now.

## Import

1. Grafana → **Dashboards → New → Import** → upload `xrdhover-dc27.json` and `xrdhover-dc27-per-job.json`.
2. Select the Prometheus datasource that scrapes the schedd `:9100`.
3. Fleet dashboard: `job` defaults to `si`. That label is not in the `.prom` text; CMS monitoring adds it. Then `source` and `dest`, each multi-select and independent of the other. Do **not** add `job_id` or `src_dst`. Every timeseries `sum by (source, dest, src_dst)` (plus the panel key: class, kind, cms_site, result). Stats and the Total line `sum()` the same filter. A link is the source selection crossed with the dest selection.
4. Per-job dashboard: the same `source` and `dest` multi-selects, then `host` and `job_id`. Both narrow from the chosen source and dest.

## Generator side

```bash
./dev/local-server.sh -b
./build/xrdhover run workloads/example.json --skip-auth-check
```

Set `metrics.prom_path` to the textfile directory. node_exporter on the
schedd serves those files on `:9100`. The control loop reads the same
files. There is no ClassAd chirp.

Soft-fault counting reads XrdCl Error lines and skips the `App` topic,
which is xrdhover's own. The level is Error when `XRD_LOGLEVEL` is unset;
`Info` and above still include those lines.
Site panels fill from live `query config sitename` (deferred off the I/O path;
cached per DataServer). Optional `--site-map` is fallback only. When to
revisit that query: [sitename-query.md](../docs/sitename-query.md). Unmapped
disks export `cms_site="unmapped"` so site series still sum to the link.

Prefer `xrdhover_achieved_rate_bytes` (gauge): cumulative `bytes_read / elapsed`
on the generator’s `steady_clock`. Rate panels use Grafana unit `bps` (SI
**bits/s**). Prom gauges are bytes/s; panel queries multiply by 8. CLI `--rate`
and JSON `target_rate` accept SI bits only (`1Gbps`, `17Mbps`).

Defaults that bound stuck peers: `session_timeout` 60s, `connection_window` 15,
`connection_retry` 2 (XrdCl ConnectionWindow default is 120).

Local results only: `--snapshot-interval` / `sinks.snapshot_interval` **15s**.
Chirp: **30s** (`condor_chirp put` of the `.prom` file; node_exporter
repeats the last file until the next put). The `.prom` file is the live
record for the link, for `cms_site`, and for the control loop. A resubmit
of the same index overwrites `xrdhover_{job_id}.prom`. A clean exit leaves
that file; tckestrel deletes it once the job has left the queue.
