# Grafana dashboards

Importable JSON. The observability stack is **not** shipped here — only
dashboard definitions. The collector is the schedd node_exporter:
[tckestrel monitoring](https://github.com/dynamic-entropy/tckestrel/blob/master/docs/monitoring.md).

| File | Story |
|---|---|
| [`xrdhover-dc27.json`](xrdhover-dc27.json) | **Chirp** (node_exporter textfile on the schedd): achieved throughput by source–dest (with target overlay), success rate, open/TTFB mean, Read-op mean, FileSessions **rate**, then hard and soft errors side by side. Freshness keeps the host with the newest `xrdhover_push_time_seconds` per `job_id`, and that push must be under 120s. A series with no fresh sample is 0 for the rest of the visible range. Stats drop at 120s. The JSON defaults `job` to `si`, the CMS monitoring label for the vocms059 scrape. |
| [`xrdhover-dc27-per-job.json`](xrdhover-dc27-per-job.json) | **Chirp, one series per job** (`job_id` = `{source}__{dest}__{index}`, for example `T2_CH_CERN__T1_US_FNAL__0`; `host` = worker `gethostname()`). Rate per job and per host, inflight, bytes, read-op mean. `source` and `dest` are independent multi-selects, then `host` and `job_id`. Freshness is `and on (job, src_dst, job_id, host)` so one live worker does not keep another host's series. Each point is that join at the bin step. A chirp older than 120s draws 0 for the rest of the visible range. The fleet board sums these away and keeps the newest host for each `job_id`. |

tckestrel campaign ClassAds: [`tckestrel/dashboards/tckestrel-dc27.json`](https://github.com/dynamic-entropy/tckestrel/blob/master/dashboards/tckestrel-dc27.json) (`tckestrel_*`, same Prometheus `job` as the chirp scrape).

**Hard vs soft:** `xrdhover_errors_total` = failed sessions;
`xrdhover_soft_faults_total` = XrdCl Error log lines (e.g. connection reset)
even when the session still completes.

## What Prometheus is for

The live view is a **link** (`src_dst` = `SOURCE__DEST`): hold rate,
errors, latency, FileSessions. The worker does not query a disk for its
sitename, and the scrape has no `cms_site` series. Disk hosts stay in
`result.json`. ClassAds stay the link totals (`ChirpXrdhoverBytesTotal`
and the other scalars). `xrdhover_inflight_reads` is still chirped for the
control loop and the per-job board.

| Layer | Metrics | Labels beyond the link |
|---|---|---|
| Link | `xrdhover_bytes_read_total`, `xrdhover_sessions_total`, `xrdhover_achieved_rate_bytes`, `xrdhover_target_rate_bytes`, `xrdhover_inflight_reads`, `xrdhover_max_inflight`, errors, open/TTFB/read-op `_sum` and `_count` | none (these are the ClassAd scalars) |

## Rates

Fleet time series use the **Bin** dropdown: Auto (default, floor 1m), 1m, 5m, or 15m. Each point is `avg_over_time` of that panel's query over Grafana's step (`$__interval`), sampled every 30 seconds inside the bin. The line holds flat across the bin. On a Prometheus that keeps both ends of a range, a 1-minute bin at a 30-second step holds three samples. Prometheus 3 leaves the left edge out, so the same bin holds two. The per-link achieved series divides `sum_over_time` by `count_over_time` of the zero-filled total, `(sum(...) * 8 or vector(0))`, over that same bin. That count is whatever this Prometheus put in the bin, so the stack meets Achieved and Target either way. `count_over_time(vector(1)[$__interval:30s])` is one short of the three-sample bin and draws the stack at 3/2. A link missing from part of the bin still counts as zero. Stats stay on the latest sample. `rate(...[2m])` and the 120-second freshness join stay inside that average. The 120-second check applies to each 30-second sample. A bin that still contains one fresh sample keeps that value. After the check fails, the series is 0 for the rest of the visible range (`last_over_time(…[$__range]) * 0`). Stats still drop at 120 seconds.

The per-job board evaluates the same join at the bin step, with no inner subquery. Open it with a link selected.

**Bytes / hold:** use the gauge `xrdhover_achieved_rate_bytes` (`bytes / wall`).
Panel queries multiply by 8, so the unit is bits/s. Do **not** prefer
`rate(*_bytes_total)` — a series that idles makes PromQL `rate()` noisy.

Grafana 12 treats each Prom series as a **data stream**. Achieved rate and
Target rate stats are range-only `sum()` (one number). Throughput Query B
is that same target sum (one dashed hold line). Query C is achieved sum.
Query A is per-link achieved so you can see which `src_dst` is at 0.
Do not use legend calc `sum` — that integrates one stream over time.

A live job whose achieved rate is 0 is still in the target sum and is
a 0 slice of achieved. That is payload, not Grafana.

**FileSessions:** plot `rate(xrdhover_sessions_total[2m])` per link and
`result`. Those counters have stable labels (`src_dst`, `result`), so
`rate()` is the sessions/s the token bucket is chewing — not a lifetime
staircase. Inflight stays on the per-job board (`xrdhover_inflight_reads`).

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
first byte (token-queue wait is not included). Each family
is a summary with only `_sum` and `_count`. Percentiles stay in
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
chirp period, so one late put drops that job from a stat for a step.
A chirp older than 120 seconds is left out of the sum. The same series
then draws 0 for the rest of the visible range, from
`last_over_time(…[$__range]) * 0`, so the line steps to 0 instead of
stopping on the last sample. On the per-job board `$host` still filters
the series that are drawn. A fresh chirp matches the 120-second side.
Stat panels stay on that check, with `or vector(0)`, so a stuck chirp
shows 0.
On clean exit the `.prom` file stays. tckestrel deletes it once the job
has left the queue. `condor_rm` / crash leaves the last file as well.
Each sample drops those after 120s, and the line is 0 after that.
Stat queries use `… or vector(0)` at each step and Grafana calc **last**
(not lastNotNull): a range window would otherwise keep the last live rate
for the whole dashboard interval. Throughput `spanNulls` is off so a dead
series does not draw through to now.

## Import

1. Grafana → **Dashboards → New → Import** → upload `xrdhover-dc27.json` and `xrdhover-dc27-per-job.json`.
2. Select the Prometheus datasource that scrapes the schedd `:9100`. On that datasource, turn on **Incremental querying** and set the overlap window to `2m`. The fleet board refreshes every 30s. With that switch, a refresh asks Prometheus for the new slice plus those 2 minutes, and Grafana keeps the older points. The first load, a time-range change, and a variable change still fetch the whole window. The overlap covers the 120-second freshness check. The default `10m` overlap re-reads ten minutes of the join on every refresh.
3. Fleet dashboard: `job` defaults to `si`. That label is not in the `.prom` text; CMS monitoring adds it. Then `source` and `dest`, each multi-select and independent of the other. Do **not** add `job_id` or `src_dst`. Every timeseries `sum by (source, dest, src_dst)` (plus the panel key: class, kind, result). Stats and the Total line `sum()` the same filter. A link is the source selection crossed with the dest selection.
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
The worker does not run `query config sitename`. `result.json` `by_cms_site`
is `unmapped` unless a caller already knew the site. That rollup is not
scraped.

Prefer `xrdhover_achieved_rate_bytes` (gauge): cumulative `bytes_read / elapsed`
on the generator’s `steady_clock`. Rate panels use Grafana unit `bps` (SI
**bits/s**). Prom gauges are bytes/s; panel queries multiply by 8. CLI `--rate`
and JSON `target_rate` accept SI bits only (`1Gbps`, `17Mbps`).

Defaults that bound stuck peers: `session_timeout` 60s, `connection_window` 15,
`connection_retry` 2 (XrdCl ConnectionWindow default is 120).

Local results only: `--snapshot-interval` / `sinks.snapshot_interval` **15s**.
Chirp: **30s** (`condor_chirp put` of the `.prom` file; node_exporter
repeats the last file until the next put). The `.prom` file is the live
record for the link and for the control loop. A resubmit
of the same index overwrites `xrdhover_{job_id}.prom`. A clean exit leaves
that file; tckestrel deletes it once the job has left the queue.
