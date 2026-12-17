#ifndef PENPLOTTER_TEST_FRAMEWORK_H
#define PENPLOTTER_TEST_FRAMEWORK_H

#include <math.h>
#include <stdio.h>
#include <string.h>

/**
 * @file test_framework.h
 * @brief Lightweight, dependency-free C unit test assertions and runner macros.
 */

static int g_tests_run = 0;
static int g_tests_failed = 0;
static int g_current_failed = 0;

#define ASSERT_TRUE(cond) \
    do { \
        if (!(cond)) { \
            fprintf(stderr, "  [FAIL] %s:%d: expected true: %s\n", __FILE__, __LINE__, #cond); \
            g_current_failed = 1; \
            return; \
        } \
    } while (0)

#define ASSERT_FALSE(cond) \
    do { \
        if ((cond)) { \
            fprintf(stderr, "  [FAIL] %s:%d: expected false: %s\n", __FILE__, __LINE__, #cond); \
            g_current_failed = 1; \
            return; \
        } \
    } while (0)

#define ASSERT_EQ_INT(expected, actual) \
    do { \
        long long _exp = (long long)(expected); \
        long long _act = (long long)(actual); \
        if (_exp != _act) { \
            fprintf(stderr, "  [FAIL] %s:%d: %s == %lld, expected %lld\n", \
                    __FILE__, __LINE__, #actual, _act, _exp); \
            g_current_failed = 1; \
            return; \
        } \
    } while (0)

#define ASSERT_EQ_STR(expected, actual) \
    do { \
        const char *_exp = (expected); \
        const char *_act = (actual); \
        if (_exp == NULL || _act == NULL) { \
            if (_exp != _act) { \
                fprintf(stderr, "  [FAIL] %s:%d: %s is %s, expected %s\n", \
                        __FILE__, __LINE__, #actual, \
                        _act ? _act : "NULL", _exp ? _exp : "NULL"); \
                g_current_failed = 1; \
                return; \
            } \
        } else if (strcmp(_exp, _act) != 0) { \
            fprintf(stderr, "  [FAIL] %s:%d: %s == \"%s\", expected \"%s\"\n", \
                    __FILE__, __LINE__, #actual, _act, _exp); \
            g_current_failed = 1; \
            return; \
        } \
    } while (0)

#define ASSERT_NEAR(expected, actual, eps) \
    do { \
        double _exp = (double)(expected); \
        double _act = (double)(actual); \
        double _eps = (double)(eps); \
        if (fabs(_exp - _act) > _eps) { \
            fprintf(stderr, "  [FAIL] %s:%d: %s == %.6f, expected %.6f (+/- %.6f)\n", \
                    __FILE__, __LINE__, #actual, _act, _exp, _eps); \
            g_current_failed = 1; \
            return; \
        } \
    } while (0)

#define ASSERT_NULL(ptr) \
    do { \
        if ((ptr) != NULL) { \
            fprintf(stderr, "  [FAIL] %s:%d: expected %s to be NULL\n", \
                    __FILE__, __LINE__, #ptr); \
            g_current_failed = 1; \
            return; \
        } \
    } while (0)

#define ASSERT_NOT_NULL(ptr) \
    do { \
        if ((ptr) == NULL) { \
            fprintf(stderr, "  [FAIL] %s:%d: expected %s to be non-NULL\n", \
                    __FILE__, __LINE__, #ptr); \
            g_current_failed = 1; \
            return; \
        } \
    } while (0)

#define RUN_TEST(fn) \
    do { \
        g_current_failed = 0; \
        g_tests_run++; \
        fn(); \
        if (g_current_failed) { \
            g_tests_failed++; \
            fprintf(stderr, "[FAIL] %s\n", #fn); \
        } else { \
            printf("[PASS] %s\n", #fn); \
        } \
    } while (0)

#define TEST_SUMMARY() \
    do { \
        printf("\nUnit test summary: %d/%d passed.\n", \
               g_tests_run - g_tests_failed, g_tests_run); \
        return (g_tests_failed == 0) ? 0 : 1; \
    } while (0)

#endif // PENPLOTTER_TEST_FRAMEWORK_H
