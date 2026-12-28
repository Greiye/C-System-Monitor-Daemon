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
option(SYSMON_HARDEN   "Compiler and linker hardening flags"  ON)
option(SYSMON_COVERAGE "Build with gcov instrumentation"      OFF)
option(SYSMON_FUZZ     "Build the libFuzzer target (clang)"   OFF)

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

# Hardening, the same set distributions use for system daemons:
#   _FORTIFY_SOURCE=3       bounds-checked memcpy/snprintf/read where the
#                           size is known at compile time (needs -O)
#   stack-protector-strong  canaries on functions with local arrays
#   stack-clash-protection  no jumping over the guard page with a big frame
#   cf-protection           Intel CET shadow stack / indirect branch tracking
#   PIE + full RELRO + BIND_NOW + noexecstack  ASLR for the binary itself,
#                           read-only GOT, no executable stack
# CI checks the result with readelf (see the package job).
include(CheckCCompilerFlag)
if(SYSMON_HARDEN AND NOT SYSMON_SANITIZE AND NOT SYSMON_FUZZ)
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
    include(CheckPIESupported)
    check_pie_supported()
    # Ubuntu's GCC already defines _FORTIFY_SOURCE; undefine first so the
    # redefinition is not a warning (and with -Werror, an error).
    add_compile_options(
        "$<$<NOT:$<CONFIG:Debug>>:-U_FORTIFY_SOURCE;-D_FORTIFY_SOURCE=3>"
        -fstack-protector-strong)
    foreach(flag -fstack-clash-protection -fcf-protection)
        string(MAKE_C_IDENTIFIER "HAVE${flag}" var)
        check_c_compiler_flag(${flag} ${var})
        if(${var})
            add_compile_options(${flag})
        endif()
    endforeach()
    add_link_options(-Wl,-z,relro -Wl,-z,now -Wl,-z,noexecstack)
endif()

if(SYSMON_COVERAGE)
    add_compile_options(--coverage -O0)
    add_link_options(--coverage)
endif()

if(SYSMON_SANITIZE)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer
                        -fno-sanitize-recover=all)
    add_link_options(-fsanitize=address,undefined)
endif()

# Portable core: no sockets, no signals. This is what an ESP32 port reuses.
add_library(sysmon_core STATIC
    src/parse.c src/metrics.c src/format.c src/proc_source.c src/config.c
    src/frame.c src/esp32_source.c)
target_include_directories(sysmon_core PUBLIC src)

# Linux daemon pieces.
add_executable(sysmond src/sysmond.c src/server.c src/notify.c)
target_link_libraries(sysmond PRIVATE sysmon_core)

add_executable(sysmonctl src/sysmonctl.c)
target_link_libraries(sysmonctl PRIVATE sysmon_core)

# Benchmarks (not installed). See bench/bench.c and README "Benchmarks".
add_executable(sysmon_bench bench/bench.c)
target_link_libraries(sysmon_bench PRIVATE sysmon_core)

# ---- install ---------------------------------------------------------------
include(GNUInstallDirs)
# systemd looks in both /usr/lib/systemd/system and
# /usr/local/lib/systemd/system, so a path under the prefix works for the
# .deb (prefix /usr) and for "cmake --install" (prefix /usr/local) alike.
# Relative on purpose: an absolute DESTINATION bypasses CPack's staging
# directory, so the TGZ generator would try to write into the real /usr.
set(SYSMON_SYSTEMD_UNITDIR "lib/systemd/system"
    CACHE STRING "sysmon.service directory, relative to the install prefix")
# The unit's ExecStart must name the installed binary, so it is generated.
set(SYSMON_FULL_BINDIR "${CMAKE_INSTALL_FULL_BINDIR}")
configure_file(systemd/sysmon.service.in sysmon.service @ONLY)

install(TARGETS sysmond sysmonctl RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/sysmon.service
        DESTINATION ${SYSMON_SYSTEMD_UNITDIR})
install(FILES docs/man/sysmond.8 DESTINATION ${CMAKE_INSTALL_MANDIR}/man8)
install(FILES docs/man/sysmonctl.1 DESTINATION ${CMAKE_INSTALL_MANDIR}/man1)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DOCDIR} RENAME copyright)

# ---- packaging: cpack -G DEB / TGZ ----------------------------------------
# Build with:  make package   (Release, prefix /usr, then cpack)
set(CPACK_PACKAGE_NAME "sysmon-c")
set(CPACK_PACKAGE_VENDOR "Greiye")
# Maintainer is a name only; add an address here if you want one in the .deb.
set(CPACK_PACKAGE_CONTACT "Greiye")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY
    "Small /proc system monitor daemon with a Unix socket and systemd notify")
set(CPACK_PACKAGE_HOMEPAGE_URL
    "https://github.com/Greiye/C-System-Monitor-Daemon")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
set(CPACK_GENERATOR "DEB;TGZ")
set(CPACK_STRIP_FILES ON)
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT) # sysmon-c_0.1.0_amd64.deb
set(CPACK_DEBIAN_PACKAGE_SECTION "admin")
set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)   # libc version from dpkg-shlibdeps
set(CPACK_DEBIAN_PACKAGE_DEPENDS "systemd")
# postinst/prerm/postrm: reload systemd, stop and disable on removal.
set(CPACK_DEBIAN_PACKAGE_CONTROL_EXTRA
    "${CMAKE_CURRENT_SOURCE_DIR}/packaging/deb/postinst"
    "${CMAKE_CURRENT_SOURCE_DIR}/packaging/deb/prerm"
    "${CMAKE_CURRENT_SOURCE_DIR}/packaging/deb/postrm")
set(CPACK_DEBIAN_PACKAGE_CONTROL_STRICT_PERMISSION ON)
include(CPack)

# ---- tests ---------------------------------------------------------------
enable_testing()
set(FIXTURES ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures)

foreach(t parse metrics format proc_source config frame esp32_source)
    add_executable(test_${t} tests/test_${t}.c)
    target_link_libraries(test_${t} PRIVATE sysmon_core m)
    target_compile_definitions(test_${t} PRIVATE FIXTURES_DIR="${FIXTURES}")
    add_test(NAME ${t} COMMAND test_${t})
endforeach()

add_executable(test_server tests/test_server.c src/server.c)
target_include_directories(test_server PRIVATE src)
add_test(NAME server COMMAND test_server)

# Board side of the ESP32 source. cpu_track.c is firmware code without any
# ESP-IDF headers, so the host can test it and the simulated board can use it.
set(FIRMWARE ${CMAKE_CURRENT_SOURCE_DIR}/firmware/esp32/main)
add_executable(test_cpu_track tests/test_cpu_track.c ${FIRMWARE}/cpu_track.c)
target_include_directories(test_cpu_track PRIVATE ${FIRMWARE})
target_link_libraries(test_cpu_track PRIVATE m)
add_test(NAME cpu_track COMMAND test_cpu_track)

add_executable(esp32_sim tests/esp32_sim.c ${FIRMWARE}/cpu_track.c)
target_include_directories(esp32_sim PRIVATE ${FIRMWARE})
target_link_libraries(esp32_sim PRIVATE sysmon_core)
add_test(NAME esp32_integration
         COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tests/esp32_integration.sh
                 $<TARGET_FILE:sysmond> $<TARGET_FILE:sysmonctl>
                 $<TARGET_FILE:esp32_sim>)

# Fuzzing the parsers (clang -fsanitize=fuzzer). Run: make fuzz
if(SYSMON_FUZZ)
    add_executable(fuzz_parse tests/fuzz_parse.c src/parse.c src/format.c
                              src/metrics.c)
    add_executable(fuzz_frame tests/fuzz_frame.c src/frame.c)
    foreach(f fuzz_parse fuzz_frame)
        target_include_directories(${f} PRIVATE src)
        target_compile_options(${f} PRIVATE
            -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all -g)
        target_link_options(${f} PRIVATE -fsanitize=fuzzer,address,undefined)
        target_link_libraries(${f} PRIVATE m)
    endforeach()
endif()

add_test(NAME integration
         COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tests/integration.sh
                 $<TARGET_FILE:sysmond> $<TARGET_FILE:sysmonctl> ${FIXTURES})
