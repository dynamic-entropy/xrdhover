# XrdHover

[![test](https://github.com/dynamic-entropy/xrdhover/actions/workflows/test.yml/badge.svg?branch=master)](https://github.com/dynamic-entropy/xrdhover/actions/workflows/test.yml)

XrdHover is an XRootD load generator. It takes a list of files and a target rate, reads the files over `root://` under a token-bucket limit, and reports throughput, latency and errors. The data is discarded.

One process generates a steady load from one host. For data challenges, [TCKestrel](https://github.com/dynamic-entropy/tckestrel) runs many of them as HTCondor jobs, to reach a target throughput on each link between WLCG sites. The [project website](https://dynamic-entropy.github.io/tckestrel/) covers both, including [rate control](https://dynamic-entropy.github.io/tckestrel/rate-control.html) with a token-bucket simulator.

## Installation

Releases are x86-64 binaries for EL9 and EL10. They need the XRootD 6 client library, from the `xrootd-client` package.

```sh
curl -fsSL https://github.com/dynamic-entropy/xrdhover/releases/latest/download/install.sh | sudo bash
xrdhover version
```

The script installs the latest EL9 build as `/usr/local/bin/xrdhover` and puts example workloads in `/etc/xrdhover/`. Set these variables before `bash`, as in `sudo VERSION=0.7.2 bash`:

| Variable | Effect |
|---|---|
| `VERSION=0.7.2` | Install that version |
| `ARCH=linux-amd64-el10` | Install the EL10 build |
| `PREFIX=/opt/xrdhover` | Install the binary there instead of `/usr/local` |

On ARM, [build from source](#build-from-source).

## Local test

From a source checkout with XrdHover built, and with the `xrootd` server installed. The script creates a 256 MiB file and serves it on loopback.

```sh
dev/local-server.sh --background
build/xrdhover run --endpoint root://localhost:10945/ \
  --filelist filelists/local.txt --duration 10s --rate 400Mbps --max-bytes 32MiB
dev/local-server.sh --stop
```

The run ends with a summary:

```text
elapsed:        10.034 s
sessions:       15 ok / 0 fail
bytes:          500.17 MB (500170752)
achieved:       398.77 Mbps
target:         400.00 Mbps (from '400Mbps')
```

## Commands

| Command | Function |
|---|---|
| `xrdhover run` | Generate load, from flags or from a workload file |
| `xrdhover validate job.json` | Check a workload file, without network access |
| `xrdhover probe job.json` | Open each file of the list once and time the first byte |
| `xrdhover read root://…` | Read one file and report its latency and throughput |
| `xrdhover version` | Print the versions of XrdHover and the XRootD client |

Grid jobs are configured by a workload file. [docs/workload.md](docs/workload.md) documents its fields, the proxy check, the metrics and the behaviour on errors. Two examples are included: [example.json](workloads/example.json) reads from the local server, and [job.json](workloads/job.json) has the shape of a grid job.

```sh
build/xrdhover run workloads/example.json --skip-auth-check
```

## Exit codes

| Code | Meaning |
|---|---|
| 0 | At least one session succeeded, or none failed |
| 1 | Every session failed |
| 2 | Bad arguments, configuration, credentials or file list |
| 3 | Nothing could be read for 10 minutes |

TCKestrel uses codes 2 and 3 to tell setup failures from an unreadable source.

## Build from source

Requires CMake 3.24, a C++17 compiler, OpenSSL and the XRootD 6 development files (`xrootd-client-devel`). CMake downloads the other dependencies.

```sh
git clone https://github.com/dynamic-entropy/xrdhover.git
cd xrdhover
cmake -S . -B build
cmake --build build -j
ctest --test-dir build --output-on-failure
```

GitHub Actions tests pull requests and `master` on AlmaLinux 9 and 10. Pushing a `v*` tag builds both and publishes a release. ARM builds are paused, because the XRootD repository has no aarch64 packages for EL9 or EL10.

`scripts/build-release.sh` builds a release archive in a container, with Podman or Docker:

| Command | Archive suffix |
|---|---|
| `scripts/build-release.sh` | `linux-amd64` |
| `ALMA_VERSION=10 scripts/build-release.sh` | `linux-amd64-el10` |
| `PLATFORM=linux/arm64 scripts/build-release.sh` | `linux-aarch64` |

An archive without the `-el10` suffix must be an EL9 build: TCKestrel downloads it by that name for EL9 workers. How those jobs find the XRootD library is described in [TCKestrel's HTCondor documentation](https://github.com/dynamic-entropy/tckestrel/blob/master/docs/condor.md#worker-environment).

## Dashboards

[dashboards/](dashboards/README.md) contains two Grafana dashboards, one per link and one per job.

## License

[MIT](LICENSE)
