# How xrdhover holds a rate

xrdhover is not a throughput benchmark. One process is told a **hold rate**
(`target_rate`) and must read at that rate for `duration` — no faster, no
16-file blast at t=0. tckestrel chooses *how many* such processes to run;
this binary only holds **its** slice.

Walk this document top to bottom as a talk: problem → token bucket →
admission loop → async I/O → what the clocks mean.

Related: [README](../README.md) (install / Condor), [dashboards](../dashboards/README.md)
(Grafana), [sitename query](sitename-query.md) (when to revisit it), tckestrel [xrdhover.md](../../tckestrel/docs/xrdhover.md)
(workload JSON), [DC27 slides](../../tckestrel/docs/dc27-workshop-slides.md),
[DC27 proceedings](../../tckestrel/docs/dc27-proceedings.md) (CODE / GRID / OPEN).

---

## 1. The problem

A WAN hold for a CMS data challenge looks like:

| Knob | Typical campaign value | Role |
|---|---|---|
| `target_rate` | 17 Mbps … a few Gbps **per job** | refill of the token bucket |
| `max_inflight` | 16 | concurrent **FileSessions** (one outstanding Read each) |
| `read_size` / `chunk_bytes` | 8 MB (XRootD max `Read()`) | one I/O, and one bucket **token** |
| `max_bytes` | `0` | read that file to EOF, then Close |
| `duration` | 30 min | wall clock of the process |

The pipe can usually do more than the hold. Window
`max_inflight × read_size` (16 × 8 MB = 128 MB) over a 10 ms RTT is
tens of Gbps. Missing `target_rate` is therefore not “RTT is too large”.
It is almost always **how we admit work**.

The previous algorithm charged the **whole session** (`max_bytes`) at Open
and sized the bucket as `max_inflight × max_bytes`. That lets 16 files
start at t=0 (512 MB in flight on a 32 MB session). Then the bucket is
empty and the process sits idle while it refills — an ON/OFF square wave,
not a hold.

**Fix:** charge **one Read** at a time. The bucket holds twenty seconds of
`target_rate` and starts with one Read, so the first Read does not wait
and a stall is banked and spent
later as a spike.
Continue the file that is already open before opening
another. XRootD stays fully async; the only blocking wait is for tokens.

---

## 2. Token bucket

A byte token bucket: start with **one Read** of credit, refill at a
constant rate, and never store more than twenty seconds.

```text
refill_bytes_per_s = target_rate_bytes_per_s    # plan.target_rate_gbps
token_bytes        = read_size                  # one Read
initial_bytes      = read_size
capacity_bytes     = 20 * refill_bytes_per_s
```

tckestrel copies `plan.target_rate_gbps` into the job's `target_rate`.
xrdhover parses that string. Nothing else sets the refill.

At the campaign default, 0.1 Gbps is 100 Mbps, which is 12,500,000 bytes/s.
A 16 MiB read is 16,777,216 bytes and takes 1.342 s. The bucket starts with
that one Read, so the first one goes immediately and the next waits for a
full token. It can bank 250,000,000 bytes, twenty seconds, about 14.9 reads.
While the daemon keeps up, a new Read is issued every 1.342 s. A stall
saves the unspent credit, and the following reads spend it as a spike.
Credit older than twenty seconds is discarded. `100/16` is not the token
count: a megabit is an eighth of a megabyte, and 16 MiB is
`16 * 1024 * 1024` bytes.

Refill is not a one-second tick. Each sample adds
`elapsed_seconds * refill_bytes_per_s`. One slot covers a 1 s RTT at
100 Mbps and 16 MiB, because `rate * RTT` is 12.5 MB and one Read is
larger than that. The job still sends `max_inflight` 16.

| Rule | Why |
|---|---|
| Capacity = twenty seconds of `target_rate` | A stall banks the missed bytes instead of dropping them. The spike that spends the bank is acceptable for one daemon. Twenty seconds is the longest delay that is kept. |
| One token = one Read | The loop sleeps until that many bytes exist. A Read larger than the capacity fails the run. |
| Start at one Read | The first Read does not wait. Two seconds of rate would be 25 MB at 100 Mbps and could issue extra reads before any refill. |
| Refill = `target_rate` | Over minutes, `bytes / wall` tracks the hold if the pipe can keep up, including catch-up after a stall shorter than the cap. |
| Short Read / fail **refunds** unused tokens | A short EOF after paying for a full Read must not permanently steal rate. |
| Rate 0 | Uncapped (capacity mode). |

`rate_mode` defaults to `static`. `static` holds `target_rate` for the run
and does not read `rate_url`. `dynamic` polls `rate_url` on the metrics
interval, from a thread of its own. The document is `{"rate","updated"}`.
The job clamps `rate` to `ceiling_rate`. A cut zeroes the bank. A document
older than 60 seconds, or 60 seconds since the last fresh one, returns the
job to `target_rate`.

`ComputeBucketCapacity` is `20 * target_rate_bytes_per_s`.
`ComputeBucketInitial` is one Read. The charge is
still one `chunk_size`, or `chunk_size × vector_chunks` for a vector
pattern. There is no percent on top of the rate and no
`max_inflight × read_size` term. The session length is the explicit
`max_session_bytes`. `--max-bytes auto` is not accepted.

Code: [`include/xrdhover/token_bucket.hh`](../include/xrdhover/token_bucket.hh),
[`src/run_config.cc`](../src/run_config.cc).

---

## 3. Admission loop (the only wait is tokens)

One **run thread** owns the bucket. XrdCl callbacks **never** sleep and
**never** take tokens. They either finish the session or enqueue
“this file wants its next Read”.

```mermaid
flowchart TD
  try[TryAcquire op_bytes]
  try -->|got tokens| ready{file waiting for next Read?}
  try -->|empty| sleep[wait deficit / rate]
  sleep --> try
  ready -->|yes| issue[IssueNext async]
  ready -->|no| room{live less than max_inflight?}
  room -->|yes| open[async Open then Stat then first Read]
  room -->|no| cv[wait for a callback]
  issue --> try
  open --> try
  cv --> try
```

Priority, in order:

1. **Continuation.** A FileSession that finished a Read and still has
   `max_bytes` left. Tokens → `IssueNext`. Do **not** Open another file
   while one is waiting.
2. **New Open** only when every live session already has a Read in flight
   (or none exist) **and** `live < max_inflight`. Tokens are taken
   **before** Open, so we do not prefetch 16 idle TCP sessions.
3. **Park** on a condition variable when inflight is full and nothing is
   waiting for a Read — until a callback arrives, not a blocking XrdCl call.

If the bucket is empty, the thread waits `deficit / rate`
(`TokenBucket::SecondsUntil`) and retries. That is not exponential
backoff. A refund or a completed session can wake it early.

When `duration` ends: stop admitting, Close any queued continuations,
drain in-flight sessions, then write the final snapshot. Chirp removes
its `.prom` file on that clean exit.

Code: [`src/run_command.cc`](../src/run_command.cc).

---

## 4. FileSession: async XRootD, gated Reads

Each session is `Open → Stat → Read* → Close` on the XrdCl event loop.

```text
unpaced (probe, `xrdhover read`):
  OnRead → IssueNext immediately

paced (`xrdhover run`):
  engine pays tokens, then Open
  OnStat issues the first Read (already paid)
  OnRead with bytes left → enqueue on_ready (do not IssueNext)
  engine later pays and calls IssueNext
  short / fail → refund
```

Invariants:

- **One outstanding Read per session.** `max_inflight` is therefore both
  “open files” and “in-flight Reads”.
- Callbacks do not block. Token wait happens on the run thread, with the
  session watchdog **disarmed**, so queue time is not a wall-timeout.
- The watchdog is re-armed on every XrdCl submit (Open / Stat / Read /
  Close). Stuck peer, not token wait, trips `session_timeout`.
- `shared_ptr` self-keep until every submitted handler has run — a late
  Close after timeout must not destroy the object under XrdCl.

Patterns (`Scheduler::Next`): sequential (offset walk), random (independent
offsets), vector (`VectorRead` of N chunks), mixed. The next file is the
next line of the filelist (largest-first when tckestrel wrote it). `seed`
is the start index (`seed 1` is line 0), then the walk wraps.

Code: [`src/file_session.cc`](../src/file_session.cc),
[`src/scheduler.cc`](../src/scheduler.cc).

---

## 5. Threads (who may block)

| Thread | May wait on | Must not |
|---|---|---|
| Run / admission | token refill, inflight CV | XrdCl Query, sleep in a callback |
| XrdCl workers | — | token `Acquire`, sitename Query |
| Snapshot timer | sleep until interval | sitename Query (would delay pushes) |
| Sitename | XrdCl `query config sitename` | I/O path, timer, callbacks |
| Session watchdog | per-op deadline | counting token wait as timeout |

Sync `Query` from a session-done callback **deadlocks** the client event
loop (achieved rate sticks at 0). CMS site labels are filled on the
background thread; `--site-map` is fallback only.

---

## 6. Clocks (token wait is not latency)

All I/O clocks start at **submit** of that XrdCl call (`t_issue_`), never
at enqueue-for-tokens.

```text
── token wait ── Open submit ──── Open done          → open_s
                  (tokens for the first Read already paid)

                  Read submit ── first byte          → TTFB
                  Read submit ── Read callback       → op RTT

process start ──────────────────────────────── wall  → achieved = bytes / wall
```

| Name | Interval | Where it shows | Do not confuse with |
|---|---|---|---|
| Hold | `bytes_read_total / wall_s` | `xrdhover_achieved_rate_bytes` vs `xrdhover_target_rate_bytes` | session `throughput_Mbps` |
| Open | Open submit → Open complete | `xrdhover_open_seconds` | TTFB |
| TTFB | **first Read submit** → first byte | `xrdhover_ttfb_seconds` | Open→first byte; token queue |
| Op RTT | each Read submit → that Read’s callback | `xrdhover_read_op_seconds` | ICMP ping |
| `read_s` | sum of those op times | histogram `xrdhover_read_seconds`; CLI | `t_open`→`t_last_byte` (includes token waits) |
| Session Mbps | `bytes / sum(op_lat)` | `results/` / `xrdhover read` only | the hold |

Grafana average RTT is `rate(sum) / rate(count)` on
`xrdhover_read_op_seconds`. p50/p95 from `histogram_quantile`. That
interval includes 8 MB serialization on the client; it is **application
Read RTT**, not a network ping.

Over minutes, achieved should track target if the source can supply the
rate. A gap is a dest/source problem (or the process not running), not
“the bucket is the wrong shape”.

Code: [`src/metrics.cc`](../src/metrics.cc), [`src/prom_encode.cc`](../src/prom_encode.cc).

---

## 7. Chirp and Grafana

N tckestrel jobs on one matrix cell share `run_id` / Prom `src_dst`
(`SOURCE__DEST`) and each hold `R/N`. Each job has a distinct `job_id`
label so the samples stay separate. The fleet board **sums that away**
(`sum by (source, dest, src_dst)`). Surfacing `job_id` as a variable or
legend on that board splits one 10 Gbps hold into N tiny series.

Chirp writes ClassAd gauges for the control loop and a `.prom` file for
Grafana. Gauges are `bytes / wall` (not PromQL `rate()` of counters — an
idle series makes that noisy). Panels multiply by 8 for bits/s.
Freshness: only draw a group whose `xrdhover_push_time_seconds` is < 120 s,
so a `condor_rm` leftover does not freeze the last number.

Import: [`dashboards/xrdhover-dc27-chirp.json`](../dashboards/xrdhover-dc27-chirp.json).

---

## 8. What tckestrel does *not* send

The JSON schema is unchanged. tckestrel still writes `target_rate`,
`max_inflight`, `pattern.read_size`, `pattern.max_bytes`. It does not
size jobs from RTT. Closed-loop undershoot handling is a tckestrel
control-loop step, not this binary.

Grid jobs pick up this algorithm on the **next xrdhover release**
(`tckestrel payload` / `xrdhover_version`). Re-import D1 on xrdmon so the
target overlay and Read-op RTT panel exist.
