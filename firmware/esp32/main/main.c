/*
 * main.c - send one frame over UART0 every 500 ms, forever.
 *
 * UART0 is the port behind the USB connector of a dev board, so one cable
 * powers the board, flashes it and carries the frames.
 */
#include "driver/uart.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "board.h"
#include "frame.h"

#define PORT UART_NUM_0
enum { BAUD = 115200, PERIOD_MS = 500, RX_BUFFER = 256 };

void app_main(void)
{
    const uart_config_t config = {
        .baud_rate = BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    /* Nothing is received, but the driver insists on a receive buffer. No
     * transmit buffer: uart_write_bytes() waits until the line is queued. */
    ESP_ERROR_CHECK(uart_driver_install(PORT, RX_BUFFER, 0, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(PORT, &config));

    /* Fixed cadence: the delay counts from the previous wake-up, not from
     * now, like the monotonic deadline in sysmond's loop. */
    TickType_t wake = xTaskGetTickCount();
    for (;;) {
        sysmon_frame frame;
        char line[SYSMON_FRAME_MAX];
        int n = board_read(&frame);
        if (n == 0)
            n = sysmon_frame_encode(&frame, line, sizeof(line));
        if (n > 0)
            uart_write_bytes(PORT, line, (size_t)n);
        else
            ESP_LOGE("sysmon", "no reading: error %d", n);
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(PERIOD_MS));
    }
}
