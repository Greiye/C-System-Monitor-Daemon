/*
 * minitest.h - a deliberately tiny unit test "framework" (~60 lines).
 *
 * Why not Unity, CMocka or Check? They are fine, but a header you can read
 * in two minutes keeps the repo dependency-free and shows that a test
 * framework is just: run functions, count failures, return non-zero.
 *
 * Usage:
 *   TEST(adds_numbers) { CHECK_EQ_INT(2 + 2, 4); }
 *   int main(void) { RUN(adds_numbers); return minitest_report(); }
 *
 * A failed CHECK prints file:line and marks the test failed but keeps
 * going, so one run shows every broken expectation.
 */
#ifndef MINITEST_H
#define MINITEST_H

#include <math.h>
#include <stdio.h>
#include <string.h>

static int mt_tests_run = 0;
static int mt_tests_failed = 0;
static int mt_current_failed = 0;

#define TEST(name) static void test_##name(void)

#define RUN(name)                                                              \
    do {                                                                       \
        mt_current_failed = 0;                                                 \
        mt_tests_run++;                                                        \
        test_##name();                                                         \
        if (mt_current_failed)                                                 \
            mt_tests_failed++;                                                 \
        printf("%s %s\n", mt_current_failed ? "FAIL" : "ok  ", #name);         \
    } while (0)

#define MT_FAIL(...)                                                           \
    do {                                                                       \
        fprintf(stderr, "  %s:%d: ", __FILE__, __LINE__);                      \
        fprintf(stderr, __VA_ARGS__);                                          \
        fprintf(stderr, "\n");                                                 \
        mt_current_failed = 1;                                                 \
    } while (0)

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond))                                                           \
            MT_FAIL("CHECK(%s) failed", #cond);                                \
    } while (0)

#define CHECK_EQ_INT(a, b)                                                     \
    do {                                                                       \
        long long mt_a = (long long)(a), mt_b = (long long)(b);                \
        if (mt_a != mt_b)                                                      \
            MT_FAIL("%s == %s: got %lld, want %lld", #a, #b, mt_a, mt_b);      \
    } while (0)

#define CHECK_NEAR(a, b, eps)                                                  \
    do {                                                                       \
        double mt_a = (a), mt_b = (b);                                         \
        if (fabs(mt_a - mt_b) > (eps))                                         \
            MT_FAIL("%s ~= %s: got %f, want %f", #a, #b, mt_a, mt_b);          \
    } while (0)

#define CHECK_CONTAINS(haystack, needle)                                       \
    do {                                                                       \
        if (strstr((haystack), (needle)) == NULL)                              \
            MT_FAIL("'%s' does not contain '%s'", (haystack), (needle));       \
    } while (0)

static inline int minitest_report(void)
{
    printf("%d tests, %d failed\n", mt_tests_run, mt_tests_failed);
    return mt_tests_failed == 0 ? 0 : 1;
}

#endif /* MINITEST_H */
