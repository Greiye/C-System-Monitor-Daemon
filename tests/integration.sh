#!/usr/bin/env bash
# integration.sh - run the real sysmond binary against fixture files and
# talk to it with sysmonctl, exactly as a user would.
#
# Usage: integration.sh SYSMOND SYSMONCTL FIXTURES_DIR
set -euo pipefail

SYSMOND=$1
SYSMONCTL=$2
FIX=$3

TMP=$(mktemp -d /tmp/sysmon-it-XXXXXX)
PID=""
cleanup() {
    if [[ -n "$PID" ]] && kill -0 "$PID" 2>/dev/null; then kill -KILL "$PID"; fi
    rm -rf "$TMP"
}
trap cleanup EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }
ok() { echo "ok   $*"; }

# 1. bad usage exits with 2
set +e
"$SYSMOND" --interval 0 2>/dev/null; rc=$?
set -e
[[ $rc -eq 2 ]] || fail "bad usage exit code $rc, want 2"
ok "bad usage exits 2"

# 1b. --help and --version go to stdout and exit 0
"$SYSMOND" --help | grep -q -- '--interval' || fail "--help output"
"$SYSMOND" --version | grep -qE '^sysmond [0-9]+\.[0-9]+\.[0-9]+$' || fail "--version output"
ok "--help and --version"

# 1c. sysmonctl: usage errors exit 2, an unreachable socket exits 1
set +e
"$SYSMONCTL" --help 2>/dev/null; rc_help=$?
"$SYSMONCTL" a b 2>/dev/null; rc_args=$?
"$SYSMONCTL" "/tmp/$(printf 'x%.0s' $(seq 120))" 2>/dev/null; rc_long=$?
"$SYSMONCTL" "$TMP/missing.sock" 2>/dev/null; rc_missing=$?
set -e
[[ $rc_help -eq 2 && $rc_args -eq 2 && $rc_long -eq 2 ]] ||
    fail "sysmonctl usage exit codes: $rc_help $rc_args $rc_long, want 2 2 2"
[[ $rc_missing -eq 1 ]] || fail "sysmonctl on a missing socket exited $rc_missing, want 1"
ok "sysmonctl error exit codes"

# 2. --count with --no-socket prints N lines and exits 0
out=$("$SYSMOND" --no-socket --count 2 --interval 1 --proc-root "$FIX/proc")
[[ $(printf '%s\n' "$out" | wc -l) -eq 2 ]] || fail "expected 2 lines, got: $out"
printf '%s\n' "$out" | head -1 | grep -q 'cpu_percent=na' || fail "first sample should have cpu=na"
ok "--count prints N samples"

# 3. long-running daemon: socket, log, SIGHUP, SIGTERM
SOCK="$TMP/s.sock"
LOG="$TMP/sysmon.log"
"$SYSMOND" --interval 1 --socket "$SOCK" --log "$LOG" --format json \
    --proc-root "$FIX/proc" &
PID=$!

for _ in $(seq 50); do [[ -S "$SOCK" ]] && break; sleep 0.1; done
[[ -S "$SOCK" ]] || fail "socket never appeared"
ok "socket created"

reply=$("$SYSMONCTL" "$SOCK")
echo "$reply" | grep -q '"mem_total_kb":16303428' || fail "unexpected reply: $reply"
ok "sysmonctl reads a JSON sample"

[[ -s "$LOG" ]] || fail "log is empty"
ok "log written"

# logrotate-style: move the file away, SIGHUP, a fresh file must appear
mv "$LOG" "$LOG.1"
kill -HUP "$PID"
for _ in $(seq 30); do [[ -s "$LOG" ]] && break; sleep 0.1; done
[[ -s "$LOG" ]] || fail "log not reopened after SIGHUP"
ok "SIGHUP reopens the log"

kill -TERM "$PID"
set +e
wait "$PID"; rc=$?
set -e
PID=""
[[ $rc -eq 0 ]] || fail "exit code after SIGTERM: $rc"
[[ ! -e "$SOCK" ]] || fail "socket not removed on exit"
ok "SIGTERM: clean exit, socket removed"

# 4. systemd protocol: READY=1, WATCHDOG=1 and STOPPING=1 reach $NOTIFY_SOCKET
if command -v python3 >/dev/null; then
    NS="$TMP/notify.sock"
    python3 "$(dirname "$0")/notify_listener.py" "$NS" 4 > "$TMP/notify.out" &
    LPID=$!
    for _ in $(seq 50); do [[ -S "$NS" ]] && break; sleep 0.1; done
    NOTIFY_SOCKET="$NS" WATCHDOG_USEC=1000000 \
        "$SYSMOND" --no-socket --interval 1 --count 3 --proc-root "$FIX/proc" >/dev/null
    wait "$LPID"
    for msg in READY=1 WATCHDOG=1 STOPPING=1; do
        grep -qx "$msg" "$TMP/notify.out" || fail "systemd never got $msg"
    done
    ok "sd_notify READY/WATCHDOG/STOPPING"
else
    echo "skip sd_notify test (no python3)"
fi

echo "integration: all passed"
