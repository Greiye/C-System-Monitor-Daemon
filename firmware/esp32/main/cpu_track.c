/*
 * cpu_track.c - see cpu_track.h.
 */
#include "cpu_track.h"

void cpu_track_update(cpu_track *t, uint32_t clock, const uint32_t *idle,
                      unsigned cores)
{
    /* Unsigned subtraction gives the right distance across a wrap. */
    uint64_t total = (uint64_t)(uint32_t)(clock - t->prev_clock) * cores;
    t->prev_clock = clock;

    uint64_t idle_now = t->late_idle;
    for (unsigned i = 0; i < cores; i++) {
        idle_now += (uint32_t)(idle[i] - t->prev_idle[i]);
        t->prev_idle[i] = idle[i];
    }

    /*
     * An idle task that catches up can report more time than has passed.
     * The daemon rejects such a sample as inconsistent, so hand over only
     * what fits and keep the rest for the next call.
     */
    t->late_idle = idle_now > total ? idle_now - total : 0;
    idle_now -= t->late_idle;

    t->idle_us += idle_now;
    t->busy_us += total - idle_now;
}
