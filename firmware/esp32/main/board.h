/*
 * board.h - read this chip's metrics from FreeRTOS and ESP-IDF.
 */
#ifndef BOARD_H
#define BOARD_H

#include "frame.h"

/*
 * Fill *out. Not reentrant (static buffers); call from one task only.
 * Returns 0, or -ENOSPC if there are more tasks than BOARD_MAX_TASKS.
 */
int board_read(sysmon_frame *out);

#endif /* BOARD_H */
