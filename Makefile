# Convenience wrapper around CMake so `make`, `make test` just work.
# The real build description is CMakeLists.txt.
BUILD ?= build
TYPE  ?= Debug

.PHONY: all test asan tidy format format-check valgrind cppcheck coverage \
        fuzz bench overhead package clean

# Everything clang-format owns, the firmware included.
FORMAT_FILES = src/*.c src/*.h tests/*.c tests/*.h bench/*.c \
               firmware/esp32/main/*.c firmware/esp32/main/*.h

all:
	cmake -S . -B $(BUILD) -DCMAKE_BUILD_TYPE=$(TYPE)
	cmake --build $(BUILD) -j

test: all
	ctest --test-dir $(BUILD) --output-on-failure

# AddressSanitizer + UndefinedBehaviorSanitizer build and test run.
asan:
	cmake -S . -B build-asan -DCMAKE_BUILD_TYPE=Debug -DSYSMON_SANITIZE=ON
	cmake --build build-asan -j
	ctest --test-dir build-asan --output-on-failure

tidy: all
	clang-tidy -p $(BUILD) src/*.c bench/*.c firmware/esp32/main/cpu_track.c

format:
	clang-format -i $(FORMAT_FILES)

format-check:
	clang-format --dry-run --Werror $(FORMAT_FILES)

# Valgrind cannot run sanitizer builds, so it gets its own build dir.
valgrind:
	cmake -S . -B build-valgrind -DCMAKE_BUILD_TYPE=Debug -DSYSMON_SANITIZE=OFF
	cmake --build build-valgrind -j
	for t in build-valgrind/test_*; do \
	  valgrind --error-exitcode=1 --leak-check=full -q $$t >/dev/null || exit 1; \
	done
	valgrind --error-exitcode=1 --leak-check=full -q \
	  build-valgrind/sysmond --no-socket --count 2 --interval 1 >/dev/null

# cppcheck: a second static analyzer with different heuristics.
# constParameterCallback is suppressed because the source vtable takes a
# non-const ctx on purpose: real sources (and the test fake) mutate state.
cppcheck:
	cppcheck --enable=warning,style,performance,portability --std=c11 \
	  --error-exitcode=1 --inline-suppr --suppress=missingIncludeSystem \
	  --suppress=constParameterCallback -DFIXTURES_DIR='"tests/fixtures"' \
	  -I src -I firmware/esp32/main src tests bench \
	  firmware/esp32/main/cpu_track.c

# Line and branch coverage of src/ from the whole test suite (gcovr).
# Fails if line coverage drops under COVERAGE_MIN percent.
COVERAGE_MIN ?= 88
coverage:
	cmake -S . -B build-cov -DCMAKE_BUILD_TYPE=Debug -DSYSMON_COVERAGE=ON
	cmake --build build-cov -j
	ctest --test-dir build-cov --output-on-failure
	gcovr -r . --filter src/ --print-summary --txt \
	  --fail-under-line $(COVERAGE_MIN) build-cov

# Coverage-guided fuzzing of the parsers. Needs clang + libclang-rt.
FUZZ_SECONDS ?= 60
fuzz:
	CC=clang cmake -S . -B build-fuzz -DCMAKE_BUILD_TYPE=Debug -DSYSMON_FUZZ=ON
	cmake --build build-fuzz -j --target fuzz_parse fuzz_frame
	mkdir -p build-fuzz/corpus && cp tests/fuzz_corpus/* build-fuzz/corpus/
	build-fuzz/fuzz_parse -max_total_time=$(FUZZ_SECONDS) -max_len=4096 \
	  -artifact_prefix=build-fuzz/ build-fuzz/corpus
	mkdir -p build-fuzz/corpus_frame
	cp tests/fuzz_corpus_frame/* build-fuzz/corpus_frame/
	build-fuzz/fuzz_frame -max_total_time=$(FUZZ_SECONDS) -max_len=512 \
	  -artifact_prefix=build-fuzz/ build-fuzz/corpus_frame

# Micro-benchmarks (Release) and the running daemon's CPU and memory cost.
bench:
	cmake -S . -B build-rel -DCMAKE_BUILD_TYPE=Release
	cmake --build build-rel -j
	build-rel/sysmon_bench

OVERHEAD_SECONDS ?= 60
overhead: bench
	bench/overhead.sh build-rel/sysmond $(OVERHEAD_SECONDS)

# .deb and .tar.gz in build-pkg/ (install prefix /usr).
package:
	cmake -S . -B build-pkg -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
	cmake --build build-pkg -j
	cd build-pkg && cpack

clean:
	rm -rf build build-*
