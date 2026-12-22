#!/usr/bin/env bash
# overhead.sh - what the running daemon costs the machine it watches.
#
# Starts the real sysmond at a 1 s interval (5x its default rate, so this
# is a worst case), leaves it running for DURATION seconds, then reads the
# kernel's own accounting for that process:
#   - CPU time from /proc/PID/schedstat (nanoseconds on CPU; falls back to
#     utime+stime clock ticks from /proc/PID/stat)
#   - resident memory (VmRSS) and its peak (VmHWM) from /proc/PID/status
# and, if strace is installed, the system calls one sample costs.
#
# Usage: bench/overhead.sh SYSMOND [DURATION_SECONDS]
set -euo pipefail

SYSMOND=$1
DURATION=${2:-60}

TMP=$(mktemp -d /tmp/sysmon-bench-XXXXXX)
PID=""
cleanup() {
    if [[ -n "$PID" ]] && kill -0 "$PID" 2>/dev/null; then kill -TERM "$PID"; fi
    rm -rf "$TMP"
}
trap cleanup EXIT

cpu_ns() { # on-CPU nanoseconds of process $1
    if [[ -r /proc/$1/schedstat ]]; then
        read -r ns _ < "/proc/$1/schedstat"
        echo "$ns"
    else
        local hz f
        hz=$(getconf CLK_TCK)
        # Fields 14 and 15 are utime and stime. Field 2 (comm) has no spaces here.
        read -ra f < "/proc/$1/stat"
        echo $(( (f[13] + f[14]) * 1000000000 / hz ))
    fi
}

"$SYSMOND" --interval 1 --format json --socket "$TMP/s.sock" \
    --log "$TMP/samples.log" &
PID=$!
for _ in $(seq 50); do [[ -S "$TMP/s.sock" ]] && break; sleep 0.1; done
[[ -S "$TMP/s.sock" ]] || { echo "sysmond did not start" >&2; exit 1; }

start_ns=$(cpu_ns "$PID")
start_t=$(date +%s.%N)
sleep "$DURATION"
end_ns=$(cpu_ns "$PID")
end_t=$(date +%s.%N)
rss=$(awk '/^VmRSS:/ {print $2}' "/proc/$PID/status")
hwm=$(awk '/^VmHWM:/ {print $2}' "/proc/$PID/status")
kill -TERM "$PID"; wait "$PID"; PID=""
samples=$(wc -l < "$TMP/samples.log")

awk -v cpu="$((end_ns - start_ns))" -v t0="$start_t" -v t1="$end_t" \
    -v n="$samples" -v rss="$rss" -v hwm="$hwm" 'BEGIN {
    wall = t1 - t0
    printf "duration_s=%.1f samples=%d\n", wall, n
    printf "cpu_time_ms=%.3f cpu_percent_of_one_core=%.5f\n", cpu / 1e6, 100 * cpu / (wall * 1e9)
    if (n > 0) printf "cpu_us_per_sample=%.1f\n", cpu / 1e3 / n
    printf "rss_kb=%d peak_rss_kb=%d\n", rss, hwm
}'

if command -v strace >/dev/null 2>&1; then
    # Count calls for a 1-sample run and an 11-sample run; the difference
    # divided by 10 is the steady-state cost of one sample, startup excluded.
    calls() {
        strace -f -c -o "$TMP/strace.txt" \
            "$SYSMOND" --no-socket --count "$1" --interval 1 >/dev/null
        awk '$NF == "total" {print $4}' "$TMP/strace.txt"
    }
    one=$(calls 1)
    eleven=$(calls 11)
    awk -v a="$one" -v b="$eleven" \
        'BEGIN {printf "syscalls_per_sample=%.1f startup_syscalls=%d\n", (b - a) / 10, a}'
fi
