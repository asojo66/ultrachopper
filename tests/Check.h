#pragma once

#include <cmath>
#include <cstdio>

/** A minimal test helper: prints every check and counts the ones that fail. */
inline int failures = 0;

inline void check (bool ok, const char* what)
{
    std::printf ("%s  %s\n", ok ? "  ok " : " FAIL", what);
    failures += ok ? 0 : 1;
}

inline void checkNear (double actual, double expected, double tolerance, const char* what)
{
    const auto ok = std::abs (actual - expected) <= tolerance;
    std::printf ("%s  %s: %.4f (expected %.4f +- %.4f)\n", ok ? "  ok " : " FAIL", what, actual, expected, tolerance);
    failures += ok ? 0 : 1;
}
