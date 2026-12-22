# sysmon-c

[![CI](https://github.com/Greiye/C-System-Monitor-Daemon/actions/workflows/ci.yml/badge.svg)](https://github.com/Greiye/C-System-Monitor-Daemon/actions/workflows/ci.yml)

A small Linux system monitor daemon in C11. It samples CPU, memory, load
average and uptime from `/proc`, logs every sample, and serves the latest one
on a Unix domain socket. It runs under systemd with `Type=notify`, a watchdog
and a hardened sandbox.

The code is short and heavily commented on purpose: every file explains not
just what it does but why.

```
$ sysmond --no-socket --count 2 --interval 1
ts=1797447273 cpu_percent=na mem_total_kb=16473152 mem_available_kb=16030072 mem_used_percent=2.69 load1=0.30 load5=0.07 load15=0.02 uptime_s=398.94
ts=1797447274 cpu_percent=1.25 mem_total_kb=16473152 mem_available_kb=16035348 mem_used_percent=2.66 load1=0.30 load5=0.07 load15=0.02 uptime_s=399.93

$ sudo sysmonctl            # ask the running service
{"ts":1797447280,"cpu_percent":3.10,"mem_total_kb":16473152,...}
```

The first sample shows `cpu_percent=na` because CPU usage is the difference
between two readings of cumulative counters.

## Features

- Reads `/proc/stat`, `/proc/meminfo`, `/proc/loadavg`, `/proc/uptime`
- Text (`key=value`) or JSON Lines output, to stdout (journald) or a file
- Unix socket server: connect, receive one line, done
- `SIGTERM`/`SIGINT` for clean shutdown, `SIGHUP` to reopen the log file
- systemd `Type=notify`: `READY=1`, `WATCHDOG=1`, `STOPPING=1`
- No dynamic allocation, no dependencies beyond libc
- About 50 unit tests, an end-to-end test of the real binary, and a
  libFuzzer harness for the parsers (90% line coverage, gated in CI)
- Hardened build (PIE, full RELRO, stack protector, `_FORTIFY_SOURCE=3`,
  CET) and a `.deb` that is installed and run under real systemd in CI

## Architecture

```
                 +------------------------------------------------+
                 |  sysmond.c   main loop: ppoll(), signals,       |
                 |              schedule, log, serve               |
                 +-----------+----------------+---------+---------+
                             |                |         |
                  +----------v-----+  +-------v----+ +--v-------+
                  | metrics.c      |  | format.c   | | server.c |  Unix socket
                  | sampler,       |  | text/JSON  | | notify.c |  sd_notify
                  | CPU % math     |  +------------+ +----------+
                  +-------+--------+
                          |  sysmon_source (function-pointer interface)
          +---------------+-----------------+
          |                                 |
 +--------v---------+              +--------v---------+
 | proc_source.c    |              | (ESP32 source)   |   <- future
 | read /proc files |              | sensors, FreeRTOS|
 +--------+---------+              +------------------+
          |
 +--------v---------+
 | parse.c          |  pure text parsers, no I/O
 +------------------+
```

| File | Role |
|------|------|
| `src/sysmon.h` | Data types and the `sysmon_source` interface |
| `src/parse.c` | Parsers for `/proc` text formats (checked with `strtoull`, overflow-safe) |
| `src/proc_source.c` | `/proc` implementation of `sysmon_source`, handles short reads and `EINTR` |
| `src/metrics.c` | CPU usage from two samples, memory %, the sampler |
| `src/format.c` | Text and JSON rendering into a caller buffer |
| `src/server.c` | Non-blocking Unix socket server |
| `src/notify.c` | Minimal `sd_notify` without libsystemd |
| `src/config.c` | `getopt_long` option parsing |
| `src/sysmond.c` | The daemon: event loop and signal handling |
| `src/sysmonctl.c` | Command-line client |

Design choices and the alternatives that were rejected are written up in
[docs/adr/0001-design.md](docs/adr/0001-design.md); hardening, fuzzing and
packaging in [docs/adr/0002-hardening-packaging.md](docs/adr/0002-hardening-packaging.md).

## Build and test

Requires a C11 compiler (GCC or Clang), CMake 3.16+ and Linux.

```sh
make test          # Debug build + all tests
make asan          # AddressSanitizer + UndefinedBehaviorSanitizer
make valgrind      # memory check under Valgrind
make tidy          # clang-tidy static analysis
make cppcheck      # second static analyzer
make format-check  # clang-format
make coverage      # gcovr line coverage, fails under 88 %
make fuzz          # libFuzzer on the parsers for 60 s (clang)
make bench         # micro-benchmarks, see "Benchmarks"
make overhead      # CPU and memory cost of the running daemon
make package       # .deb and .tar.gz in build-pkg/
```

CI runs all of these on every push and pull request: GCC and Clang in
Debug and Release with `-Werror`, ASan+UBSan, Valgrind, clang-tidy,
cppcheck, clang-format, shellcheck, a coverage gate, two minutes of
fuzzing, the systemd sandbox score, and a package job that installs the
`.deb`, starts the service with `systemctl`, reads it with `sysmonctl`,
reloads, restarts and removes it. Pushing a `v*` tag publishes the
`.deb` as a GitHub release (`.github/workflows/release.yml`).

Or with CMake directly:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

## Run

```sh
./build/sysmond --help
./build/sysmond --interval 2 --socket /tmp/sysmon.sock --format json
./build/sysmonctl /tmp/sysmon.sock
```

| Option | Default | Meaning |
|--------|---------|---------|
| `-i, --interval SEC` | 5 | Seconds between samples (1-3600) |
| `-s, --socket PATH` | `/run/sysmon/sysmon.sock` | Socket path |
| `-S, --no-socket` | | Do not open a socket |
| `-l, --log PATH` | stdout | Append samples to a file; `SIGHUP` reopens it |
| `-f, --format FMT` | text | `text` or `json` |
| `-r, --proc-root DIR` | `/proc` | Read `/proc` files from another directory (tests) |
| `-n, --count N` | 0 (forever) | Exit after N samples |

## Install as a systemd service

From a package (Debian, Ubuntu):

```sh
make package
sudo apt install ./build-pkg/sysmon-c_0.1.0_amd64.deb
sudo systemctl enable --now sysmon    # the package does not auto-start it
sudo sysmonctl                        # latest sample over the socket
journalctl -u sysmon -f               # live samples
man sysmond
```

Removing the package stops and disables the service. From source:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build
sudo cmake --install build            # /usr/local/bin, unit, man pages
sudo systemctl daemon-reload
sudo systemctl enable --now sysmon
systemd-analyze security sysmon       # sandbox score: 0.7 "SAFE"
```

The unit (generated from `systemd/sysmon.service.in`, so `ExecStart`
matches the install prefix) runs as a throwaway `DynamicUser`, with
no capabilities, a read-only filesystem, no network except Unix sockets, and
a syscall filter. If the main loop ever hangs, the watchdog restarts it.

## Testing strategy

- **Unit tests** (`tests/test_*.c`): parsers fed with string literals
  (including overflow, negative numbers, missing fields), CPU math, formatting
  and truncation, option parsing, the socket server in-process.
- **Fake source** (`test_metrics.c`): the sampler is driven by a scripted
  `sysmon_source`, so exact CPU percentages and injected `-EIO` errors are
  tested without touching `/proc`.
- **Fixtures** (`tests/fixtures/proc`): a fake `/proc` tree for the real file
  reader.
- **Fuzzing** (`tests/fuzz_parse.c`): libFuzzer feeds random bytes to
  every parser and the formatter under ASan+UBSan and checks their
  contracts (finite non-negative numbers, CPU % within 0..100, one whole
  line or `-ENOSPC`). Its first run found two real bugs, both fixed with
  regression tests in `test_metrics.c`: counter sums that wrap past 2^64
  gave a plausible but wrong CPU %, and counters above 2^53 rounded to
  100.00000000000001 %.
- **End to end** (`tests/integration.sh`): starts the real `sysmond`, reads
  it with `sysmonctl`, rotates the log with `SIGHUP`, stops it with `SIGTERM`
  and checks the exit code and socket cleanup, and checks the `sd_notify`
  messages with a fake systemd listener.

## Benchmarks

`make bench` times each step of one sample in a tight loop.
`make overhead` runs the real daemon at a 1 s interval (5x the default
rate) for 60 s and reads the kernel's accounting for it. Numbers below
are from a 4-vCPU cloud VM (Intel Xeon 2.8 GHz, Linux 6.18, GCC 13,
Release build). CI prints the same report for its runner in the job
summary.

| Step | Time per call |
|------|---------------|
| `parse_stat` | 130 ns |
| `parse_meminfo` | 76 ns |
| `parse_loadavg` | 166 ns |
| `parse_uptime` | 69 ns |
| `format_json` (one line) | 1.1 µs |
| full sample: read 4 `/proc` files + parse | 16.3 µs |
| full sample + JSON line | 17.9 µs |

| Running daemon, 1 s interval, 60 s | Result |
|------|--------|
| CPU | 10.8 ms over 61 samples, 0.018 % of one core |
| CPU per wake-up (sample, log write, socket poll) | 177 µs |
| Memory (RSS, and peak) | 1.8 MB |
| System calls per sample (`strace -c`) | 18 (56 more at startup) |

Most of a sample is the kernel generating `/proc` text, not our parsing:
the four parsers together take under 0.5 µs of the 16 µs. The 18 system
calls are `open`/`read`/`read`/`close` for each of four files plus the
log `write` and `ppoll`. Keeping the four descriptors open and using
`pread(fd, buf, n, 0)` would cut that to about 6, which is the next
optimization if this ever runs at a high rate.

## ESP32 port

The core was split so it can move to a microcontroller with little change.

**What carries over unchanged:** `metrics.c`, `format.c`, `parse.c` (if
useful) and `sysmon.h`. They are plain C11, use no heap, no POSIX calls and no
global state.

**What gets replaced:**

1. **The source.** Write `esp32_source.c` that fills the same four callbacks:
   - `read_cpu`: FreeRTOS run-time stats (`uxTaskGetSystemState()` with
     `configGENERATE_RUN_TIME_STATS`) give per-task run time; the idle tasks'
     share is idle time, the rest is busy. That maps directly onto the
     `idle` and `user` fields, so the existing CPU % math works.
   - `read_mem`: `heap_caps_get_total_size(MALLOC_CAP_DEFAULT)` and
     `heap_caps_get_free_size(...)` for total and available.
   - `read_load`: no run queue average exists; report the number of ready
     tasks, or extend the struct with sensor readings (temperature via the
     internal sensor driver, supply voltage via ADC, I2C sensors).
   - `read_uptime`: `esp_timer_get_time() / 1e6`.
2. **The main loop.** Replace `sysmond.c` with a FreeRTOS task that calls
   `sysmon_sample()` every interval using `vTaskDelayUntil()` (fixed cadence,
   the same idea as the monotonic deadline in the Linux loop).
3. **The transport.** Replace the Unix socket with UART output, an MQTT
   publish, or a small HTTP handler from `esp_http_server`. `format.c`
   already renders into a fixed buffer, so it plugs in as is.
4. **The build.** Add the core files to an ESP-IDF component
   (`idf_component_register(SRCS metrics.c format.c ...)`).

The unit tests for the core keep running on the host, which is how
embedded teams usually test platform-independent logic.

## License

MIT, see [LICENSE](LICENSE).
