#pragma once
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

static int g_failures = 0;
static int g_checks = 0;

#define CHECK(cond)                                                                 \
    do {                                                                            \
        ++g_checks;                                                                 \
        if (!(cond)) {                                                              \
            ++g_failures;                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
        }                                                                           \
    } while (0)

#define CHECK_NEAR(a, b, tol)                                                                          \
    do {                                                                                               \
        ++g_checks;                                                                                    \
        const double _a = (a), _b = (b);                                                               \
        if (std::fabs(_a - _b) > (tol)) {                                                              \
            ++g_failures;                                                                              \
            std::fprintf(stderr, "FAIL %s:%d: %s = %g, ожидалось %g\n", __FILE__, __LINE__, #a, _a, _b); \
        }                                                                                              \
    } while (0)

inline int testResult(const char* name) {
    std::printf("%s: %d проверок, ошибок %d\n", name, g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
