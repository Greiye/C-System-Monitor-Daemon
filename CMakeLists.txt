# sysmon-c build. Usage:
#   cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug -DSYSMON_SANITIZE=ON
#   cmake --build build && ctest --test-dir build --output-on-failure
cmake_minimum_required(VERSION 3.16)
project(sysmon-c VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)          # -std=c11, not gnu11
set(CMAKE_EXPORT_COMPILE_COMMANDS ON) # for clang-tidy

option(SYSMON_SANITIZE "Build with AddressSanitizer + UBSan" OFF)
option(SYSMON_WERROR   "Treat warnings as errors"            ON)

# Warnings: these catch most beginner and many expert mistakes.
set(SYSMON_WARNINGS
    -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion
    -Wstrict-prototypes -Wmissing-prototypes -Wformat=2 -Wvla
    -Wnull-dereference -Wundef)
if(SYSMON_WERROR)
    list(APPEND SYSMON_WARNINGS -Werror)
endif()

add_compile_definitions(_POSIX_C_SOURCE=200809L
                        SYSMON_VERSION="${PROJECT_VERSION}")
add_compile_options(${SYSMON_WARNINGS})

if(SYSMON_SANITIZE)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer
                        -fno-sanitize-recover=all)
    add_link_options(-fsanitize=address,undefined)
endif()

# Portable core: no sockets, no signals. This is what an ESP32 port reuses.
add_library(sysmon_core STATIC
    src/parse.c src/metrics.c src/format.c src/proc_source.c src/config.c)
target_include_directories(sysmon_core PUBLIC src)

# Linux daemon pieces.
add_executable(sysmond src/sysmond.c src/server.c src/notify.c)
target_link_libraries(sysmond PRIVATE sysmon_core)

add_executable(sysmonctl src/sysmonctl.c)
target_link_libraries(sysmonctl PRIVATE sysmon_core)

include(GNUInstallDirs)
install(TARGETS sysmond sysmonctl RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES systemd/sysmon.service DESTINATION lib/systemd/system)

# ---- tests ---------------------------------------------------------------
enable_testing()
set(FIXTURES ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures)

foreach(t parse metrics format proc_source config)
    add_executable(test_${t} tests/test_${t}.c)
    target_link_libraries(test_${t} PRIVATE sysmon_core m)
    target_compile_definitions(test_${t} PRIVATE FIXTURES_DIR="${FIXTURES}")
    add_test(NAME ${t} COMMAND test_${t})
endforeach()

add_executable(test_server tests/test_server.c src/server.c)
target_include_directories(test_server PRIVATE src)
add_test(NAME server COMMAND test_server)

add_test(NAME integration
         COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tests/integration.sh
                 $<TARGET_FILE:sysmond> $<TARGET_FILE:sysmonctl> ${FIXTURES})
