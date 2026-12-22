# ADR 0002: Hardening, fuzzing and packaging

- Status: accepted
- Date: 2026-12-22

## Context

ADR 0001 made the daemon small, testable and sandboxed. To run on real
machines it also needs to be installable with the system package manager,
built the way distributions build system daemons, and tested against
input nobody wrote by hand.

## Decisions

### 1. CPack for the .deb, not a hand-written debian/ directory

`cpack -G DEB` reuses the CMake install rules, so the package and
`cmake --install` can never disagree about what goes where. A full
`debian/` tree (debhelper, dh_systemd) is the better choice for an
upload to Debian itself; it was rejected here as a lot of extra files for
one binary. The three maintainer scripts are a few lines each and only
call `systemctl`, guarded by `[ -d /run/systemd/system ]` so installing
into a chroot or container without systemd still works.

### 2. The package does not enable the service

Debian usually starts services on install. A monitor that opens a socket
is something an admin should opt into, so `postinst` only runs
`daemon-reload` (and restarts the service on upgrade if it was running).

### 3. Generate the unit file

`ExecStart` needs an absolute path, and that path depends on the install
prefix (`/usr/bin` in the package, `/usr/local/bin` from source). The unit
is `configure_file`d from `systemd/sysmon.service.in` instead of being
patched with `sed` at install time.

### 4. Hardening flags on by default

PIE, full RELRO (`-z relro -z now`), a non-executable stack,
`-fstack-protector-strong`, `-fstack-clash-protection`, `-fcf-protection`
and `_FORTIFY_SOURCE=3` (optimized builds only, since it needs `-O`).
They cost close to nothing for a program this size and are what Debian and
Fedora apply to their own packages. Sanitizer and fuzz builds turn them
off, because they conflict with the sanitizer runtimes. CI checks the
result with `readelf`, so a build change cannot drop them silently.

### 5. libFuzzer on the pure parsers only

The parsers and the formatter have no I/O and no global state, so they
fuzz at millions of inputs per second. The socket server and the event
loop are covered by the integration test instead; fuzzing them would need
a harness larger than the code under test. The harness checks contracts,
not just crashes, which is how it found the two CPU % bugs.

### 6. Benchmarks report, they do not gate

Shared CI runners vary by 2x from run to run, so a timing threshold would
fail at random. The benchmarks run in CI as a smoke test and print their
numbers in the job summary; the README records one reference run.
