#ifndef ECZAS_TEST_CHECK_H
#define ECZAS_TEST_CHECK_H

#include <stdio.h>

static int checks_run;
static int checks_failed;

#define CHECK(cond)                                                          \
    do {                                                                     \
        checks_run++;                                                        \
        if (!(cond)) {                                                       \
            checks_failed++;                                                 \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                    \
    } while (0)

#define CHECK_EQ_INT(a, b)                                                   \
    do {                                                                     \
        long long _a = (long long)(a);                                       \
        long long _b = (long long)(b);                                       \
        checks_run++;                                                        \
        if (_a != _b) {                                                      \
            checks_failed++;                                                 \
            fprintf(stderr,                                                  \
                "FAIL %s:%d: %s == %s (%lld != %lld)\n",                     \
                __FILE__, __LINE__, #a, #b, _a, _b);                         \
        }                                                                    \
    } while (0)

#define CHECK_NEAR(a, b, eps)                                                \
    do {                                                                     \
        double _a = (double)(a);                                             \
        double _b = (double)(b);                                             \
        double _e = (double)(eps);                                           \
        checks_run++;                                                        \
        if (!(_a <= _b + _e && _b <= _a + _e)) {                             \
            checks_failed++;                                                 \
            fprintf(stderr,                                                  \
                "FAIL %s:%d: |%s - %s| <= %s (%g vs %g, eps %g)\n",          \
                __FILE__, __LINE__, #a, #b, #eps, _a, _b, _e);               \
        }                                                                    \
    } while (0)

static int check_summary(const char *name)
{
    if (checks_failed) {
        fprintf(stderr, "%s: %d/%d checks failed\n",
            name, checks_failed, checks_run);
        return 1;
    }
    printf("%s: %d checks passed\n", name, checks_run);
    return 0;
}

#endif
