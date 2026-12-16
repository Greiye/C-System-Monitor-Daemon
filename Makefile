# Convenience wrapper around CMake so `make`, `make test` just work.
# The real build description is CMakeLists.txt.
BUILD ?= build
TYPE  ?= Debug

.PHONY: all test asan tidy format format-check valgrind cppcheck clean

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
	clang-tidy -p $(BUILD) src/*.c

format:
	clang-format -i src/*.c src/*.h tests/*.c tests/*.h

format-check:
	clang-format --dry-run --Werror src/*.c src/*.h tests/*.c tests/*.h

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
	  -I src src tests

clean:
	rm -rf build build-*
