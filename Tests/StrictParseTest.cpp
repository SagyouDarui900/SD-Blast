// SD-Blast StrictParse tests (plain C++, no JUCE dependency).
// Regression tests for the parseFreqValue() unit-less x1000 bug
// (review §3.1 / §3.3): a bare number is plain Hz, not kHz.
#include "StrictParse.h"
#include <cmath>
#include <cstdlib>
#include <iostream>

#define CHECK(cond)                                                                         \
    do                                                                                      \
    {                                                                                         \
        if (!(cond))                                                                        \
        {                                                                                     \
            std::cerr << "FAILED: " << #cond << " at line " << __LINE__ << std::endl;       \
            std::exit(1);                                                                   \
        }                                                                                     \
    } while (false)

namespace
{
constexpr double kFallback = -999.0;

void checkNear(double actual, double expected, double tol, const char* what)
{
    if (std::abs(actual - expected) > tol)
    {
        std::cerr << "FAILED: " << what << " actual=" << actual
                  << " expected=" << expected << " tol=" << tol << std::endl;
        std::exit(1);
    }
}

void testParseFreqValue()
{
    using sdblast::parseFreqValue;
    // Unit-less input is plain Hz (was x1000 before the fix:
    // "80" -> 80000, clamped to the 200 Hz SUB BYPASS ceiling).
    checkNear(parseFreqValue("80", kFallback), 80.0, 1e-9, "\"80\" is 80 Hz");
    checkNear(parseFreqValue("500", kFallback), 500.0, 1e-9, "\"500\" is 500 Hz");
    checkNear(parseFreqValue(" 500 ", kFallback), 500.0, 1e-9, "whitespace-trimmed \"500\"");
    // Suffixed input is unchanged.
    checkNear(parseFreqValue("1.5 kHz", kFallback), 1500.0, 1e-9, "\"1.5 kHz\" is 1500 Hz");
    checkNear(parseFreqValue("2k", kFallback), 2000.0, 1e-9, "\"2k\" is 2000 Hz");
    checkNear(parseFreqValue("2K", kFallback), 2000.0, 1e-9, "\"2K\" is 2000 Hz");
    checkNear(parseFreqValue("1kHz", kFallback), 1000.0, 1e-9, "\"1kHz\" is 1000 Hz");
    checkNear(parseFreqValue("1.5kHz", kFallback), 1500.0, 1e-9, "\"1.5kHz\" is 1500 Hz");
    checkNear(parseFreqValue("250Hz", kFallback), 250.0, 1e-9, "\"250Hz\" is 250 Hz");
    checkNear(parseFreqValue("80Hz", kFallback), 80.0, 1e-9, "\"80Hz\" is 80 Hz");
    // Invalid / empty input falls back to the current value.
    checkNear(parseFreqValue("abc", kFallback), kFallback, 1e-9, "\"abc\" falls back");
    checkNear(parseFreqValue("", kFallback), kFallback, 1e-9, "empty falls back");
    std::cout << "  [OK] parseFreqValue (unit-less Hz, kHz/k/Hz, fallback)\n";
}
} // namespace

int main()
{
    std::cout << "Running StrictParseTest...\n";
    testParseFreqValue();
    std::cout << "All StrictParseTest checks PASSED.\n";
    return 0;
}
