# ADR 0003: ESP32 board as a metric source over UART

- Status: accepted
- Date: 2026-12-28

## Context

ADR 0001 kept all platform access behind `sysmon_source` so that an ESP32
could be added later. The README's port plan put the whole core on the board
and left the transport open. What is wanted now is the daemon reporting on a
board that is connected by a serial cable.

## Decisions

### 1. The daemon has the source, the board has the readings

`esp32_source.c` implements the four callbacks on Linux. The board only takes
the measurements the plan lists (FreeRTOS run-time stats, heap, ready tasks,
`esp_timer`) and sends them.

- Rejected: running `metrics.c` and `format.c` on the board and sending the
  finished line, as the plan sketched. `sysmon_source` needs cumulative CPU
  counters and the finished line only has a percentage. Raw counters also
  survive lost lines, because the next one still covers the gap.

### 2. One ASCII line per reading, with a CRC

`$SM1,...*CRC`, defined in `src/frame.h`. The file is compiled into both ends.

- ASCII because UART0 also carries the ROM boot log, and a line can be read
  in any terminal. `$` never occurs inside a frame, so finding the next one
  is always enough to resynchronise.
- Rejected: binary frames (COBS, protobuf). They save about 40 bytes twice a
  second and cost readability.

### 3. The serial port is part of the `ppoll()` loop

The daemon takes frames in as they arrive and samples from the newest one.
Callbacks never wait for the board.

- Rejected: reading the port only when a sample is due. At long intervals the
  kernel's buffer fills up and then holds the oldest frames, not the newest.
- A frame older than 5 s is an error, not a reading. A lost link is
  retried at each sample.

### 4. Wrap-around and late idle counters are handled on the board

FreeRTOS counters are 32-bit microseconds and wrap every 71.6 minutes. The
daemon could miss a wrap while the link is down; the board never does.
`cpu_track.c` extends the counters to 64 bits. It has no ESP-IDF
headers, so host tests cover it.

### 5. Two simulated boards

- `tests/esp32_sim.c` on a pseudo-terminal: runs in every `ctest`, gives
  exact expected values, and can be unplugged.
- The real firmware in Espressif's QEMU, in one CI job: slower and needs
  ESP-IDF, but proves the part the first cannot, that the image builds,
  boots and really reads FreeRTOS.

## Consequences

- The three load fields carry one momentary number.
- `sysmon_snapshot` is unchanged, so temperature and other sensors are not
  transported. Adding them means a new frame version (`SM2`).
- The packaged systemd unit still blocks device access. Using a board there
  takes the drop-in shown in the README.
- QEMU does not model the USB-serial chip or the reset wiring of a dev board.
  Those need a check on real hardware.
