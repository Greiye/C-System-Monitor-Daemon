# ADR 0001: Core design of sysmon-c

- Status: accepted
- Date: 2026-12-16

## Context

sysmon-c is a small Linux daemon that samples CPU, memory, load and uptime,
logs each sample and serves the latest one to local clients. It should be
easy to read end to end, safe to run as a system service, and structured so
that the measuring core could later run on a microcontroller (ESP32).

## Decisions

### 1. A "metric source" interface between the core and the platform

All platform access goes through `sysmon_source` (`src/sysmon.h`), a struct
of function pointers plus a context pointer. `/proc` is one implementation
(`proc_source.c`); tests use a fake one; an ESP32 build would add another.

- Why: testability (fakes can inject exact counters and I/O errors) and
  portability (the CPU math, formatting and sampler never change).
- Cost: one indirect call per reading, which is irrelevant at one reading
  every few seconds.
- Rejected: `#ifdef __linux__` blocks inside the core. They spread platform
  detail across every file and make untested combinations easy to ship.

### 2. Pure parsers, separate from I/O

`parse.c` turns text into structs and never opens a file. `proc_source.c`
only reads files. Each parser is tested with string literals, including
malformed and overflowing input.

### 3. Single thread with `ppoll()`, not threads

One loop waits on the listening socket with a timeout equal to the time to
the next sample. There are no locks and no shared mutable state.

- Signals stay blocked except inside `ppoll()`, which unblocks them
  atomically for the wait. This removes the race where a `SIGTERM` arrives
  between checking the stop flag and starting to wait.
- Scheduling uses `CLOCK_MONOTONIC`, so wall-clock jumps (NTP, manual
  changes) never cause bursts or gaps.
- Rejected: a sampler thread plus a server thread. More moving parts, a
  mutex around the latest sample, and nothing gained at this load.

### 4. Unix domain socket with a "connect, read one line, close" protocol

- Why a Unix socket: local only by construction (no port to firewall),
  access controlled with ordinary file permissions (0660), and no TCP stack
  to configure. The unit sets `PrivateNetwork=yes` and only allows
  `AF_UNIX`.
- Why no request: a server that parses nothing has no parser to attack and
  no protocol state to get wrong. `nc -U` works as a client.
- Clients that would block the daemon (full socket buffer) are dropped
  instead of waited on.
- Deferred: an HTTP or Prometheus endpoint. That can be a separate small
  exporter that reads this socket, keeping the daemon minimal.

### 5. Stay in the foreground and let systemd manage the process

No `fork()`/`setsid()` "daemonizing". systemd runs the process in the
background, collects stdout into the journal and tracks the PID.
`Type=notify` with `READY=1`, `WATCHDOG=1` and `STOPPING=1` gives systemd
accurate state. The notify protocol is re-implemented in ~50 lines
(`notify.c`) instead of linking libsystemd, so the build has no
dependencies.

### 6. No dynamic allocation

All buffers are fixed size and live on the stack or in caller-owned
structs. Truncation is reported (`-ENOSPC`, `-ENAMETOOLONG`) rather than
silently cutting output. This matches embedded practice and removes a whole
class of leaks. Valgrind and ASan run in CI anyway.

### 7. Errors as negative errno values

Every fallible function returns `0` or `-errno`, the Linux kernel
convention. The caller can print `strerror(-rc)`, and tests can assert the
exact reason (`-ENOENT` vs `-EINVAL`).

### 8. CMake, an in-repo test header, and strict CI

- CMake because it is what most C/C++ teams use and it produces
  `compile_commands.json` for clang-tidy. A thin `Makefile` wraps the
  common commands.
- `tests/minitest.h` (~60 lines) instead of Unity/CMocka: zero
  dependencies and nothing hidden.
- CI builds with GCC and Clang, Debug and Release, all with `-Werror`;
  runs ASan+UBSan, Valgrind, clang-tidy, cppcheck, clang-format,
  shellcheck and `systemd-analyze verify`.

## Consequences

- The daemon is Linux-specific (`ppoll`, `accept4`, `/proc`), but
  `parse.c`, `metrics.c` and `format.c` are plain C11 with no POSIX calls
  and move to other platforms as is (`proc_source.c` and the
  `getopt_long`-based `config.c` stay on Linux).
- Only the latest sample is kept. History belongs to whatever reads the
  log or the socket.
