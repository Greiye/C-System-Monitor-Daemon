# frame.c is the daemon's own file: one wire format, compiled into both ends.
idf_component_register(
    SRCS main.c board.c cpu_track.c ../../../src/frame.c
    INCLUDE_DIRS . ../../../src
    PRIV_REQUIRES esp_driver_uart esp_timer heap)
