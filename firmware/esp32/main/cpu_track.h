/*
 * cpu_track.h - turn FreeRTOS run-time counters into the ever-growing
 * 64-bit busy/idle counters that the frame carries.
 *
 * Two properties of the FreeRTOS counters make this necessary:
 *   - They are 32-bit microseconds, so they wrap every 71.6 minutes.
 *   - A task's counter is only updated when the task is switched out, so an
 *     idle task's figure can lag by up to a tick and then catch up.
 *
 * No FreeRTOS headers here, so the host tests can compile it.
 */
#ifndef CPU_TRACK_H
#define CPU_TRACK_H

#include <stdint.h>

#define CPU_TRACK_MAX_CORES 2

/* Zero-initialise: all FreeRTOS counters start at 0 at boot. */
typedef struct {
    uint32_t prev_clock;
    uint32_t prev_idle[CPU_TRACK_MAX_CORES];
    uint64_t late_idle; /* idle time reported before its wall time passed */
    uint64_t busy_us;
    uint64_t idle_us;
} cpu_track;

/*
 * Add the time since the previous call. `clock` is the run-time clock and
 * idle[i] the run-time counter of core i's idle task, both in microseconds.
 * Call at least once per 71 minutes. cores is at most CPU_TRACK_MAX_CORES.
 */
void cpu_track_update(cpu_track *t, uint32_t clock, const uint32_t *idle,
                      unsigned cores);

#endif /* CPU_TRACK_H */
