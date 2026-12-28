/*
 * frame.h - the UART wire format between an ESP32 board and sysmond.
 *
 * One reading is one ASCII line, in the style of GPS (NMEA) sentences:
 *
 *   $SM1,busy_us,idle_us,mem_total,mem_free,ready_tasks,uptime_ms*CRC\n
 *   $SM1,125000,875000,327680,204800,2,1000*AB44\n
 *
 *   $      start marker. It never appears inside a frame, so a receiver
 *          that joins mid-line or sees boot messages can resynchronise.
 *   SM1    format name and version. Another version is rejected, not guessed.
 *   CRC    CRC-16/CCITT-FALSE of everything between '$' and '*', as four
 *          upper-case hex digits. A UART has no error detection of its own.
 *
 * Why raw counters and not the text from format.c? sysmon_source wants
 * cumulative CPU counters, and format.c only has the finished percentage.
 * Sending counters also means a lost frame costs nothing: the next one
 * still covers the whole time since the last sample.
 *
 * All numbers are unsigned integers, so the board needs no floating point.
 * The firmware and the daemon compile this same file, so the two ends cannot
 * drift apart. Plain C11: no heap, no POSIX, no global state.
 */
#ifndef SYSMON_FRAME_H
#define SYSMON_FRAME_H

#include <stddef.h>
#include <stdint.h>

/* Room for the longest possible frame plus its newline and NUL. */
#define SYSMON_FRAME_MAX 160

typedef struct {
    uint64_t busy_us;     /* CPU time spent in tasks, summed over cores   */
    uint64_t idle_us;     /* CPU time spent idle, summed over cores       */
    uint64_t mem_total;   /* heap size in bytes                           */
    uint64_t mem_free;    /* free heap in bytes, never above mem_total    */
    uint64_t ready_tasks; /* tasks running or ready to run                */
    uint64_t uptime_ms;   /* since boot                                   */
} sysmon_frame;

/* CRC-16/CCITT-FALSE: polynomial 0x1021, initial value 0xFFFF. */
uint16_t sysmon_crc16(const char *data, size_t len);

/*
 * Write one frame, including the trailing newline and a NUL.
 * Returns the length without the NUL, or -ENOSPC.
 */
int sysmon_frame_encode(const sysmon_frame *f, char *buf, size_t bufsize);

/*
 * Parse one NUL-terminated line that starts at '$'. A trailing "\n" or
 * "\r\n" is optional. Returns 0, -EBADMSG if the checksum does not match,
 * or -EINVAL if the line is not a valid frame. *out is only written on
 * success.
 */
int sysmon_frame_decode(const char *line, sysmon_frame *out);

#endif /* SYSMON_FRAME_H */
