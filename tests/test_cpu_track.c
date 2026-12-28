/*
 * test_cpu_track.c - the firmware's CPU accounting, run on the host.
 */
#include "cpu_track.h"
#include "minitest.h"

TEST(splits_time_between_busy_and_idle)
{
    cpu_track t = {0};
    const uint32_t idle[] = {900, 600};
    cpu_track_update(&t, 1000, idle, 2);
    /* Two cores for 1000 us are 2000 us of CPU time. */
    CHECK_EQ_INT(t.idle_us, 1500);
    CHECK_EQ_INT(t.busy_us, 500);
}

TEST(single_core)
{
    cpu_track t = {0};
    const uint32_t idle[] = {250};
    cpu_track_update(&t, 1000, idle, 1);
    CHECK_EQ_INT(t.idle_us, 250);
    CHECK_EQ_INT(t.busy_us, 750);
}

TEST(survives_32_bit_wrap)
{
    cpu_track t = {0};
    uint32_t idle[] = {UINT32_MAX - 99, UINT32_MAX - 299};
    cpu_track_update(&t, UINT32_MAX - 199, idle, 2);
    uint64_t busy = t.busy_us;
    uint64_t idle_before = t.idle_us;

    /* All three counters pass 2^32 during the next 1000 us. */
    idle[0] += 500;
    idle[1] += 700;
    cpu_track_update(&t, UINT32_MAX - 199 + 1000, idle, 2);
    CHECK_EQ_INT(t.idle_us - idle_before, 1200);
    CHECK_EQ_INT(t.busy_us - busy, 800);
}

TEST(late_idle_time_is_carried_not_lost)
{
    cpu_track t = {0};
    /* The idle task has not been switched out yet: it looks busy. */
    uint32_t idle[] = {900};
    cpu_track_update(&t, 1000, idle, 1);
    CHECK_EQ_INT(t.idle_us, 900);
    /* Now it catches up: 1100 us of idle in a 1000 us window. */
    idle[0] = 2000;
    cpu_track_update(&t, 2000, idle, 1);
    CHECK_EQ_INT(t.idle_us, 1900);
    CHECK_EQ_INT(t.busy_us, 100);
    /* The 100 us that did not fit are counted in the next window. */
    idle[0] = 2800;
    cpu_track_update(&t, 3000, idle, 1);
    CHECK_EQ_INT(t.idle_us, 2800);
    CHECK_EQ_INT(t.busy_us, 200);
}

TEST(no_time_passed_changes_nothing)
{
    cpu_track t = {0};
    const uint32_t idle[] = {900};
    cpu_track_update(&t, 1000, idle, 1);
    cpu_track_update(&t, 1000, idle, 1);
    CHECK_EQ_INT(t.idle_us, 900);
    CHECK_EQ_INT(t.busy_us, 100);
}

int main(void)
{
    RUN(splits_time_between_busy_and_idle);
    RUN(single_core);
    RUN(survives_32_bit_wrap);
    RUN(late_idle_time_is_carried_not_lost);
    RUN(no_time_passed_changes_nothing);
    return minitest_report();
}
