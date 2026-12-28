#!/usr/bin/env bash
# esp32_integration.sh - run the real sysmond binary against a simulated
# ESP32 board on a pseudo-terminal, including unplugging it.
#
# Usage: esp32_integration.sh SYSMOND SYSMONCTL ESP32_SIM
set -euo pipefail

SYSMOND=$1
SYSMONCTL=$2
SIM=$3

TMP=$(mktemp -d /tmp/sysmon-esp32-XXXXXX)
SIM_PID=""
PID=""
cleanup() {
    if [[ -n "$PID" ]]; then kill -KILL "$PID" 2>/dev/null || true; fi
    if [[ -n "$SIM_PID" ]]; then kill -KILL "$SIM_PID" 2>/dev/null || true; fi
    rm -rf "$TMP"
}
trap cleanup EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }
ok() { echo "ok   $*"; }

TTY="$TMP/ttyESP32"
plug_in() {
    "$SIM" "$TTY" &
    SIM_PID=$!
    for _ in $(seq 50); do [[ -e "$TTY" ]] && return; sleep 0.1; done
    fail "simulated board never appeared"
}
unplug() {
    kill "$SIM_PID"
    wait "$SIM_PID" 2>/dev/null || true
    SIM_PID=""
    rm -f "$TTY"
}

# 1. no board: a clear message and exit code 1
set +e
"$SYSMOND" --no-socket --esp32 "$TTY" 2> "$TMP/err"; rc=$?
set -e
[[ $rc -eq 1 ]] || fail "missing device exited $rc, want 1"
grep -q "esp32 $TTY: No such file" "$TMP/err" || fail "message: $(cat "$TMP/err")"
ok "missing device exits 1"

# 2. samples carry the board's numbers, not this machine's
plug_in
out=$("$SYSMOND" --no-socket --count 3 --interval 1 --esp32 "$TTY")
[[ $(printf '%s\n' "$out" | wc -l) -eq 3 ]] || fail "expected 3 lines, got: $out"
printf '%s\n' "$out" | head -1 | grep -q 'cpu_percent=na' || fail "first sample should have cpu=na"
[[ $(printf '%s\n' "$out" | grep -c 'cpu_percent=25\.00') -eq 2 ]] || fail "expected 25 % CPU twice, got: $out"
[[ $(printf '%s\n' "$out" | grep -c 'mem_total_kb=320 mem_available_kb=200 ') -eq 3 ]] || fail "memory: $out"
ok "samples come from the board"

# 3. long-running daemon: unplug, notice, replug, recover
SOCK="$TMP/s.sock"
LOG="$TMP/sysmon.log"
"$SYSMOND" --interval 1 --socket "$SOCK" --log "$LOG" --esp32 "$TTY" 2> "$TMP/err" &
PID=$!
for _ in $(seq 100); do [[ -s "$LOG" ]] && break; sleep 0.1; done
[[ -s "$LOG" ]] || fail "no sample from the board"
"$SYSMONCTL" "$SOCK" | grep -q 'mem_total_kb=320' || fail "sysmonctl"
ok "sysmonctl reads the board's sample"

unplug
for _ in $(seq 200); do grep -q 'sample failed' "$TMP/err" && break; sleep 0.1; done
grep -q 'sample failed' "$TMP/err" || fail "unplugging went unnoticed"
kill -0 "$PID" 2>/dev/null || fail "daemon died when the board was unplugged"
ok "unplugged board is reported, daemon keeps running"

# A lost link must not make the loop spin: under 1 s of CPU time so far.
read -r _ _ _ _ _ _ _ _ _ _ _ _ _ utime stime _ < "/proc/$PID/stat"
(( utime + stime < $(getconf CLK_TCK) )) || fail "busy loop: $((utime + stime)) ticks"
ok "no busy loop while unplugged"

before=$(wc -l < "$LOG")
plug_in
for _ in $(seq 100); do (( $(wc -l < "$LOG") > before )) && break; sleep 0.1; done
(( $(wc -l < "$LOG") > before )) || fail "no samples after replugging"
ok "replugged board recovers"

kill -TERM "$PID"
set +e
wait "$PID"; rc=$?
set -e
PID=""
[[ $rc -eq 0 ]] || fail "exit code after SIGTERM: $rc"
ok "SIGTERM: clean exit"

echo "esp32 integration: all passed"
