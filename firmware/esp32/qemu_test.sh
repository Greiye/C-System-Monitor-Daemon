#!/usr/bin/env bash
# qemu_test.sh - boot the firmware image on an emulated ESP32 and read it
# with the real daemon over the emulated serial port.
#
# Usage: qemu_test.sh FLASH_IMAGE SYSMOND
#   FLASH_IMAGE  full 4 MB image (esptool.py merge_bin --fill-flash-size 4MB)
# Needs Espressif's QEMU: idf_tools.py install qemu-xtensa
set -euo pipefail

IMAGE=$1
SYSMOND=$2

TMP=$(mktemp -d /tmp/sysmon-qemu-XXXXXX)
QEMU_PID=""
cleanup() {
    if [[ -n "$QEMU_PID" ]]; then kill -KILL "$QEMU_PID" 2>/dev/null || true; fi
    rm -rf "$TMP"
}
trap cleanup EXIT
fail() {
    echo "FAIL: $*" >&2
    cat "$TMP"/qemu.log "$TMP"/err >&2 2>/dev/null || true
    exit 1
}

cp "$IMAGE" "$TMP/flash.bin" # QEMU opens it read-write
# The timer-group watchdogs run in emulated time and fire on a slow host.
qemu-system-xtensa -M esp32 -display none -monitor none -serial pty \
    -drive "file=$TMP/flash.bin,if=mtd,format=raw" \
    -global driver=timer.esp32.timg,property=wdt_disable,value=true \
    > "$TMP/qemu.log" 2>&1 &
QEMU_PID=$!

# QEMU prints: char device redirected to /dev/pts/3 (label serial0)
TTY=""
for _ in $(seq 100); do
    TTY=$(grep -o '/dev/pts/[0-9]*' "$TMP/qemu.log" | head -1 || true)
    [[ -n "$TTY" ]] && break
    kill -0 "$QEMU_PID" 2>/dev/null || fail "QEMU exited"
    sleep 0.1
done
[[ -n "$TTY" ]] || fail "QEMU did not open a serial port"

out=$(timeout 90 "$SYSMOND" --no-socket --interval 3 --count 8 --esp32 "$TTY" 2> "$TMP/err") ||
    fail "sysmond"
printf '%s\n' "$out"

# At least three full readings, each with plausible ESP32 values: a heap
# of 100-520 KB, a CPU figure within 0-100 %, and a clock that advances.
printf '%s\n' "$out" | awk '
    {
        for (i = 1; i <= NF; i++) { split($i, kv, "="); v[kv[1]] = kv[2] }
        if (v["cpu_percent"] == "na") next
        if (v["cpu_percent"] < 0 || v["cpu_percent"] > 100) exit bad = 1
        if (v["mem_total_kb"] < 100 || v["mem_total_kb"] > 520) exit bad = 1
        if (v["mem_available_kb"] < 1) exit bad = 1
        if (v["uptime_s"] + 0 <= last) exit bad = 1
        last = v["uptime_s"] + 0
        good++
    }
    END { exit !(bad == 0 && good >= 3) }' || fail "implausible readings"
echo "firmware in QEMU: all passed"
