# ESP32 firmware for sysmond

Sends the board's CPU counters, heap, ready tasks and uptime over UART0
(115200 baud, 8N1) every 500 ms, as the frames described in
[`src/frame.h`](../../src/frame.h). `sysmond --esp32 DEV` reads them.

| File | Role |
|------|------|
| `main/main.c` | UART setup and the 500 ms loop |
| `main/board.c` | The readings: FreeRTOS, heap and timer calls |
| `main/cpu_track.c` | 32-bit wrapping counters to 64-bit busy/idle time (tested on the host) |
| `../../src/frame.c` | Wire format, shared with the daemon |

## Flash a board

Needs [ESP-IDF](https://docs.espressif.com/projects/esp-idf/) 5.4; CI builds
with 5.4.2 for the original ESP32.

```sh
cd firmware/esp32
idf.py build
idf.py -p /dev/ttyUSB0 flash
sysmond --no-socket --esp32 /dev/ttyUSB0    # close "idf.py monitor" first
```

Only one program can read the port at a time.

## Without a board

```sh
idf_tools.py install qemu-xtensa && . "$IDF_PATH/export.sh"
idf.py build
(cd build && esptool.py --chip esp32 merge_bin --fill-flash-size 4MB -o flash.bin @flash_args)
./qemu_test.sh build/flash.bin ../../build/sysmond
```

This boots the same image in Espressif's QEMU and checks what the daemon
reads from it. CI does this on every pull request.
