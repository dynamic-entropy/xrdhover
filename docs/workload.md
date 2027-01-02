# Workload files

`xrdhover run job.json` takes its whole configuration from one JSON file. Unknown fields are rejected. `xrdhover validate job.json` checks a file without network access and prints it with every default filled in.

```json
{
  "schema_version": 1,
  "run_id": "T2_CH_CERN__T1_US_FNAL",
  "duration": "8000s",
  "auth": { "mode": "x509" },
  "targets": [
    {
      "name": "T2_CH_CERN__T1_US_FNAL",
      "endpoint": "root://storage.example.org:1094/",
      "filelist": "files.txt",
      "target_rate": "100Mbps",
      "read_pattern": {
        "read_size": "16MiB",
        "max_session_bytes": "512MB"
      }
    }
  ],
  "client_tuning": { "session_timeout": "10m" }
}
```

## Fields

| Field | Required | Default | Meaning |
|---|---|---|---|
| `schema_version` | yes | | `1` |
| `run_id` | yes | | Label of the run. TCKestrel uses `<source>__<destination>` |
| `duration` | yes | | Run time, for example `30s` or `5m` |
| `seed` | no | `1` | Seed for the random read offsets |
| `scitag` | no | | Flow identifier, 65 to 65535, sent as `scitag.flow` on each open. A storage server configured for packet marking applies it to the data it returns |
| `auth.mode` | yes | | `x509`, the only supported value |

Each entry of `targets`:

| Field | Required | Default | Meaning |
|---|---|---|---|
| `name` | yes | | Unique name. `run --target` selects one when there are several |
| `endpoint` | yes | | Storage server, starting with `root://` |
| `filelist` | yes | | File with one path per line. A relative path starts at the directory of the workload file |
| `target_rate` | no | `"0"` | Target throughput in bits per second, such as `"100Mbps"`. `"0"` turns the limit off |
| `read_pattern.read_size` | no | `"1MiB"` | Size of one read request, and its charge to the token bucket |
| `read_pattern.max_session_bytes` | no | one read | Bytes read per file open. `"0"` and `"auto"` are rejected |
| `read_pattern.max_inflight` | no | `16` | Maximum number of concurrent sessions |

`client_tuning` and `metrics` are optional:

| Field | Default | Meaning |
|---|---|---|
| `client_tuning.session_timeout` | `"60s"` | Maximum time from open to close, including waits for tokens. `"0s"` turns it off |
| `client_tuning.connection_window` | `15` | XRootD client `ConnectionWindow`, in seconds |
| `client_tuning.connection_retry` | `2` | XRootD client `ConnectionRetry` |
| `client_tuning.request_timeout` | `60` | XRootD client `RequestTimeout`, in seconds |
| `metrics.job_id` | host name | Label that keeps the jobs of one link apart |
| `metrics.interval` | `"30s"` | Time between metric files |
| `metrics.prom_path` | | Directory for the metric file, on the HTCondor submit host |

Set `session_timeout` well above `max_session_bytes` ÷ `target_rate`. The example needs about 41 seconds per session at its target rate, so the default of 60 seconds would leave little margin.

## Sessions

A session opens one file, reads `max_session_bytes` in consecutive requests from a random offset, and closes it. Sessions take the files in list order and start again at the end of the list. Each read waits until the token bucket holds enough for its full size.

After 10 sessions in a row that read nothing, XrdHover tries one session at a time. The delay before each attempt doubles from 1 second to 60, and is shortened at random by up to half. Any read that returns data ends this. After 10 minutes without data the process exits with code 3.

## Credentials

`run` and `probe` check the proxy in `X509_USER_PROXY`, or `/tmp/x509up_u<uid>` when that is unset. The file must not be writable by group or others. For `run`, it must remain valid for `duration` plus 300 seconds. `--skip-auth-check` turns the check off, for a local server without authentication.

## Identification

Storage servers see the client as `xrdhover/<version>`. A value already in `XRD_APPNAME` is sent instead.

## Metrics

Inside an HTCondor job, with `metrics.prom_path` set, XrdHover copies a Prometheus text file to the submit host with `condor_chirp`, once per interval and once at the end. TCKestrel's [monitoring page](https://github.com/dynamic-entropy/tckestrel/blob/master/docs/monitoring.md) describes how the files are collected.

| Metric | Meaning |
|---|---|
| `xrdhover_bytes_read_total` | Bytes read |
| `xrdhover_achieved_rate_bytes` | Bytes read ÷ elapsed time, in bytes per second since the start of the run |
| `xrdhover_target_rate_bytes` | Target rate, in bytes per second |
| `xrdhover_sessions_total` | Completed sessions, by `result`: `ok` or `fail` |
| `xrdhover_inflight_reads`, `xrdhover_max_inflight` | Sessions in progress, and their limit |
| `xrdhover_open_seconds` | Time to open a file, including redirects |
| `xrdhover_ttfb_seconds` | Time from the first read request to the first byte |
| `xrdhover_read_op_seconds` | Time of each read request |
| `xrdhover_errors_total` | Failed sessions, by error class |
| `xrdhover_soft_faults_total` | Errors logged by the XRootD client, which may not fail a session |
| `xrdhover_push_time_seconds` | Time at which the file was written |

The three latency metrics have only `_sum` and `_count`, so dashboards show the mean, and they exclude waits for tokens.
