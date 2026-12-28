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
- Reads an ESP32 board over a serial port instead, with `--esp32 DEV`
- Unix socket server: connect, receive one line, done
- `SIGTERM`/`SIGINT` for clean shutdown, `SIGHUP` to reopen the log file
- systemd `Type=notify`: `READY=1`, `WATCHDOG=1`, `STOPPING=1`
- No dynamic allocation, no dependencies beyond libc
- Unit tests, end-to-end tests of the real binary, and libFuzzer
  harnesses for the parsers and the serial decoder (line coverage gated
  in CI)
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
 | proc_source.c    |              | esp32_source.c   |        ESP32 board
 | read /proc files |              | read serial port |<-UART- firmware/esp32
 +--------+---------+              +--------+---------+
          |                                 |
 +--------v---------+              +--------v---------+
 | parse.c          |              | frame.c          |  pure text parsers,
 +------------------+              +------------------+  no I/O
```

| File | Role |
|------|------|
| `src/sysmon.h` | Data types and the `sysmon_source` interface |
| `src/parse.c` | Parsers for `/proc` text formats (checked with `strtoull`, overflow-safe) |
| `src/proc_source.c` | `/proc` implementation of `sysmon_source`, handles short reads and `EINTR` |
| `src/esp32_source.c` | ESP32 implementation of `sysmon_source`: serial port, reconnect, stale data |
| `src/frame.c` | The UART line format, compiled into the daemon and the firmware |
| `src/metrics.c` | CPU usage from two samples, memory %, the sampler |
| `src/format.c` | Text and JSON rendering into a caller buffer |
| `src/server.c` | Non-blocking Unix socket server |
| `src/notify.c` | Minimal `sd_notify` without libsystemd |
| `src/config.c` | `getopt_long` option parsing |
| `src/sysmond.c` | The daemon: event loop and signal handling |
| `src/sysmonctl.c` | Command-line client |
| `firmware/esp32/` | ESP-IDF firmware for the board |

Design choices and the alternatives that were rejected are written up in
[docs/adr/0001-design.md](docs/adr/0001-design.md); hardening, fuzzing and
packaging in [docs/adr/0002-hardening-packaging.md](docs/adr/0002-hardening-packaging.md);
the ESP32 link in [docs/adr/0003-esp32-uart.md](docs/adr/0003-esp32-uart.md).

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
make fuzz          # libFuzzer, 60 s per harness (clang)
make bench         # micro-benchmarks, see "Benchmarks"
make overhead      # CPU and memory cost of the running daemon
make package       # .deb and .tar.gz in build-pkg/
```

CI runs all of these on every push and pull request: GCC and Clang in
Debug and Release with `-Werror`, ASan+UBSan, Valgrind, clang-tidy,
cppcheck, clang-format, shellcheck, a coverage gate, two minutes of
fuzzing per harness, the ESP32 firmware booted in QEMU, the systemd sandbox score, and a package job that installs the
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
| `-e, --esp32 DEV` | | Read an ESP32 on serial port `DEV` instead of `/proc` |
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
- **ESP32 without hardware**: three layers, see [ESP32 board](#esp32-board).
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

## ESP32 board

`sysmond` can report on an ESP32 instead of the machine it runs on. The
firmware in [`firmware/esp32`](firmware/esp32/README.md) sends the board's
raw readings over UART0 twice a second, and `esp32_source.c` turns them into
the same four callbacks that `/proc` fills. The sampler, the formats, the
socket and `sysmonctl` are unchanged.

```sh
(cd firmware/esp32 && idf.py -p /dev/ttyUSB0 build flash)
sysmond --no-socket --interval 2 --esp32 /dev/ttyUSB0
```

| Field | On the ESP32 |
|-------|--------------|
| `cpu_percent` | Share of time not spent in the FreeRTOS idle tasks, both cores |
| `mem_total_kb`, `mem_available_kb` | Heap size and free heap (`MALLOC_CAP_DEFAULT`) |
| `load1`, `load5`, `load15` | Tasks ready to run at that moment, the same number three times: FreeRTOS keeps no averages |
| `uptime_s` | `esp_timer_get_time()` |

A reading is one line with a checksum, so boot messages and line noise on
the same wire are skipped:

```
$SM1,busy_us,idle_us,mem_total,mem_free,ready_tasks,uptime_ms*CRC16
```

If the board goes quiet for 5 seconds, samples fail with a logged error
instead of repeating old values. After an unplug the daemon reopens the
device by itself; use a `/dev/serial/by-id/...` path so that the name
survives.

**Testing without hardware**, all of it in CI:

1. `test_frame`, `test_cpu_track` and `test_esp32_source` cover the wire
   format, the firmware's counter arithmetic and the serial source.
2. `tests/esp32_sim.c` plays a board on a pseudo-terminal, with noise and
   counter wrap-around. `tests/esp32_integration.sh` runs the real daemon
   against it and pulls the plug. Try it by hand:
   `build/esp32_sim /tmp/ttyESP32 & build/sysmond --no-socket --esp32 /tmp/ttyESP32`
3. The `firmware` job builds the firmware with ESP-IDF, boots it in
   Espressif's QEMU and reads it with the real daemon
   (`firmware/esp32/qemu_test.sh`).

**Under systemd** the packaged unit hides all devices. To use a board there,
run `sudo systemctl edit sysmon` and add:

```ini
[Service]
ExecStart=
ExecStart=/usr/bin/sysmond --socket /run/sysmon/sysmon.sock --esp32 /dev/ttyUSB0
PrivateDevices=no
DevicePolicy=closed
DeviceAllow=/dev/ttyUSB0 r
SupplementaryGroups=dialout
```

Not included: sensor values such as temperature or supply voltage. They need
new fields in `sysmon_snapshot`, and with them in both output formats.

## License

MIT, see [LICENSE](LICENSE).
