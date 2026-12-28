/*
 * board.c - the only file that asks the chip for numbers. See board.h.
 */
#include "board.h"

#include <errno.h>
#include <stdbool.h>

#include "cpu_track.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"

/* ESP-IDF itself starts fewer than ten tasks in this firmware. */
enum { BOARD_MAX_TASKS = 24 };

_Static_assert(portNUM_PROCESSORS <= CPU_TRACK_MAX_CORES,
               "raise CPU_TRACK_MAX_CORES");

int board_read(sysmon_frame *out)
{
    static TaskStatus_t tasks[BOARD_MAX_TASKS]; /* large: not on the stack */
    static cpu_track cpu;

    configRUN_TIME_COUNTER_TYPE clock = 0;
    UBaseType_t n = uxTaskGetSystemState(tasks, BOARD_MAX_TASKS, &clock);
    if (n == 0)
        return -ENOSPC;

    const TaskHandle_t self = xTaskGetCurrentTaskHandle();
    uint32_t idle[portNUM_PROCESSORS] = {0};
    uint32_t ready = 0;
    for (UBaseType_t i = 0; i < n; i++) {
        bool is_idle = false;
        for (int core = 0; core < portNUM_PROCESSORS; core++) {
            if (tasks[i].xHandle == xTaskGetIdleTaskHandleForCore(core)) {
                idle[core] = (uint32_t)tasks[i].ulRunTimeCounter;
                is_idle = true;
            }
        }
        /* Work waiting for a CPU. Not the idle tasks, which are always
         * ready, and not this task, which only runs to take the reading. */
        if (!is_idle && tasks[i].xHandle != self &&
            (tasks[i].eCurrentState == eReady ||
             tasks[i].eCurrentState == eRunning))
            ready++;
    }
    cpu_track_update(&cpu, (uint32_t)clock, idle, portNUM_PROCESSORS);

    *out = (sysmon_frame){
        .busy_us = cpu.busy_us,
        .idle_us = cpu.idle_us,
        .mem_total = heap_caps_get_total_size(MALLOC_CAP_DEFAULT),
        .mem_free = heap_caps_get_free_size(MALLOC_CAP_DEFAULT),
        .ready_tasks = ready,
        .uptime_ms = (uint64_t)esp_timer_get_time() / 1000,
    };
    return 0;
}
