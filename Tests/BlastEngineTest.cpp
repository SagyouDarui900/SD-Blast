// SD-Blast BlastEngine tests (plain C++, no JUCE dependency).
// Covers: macro targets, compressor mapping, silence, null test
// (Mix 0%), sub-protect (50 Hz, Hard 100%), low mono, safety
// ceiling, Auto-Gain accuracy, non-finite input guard.
#include "BlastEngine.h"
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <vector>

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
constexpr double kSampleRate = 44100.0;
constexpr int kBlock = 512;

void checkNear(float actual, float expected, float tol, const char* what)
{
    if (std::abs(actual - expected) > tol)
    {
        std::cerr << "FAILED: " << what << " actual=" << actual
                  << " expected=" << expected << " tol=" << tol << std::endl;
        std::exit(1);
    }
}

float peakOf(const std::vector<float>& l, const std::vector<float>& r)
{
    float p = 0.0f;
    for (size_t i = 0; i < l.size(); ++i)
        p = std::max(p, std::max(std::abs(l[i]), std::abs(r[i])));
    return p;
}

float rmsOf(const std::vector<float>& l, const std::vector<float>& r)
{
    double s = 0.0;
    for (size_t i = 0; i < l.size(); ++i)
        s += 0.5 * (static_cast<double>(l[i]) * l[i] + static_cast<double>(r[i]) * r[i]);
    return static_cast<float>(std::sqrt(s / static_cast<double>(l.size())));
}

void fillSine(std::vector<float>& l, std::vector<float>& r, float amp, double freq)
{
    for (size_t i = 0; i < l.size(); ++i)
    {
        const float v = amp * static_cast<float>(
            std::sin(2.0 * 3.141592653589793 * freq * static_cast<double>(i) / kSampleRate));
        l[i] = v;
        r[i] = v;
    }
}

sdblast::BlastSettings baseSettings()
{
    sdblast::BlastSettings s;
    s.autoGain = false;
    s.subProtect = false;
    s.lowMono = false;
    s.warmDrive = 0.0f;
    s.hardDrive = 0.0f;
    s.compAmount = 0.0f;
    s.lpfCutoffHz = 20000.0f;
    s.safetyCeiling = 0;
    s.mix = 100.0f;
    return s;
}

void testMacroTargets()
{
    const auto warm = sdblast::macroTargets(0);
    checkNear(warm.warm, 100.0f, 0.01f, "Warm macro warm");
    checkNear(warm.hard, 0.0f, 0.01f, "Warm macro hard");
    checkNear(warm.comp, 35.0f, 0.01f, "Warm macro comp");
    const auto punch = sdblast::macroTargets(1);
    checkNear(punch.warm, 50.0f, 0.01f, "Punch macro warm");
    checkNear(punch.hard, 40.0f, 0.01f, "Punch macro hard");
    checkNear(punch.comp, 60.0f, 0.01f, "Punch macro comp");
    const auto bright = sdblast::macroTargets(2);
    checkNear(bright.warm, 30.0f, 0.01f, "Bright macro warm");
    checkNear(bright.hard, 50.0f, 0.01f, "Bright macro hard");
    checkNear(bright.comp, 40.0f, 0.01f, "Bright macro comp");
    const auto hard = sdblast::macroTargets(3);
    checkNear(hard.warm, 50.0f, 0.01f, "Hard macro warm");
    checkNear(hard.hard, 80.0f, 0.01f, "Hard macro hard");
    checkNear(hard.comp, 60.0f, 0.01f, "Hard macro comp");
    std::cout << "  [OK] macro targets per character (spec 5.1)\n";
}

// Goertzel magnitude at frequency f over n samples (44.1 kHz).
double goertzelMag(const std::vector<float>& v, double freq, int n)
{
    const double w = 2.0 * 3.141592653589793 * freq / kSampleRate;
    const double cw = std::cos(w);
    double s1 = 0.0, s2 = 0.0;
    for (int i = 0; i < n; ++i)
    {
        const double s0 = static_cast<double>(v[i]) + 2.0 * cw * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    const double re = s1 - s2 * cw, im = s2 * std::sin(w);
    return std::sqrt(re * re + im * im) * 2.0 / n;
}

// THD (%) of the steady-state output for a sine input, harmonics 2..10.
// The analysis block holds a whole number of cycles and is processed
// in 512-sample chunks so the engine block-size guard never trips.
double measureThd(sdblast::BlastSettings s, double freq, float amp)
{
    const int cycles = 16;
    const int n = static_cast<int>(std::lround(cycles * kSampleRate / freq));
    sdblast::BlastEngine eng;
    eng.prepare(kSampleRate, kBlock);
    eng.setSettings(s);
    std::vector<float> buf(static_cast<size_t>(n)), bufR(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i)
    {
        const float v = amp * static_cast<float>(
            std::sin(2.0 * 3.141592653589793 * freq * static_cast<double>(i) / kSampleRate));
        buf[static_cast<size_t>(i)] = v;
        bufR[static_cast<size_t>(i)] = v;
    }
    for (int b = 0; b < 40; ++b)
        for (int off = 0; off < n; off += kBlock)
            eng.process(buf.data() + off, bufR.data() + off, std::min(kBlock, n - off));
    const double fund = goertzelMag(buf, freq, n);
    double harmSq = 0.0;
    for (int h = 2; h <= 10; ++h)
        harmSq += std::pow(goertzelMag(buf, freq * h, n), 2);
    return std::sqrt(harmSq) / fund * 100.0;
}

void testPreDriveAndLowWarm()
{
    // (a) Macro 100% Hard must be far hotter than before the redesign
    // (old: THD 4.44% at 1 kHz, amp 0.5). Measured after: 41.89%.
    {
        const auto t = sdblast::macroTargets(3);
        auto s = baseSettings();
        s.macro = 100.0f;
        s.warmDrive = t.warm;
        s.hardDrive = t.hard;
        s.compAmount = t.comp;
        s.subProtect = true;
        const double thd = measureThd(s, 1000.0, 0.5f);
        std::cout << "  Macro 100% Hard THD 1 kHz: " << thd << "% (was 4.44%)\n";
        CHECK(thd > 20.0);
    }
    // (a2) Macro 100% Warm: measured 31.75% (was 9.38%).
    {
        const auto t = sdblast::macroTargets(0);
        auto s = baseSettings();
        s.macro = 100.0f;
        s.warmDrive = t.warm;
        s.hardDrive = t.hard;
        s.compAmount = t.comp;
        s.subProtect = true;
        const double thd = measureThd(s, 1000.0, 0.5f);
        std::cout << "  Macro 100% Warm THD 1 kHz: " << thd << "% (was 9.38%)\n";
        CHECK(thd > 20.0);
    }
    // (b) 100 Hz, Warm 100% + Hard 100%, Sub Protect ON: the low band
    // now gets 50% Warm, so THD rises from 7.24% (measured 10.12%).
    {
        auto s = baseSettings();
        s.macro = 0.0f;
        s.warmDrive = 100.0f;
        s.hardDrive = 100.0f;
        s.subProtect = true;
        s.subBypassHz = 90.0f;
        const double thd = measureThd(s, 100.0, 0.5f);
        std::cout << "  100 Hz W100+H100 Sub ON THD: " << thd << "% (was 7.24%)\n";
        CHECK(thd > 8.0);
    }
    // (b2) 50 Hz, same settings: the kick fundamental itself is now
    // saturated by the low-band Warm (measured 52.95%).
    {
        auto s = baseSettings();
        s.macro = 0.0f;
        s.warmDrive = 100.0f;
        s.hardDrive = 100.0f;
        s.subProtect = true;
        s.subBypassHz = 90.0f;
        const double thd = measureThd(s, 50.0, 0.5f);
        std::cout << "  50 Hz W100+H100 Sub ON THD: " << thd << "%\n";
        CHECK(thd > 30.0);
    }
    std::cout << "  [OK] Macro pre-drive + low-band Warm (gabber redesign)\n";
}

void testCompParams()
{
    const auto p0 = sdblast::compParams(0.0f, false);
    checkNear(p0.ratio, 1.0f, 0.01f, "comp 0% ratio");
    checkNear(p0.thresholdDb, 0.0f, 0.01f, "comp 0% threshold");
    checkNear(p0.attackMs, 10.0f, 0.01f, "comp 0% attack");
    const auto p50 = sdblast::compParams(50.0f, false);
    checkNear(p50.ratio, 4.0f, 0.01f, "comp 50% ratio");
    checkNear(p50.thresholdDb, -12.0f, 0.01f, "comp 50% threshold");
    const auto p100 = sdblast::compParams(100.0f, false);
    checkNear(p100.ratio, 8.0f, 0.01f, "comp 100% ratio");
    checkNear(p100.thresholdDb, -24.0f, 0.01f, "comp 100% threshold");
    checkNear(p100.attackMs, 5.0f, 0.01f, "comp 100% attack");
    const auto pThick = sdblast::compParams(100.0f, true);
    checkNear(pThick.ratio, 12.0f, 0.01f, "Thick ratio x1.5");
    checkNear(pThick.thresholdDb, -30.0f, 0.01f, "Thick threshold -6 dB");
    checkNear(pThick.releaseMs, 250.0f, 0.01f, "Thick release 250 ms");
    std::cout << "  [OK] compressor mapping incl. Thick (spec 5.4)\n";
}

void testSilence()
{
    sdblast::BlastEngine eng;
    eng.prepare(kSampleRate, kBlock);
    auto s = baseSettings();
    s.warmDrive = 100.0f;
    s.hardDrive = 100.0f;
    s.compAmount = 100.0f;
    eng.setSettings(s);
    std::vector<float> l(kBlock, 0.0f), r(kBlock, 0.0f);
    for (int b = 0; b < 4; ++b)
        eng.process(l.data(), r.data(), kBlock);
    CHECK(peakOf(l, r) == 0.0f);
    CHECK(std::isfinite(eng.getGainReductionDb()));
    std::cout << "  [OK] silence stays silent\n";
}

void testNullMixZero()
{
    // Mix 0% must return the input unchanged, even with both drives
    // at 100% and the compressor at 100%.
    sdblast::BlastEngine eng;
    eng.prepare(kSampleRate, kBlock);
    auto s = baseSettings();
    s.warmDrive = 100.0f;
    s.hardDrive = 100.0f;
    s.compAmount = 100.0f;
    s.subProtect = true;
    s.mix = 0.0f;
    eng.setSettings(s);
    std::vector<float> l(kBlock), r(kBlock);
    fillSine(l, r, 0.5f, 1000.0);
    const std::vector<float> origL = l, origR = r;
    eng.process(l.data(), r.data(), kBlock);
    float maxDiff = 0.0f;
    for (int i = 0; i < kBlock; ++i)
        maxDiff = std::max(maxDiff, std::max(std::abs(l[i] - origL[i]), std::abs(r[i] - origR[i])));
    std::cout << "  Mix 0% max residual: " << maxDiff << " ("
              << 20.0f * std::log10(std::max(maxDiff, 1e-9f)) << " dBFS)\n";
    CHECK(maxDiff < 3.16e-5f); // -90 dBFS
    std::cout << "  [OK] null test at Mix 0% (residual below -90 dBFS)\n";
}

void testSubProtect()
{
    // 50 Hz sine, Hard 100%: with Sub Protect on, the low band
    // bypasses the clipper, so the peak stays near 0.5. With it off,
    // the sine is hard-clipped to ~0.3 (positive) / ~0.225 (negative).
    sdblast::BlastEngine eng;
    eng.prepare(kSampleRate, kBlock);
    auto s = baseSettings();
    s.hardDrive = 100.0f;
    s.subProtect = true;
    s.subBypassHz = 90.0f;
    eng.setSettings(s);
    std::vector<float> l(kBlock), r(kBlock);
    float peakOn = 0.0f;
    double phase = 0.0;
    for (int b = 0; b < 8; ++b)
    {
        for (int i = 0; i < kBlock; ++i)
        {
            const float v = 0.5f * static_cast<float>(std::sin(phase));
            l[i] = v;
            r[i] = v;
            phase += 2.0 * 3.141592653589793 * 50.0 / kSampleRate;
        }
        eng.process(l.data(), r.data(), kBlock);
        if (b >= 4)
            peakOn = std::max(peakOn, peakOf(l, r));
    }
    std::cout << "  Sub Protect ON, 50 Hz Hard 100%: peak " << peakOn << "\n";
    CHECK(peakOn > 0.45f);

    sdblast::BlastEngine eng2;
    eng2.prepare(kSampleRate, kBlock);
    s.subProtect = false;
    eng2.setSettings(s);
    float peakOff = 0.0f;
    phase = 0.0;
    for (int b = 0; b < 8; ++b)
    {
        for (int i = 0; i < kBlock; ++i)
        {
            const float v = 0.5f * static_cast<float>(std::sin(phase));
            l[i] = v;
            r[i] = v;
            phase += 2.0 * 3.141592653589793 * 50.0 / kSampleRate;
        }
        eng2.process(l.data(), r.data(), kBlock);
        if (b >= 4)
            peakOff = std::max(peakOff, peakOf(l, r));
    }
    std::cout << "  Sub Protect OFF, 50 Hz Hard 100%: peak " << peakOff << "\n";
    CHECK(peakOff < 0.35f);
    CHECK(peakOn - peakOff > 0.1f);
    std::cout << "  [OK] sub-protect (On/Off difference at 50 Hz)\n";
}

void testLowMono()
{
    // Opposite-phase 50 Hz sines: with Low Mono on, the low band
    // averages to ~0, so the output nearly disappears.
    sdblast::BlastEngine eng;
    eng.prepare(kSampleRate, kBlock);
    auto s = baseSettings();
    s.lowMono = true;
    eng.setSettings(s);
    std::vector<float> l(kBlock), r(kBlock);
    float peakOn = 0.0f;
    double phase = 0.0;
    for (int b = 0; b < 8; ++b)
    {
        // Continuous phase across blocks: a restarted sine would put a
        // step at every block boundary, which the high-pass would pass
        // as a transient and pollute the measurement.
        for (int i = 0; i < kBlock; ++i)
        {
            const float v = 0.5f * static_cast<float>(std::sin(phase));
            l[i] = v;
            r[i] = -v;
            phase += 2.0 * 3.141592653589793 * 50.0 / kSampleRate;
        }
        eng.process(l.data(), r.data(), kBlock);
        if (b >= 4)
            peakOn = std::max(peakOn, peakOf(l, r));
    }
    std::cout << "  Low Mono ON, opposite-phase 50 Hz: peak " << peakOn << "\n";
    CHECK(peakOn < 0.08f);
    std::cout << "  [OK] low mono (140 Hz)\n";
}

void testCeiling()
{
    sdblast::BlastEngine eng;
    eng.prepare(kSampleRate, kBlock);
    auto s = baseSettings();
    s.safetyCeiling = 1;
    eng.setSettings(s);
    std::vector<float> l(kBlock), r(kBlock);
    float maxOut = 0.0f;
    for (int b = 0; b < 8; ++b)
    {
        fillSine(l, r, 2.0f, 1000.0);
        eng.process(l.data(), r.data(), kBlock);
        maxOut = std::max(maxOut, peakOf(l, r));
    }
    const float ceilingLin = std::pow(10.0f, -0.2f / 20.0f);
    std::cout << "  safety ceiling: max out " << maxOut << ", ceiling " << ceilingLin << "\n";
    CHECK(maxOut <= ceilingLin * 1.001f);
    std::cout << "  [OK] safety ceiling -0.2 dBFS\n";
}

void testAutoGain()
{
    // A quiet sine driven hard by Warm must come back at nearly the
    // same RMS when Auto-Gain is on (target: within +/-1.5 dB).
    sdblast::BlastEngine eng;
    eng.prepare(kSampleRate, kBlock);
    auto s = baseSettings();
    s.warmDrive = 100.0f;
    s.autoGain = true;
    s.mix = 100.0f;
    eng.setSettings(s);
    std::vector<float> l(kBlock), r(kBlock);
    float inRms = 0.0f, outRms = 0.0f;
    // ~3 seconds to let the 400 ms RMS window and the slew limit settle.
    for (int b = 0; b < 260; ++b)
    {
        fillSine(l, r, 0.1f, 440.0);
        inRms = rmsOf(l, r);
        eng.process(l.data(), r.data(), kBlock);
        if (b >= 250)
            outRms = rmsOf(l, r);
    }
    const float diffDb = 20.0f * std::log10(outRms / inRms);
    std::cout << "  Auto-Gain: in RMS " << inRms << ", out RMS " << outRms
              << ", diff " << diffDb << " dB (target +/-1.5 dB)\n";
    CHECK(std::abs(diffDb) <= 1.5f);
    std::cout << "  [OK] Auto-Gain accuracy\n";
}

void testNonFiniteInput()
{
    sdblast::BlastEngine eng;
    eng.prepare(kSampleRate, kBlock);
    auto s = baseSettings();
    s.warmDrive = 50.0f;
    eng.setSettings(s);
    std::vector<float> l(kBlock, 0.5f), r(kBlock, 0.5f);
    l[10] = std::numeric_limits<float>::quiet_NaN();
    r[100] = std::numeric_limits<float>::quiet_NaN();
    l[200] = std::numeric_limits<float>::infinity();
    eng.process(l.data(), r.data(), kBlock);
    for (int i = 0; i < kBlock; ++i)
    {
        CHECK(std::isfinite(l[i]));
        CHECK(std::isfinite(r[i]));
    }
    checkNear(l[10], 0.0f, 0.01f, "NaN input silenced");
    std::cout << "  [OK] non-finite input guard\n";
}
void testSmoothLowDriveAndCharacterTone()
{
    // 1. Warm 1% must stay close to the dry input (no 0% -> 1% discontinuity).
    {
        sdblast::BlastEngine eng;
        eng.prepare(kSampleRate, kBlock);
        auto s = baseSettings();
        s.warmDrive = 1.0f;
        eng.setSettings(s);
        std::vector<float> l(kBlock), r(kBlock);
        fillSine(l, r, 0.5f, 1000.0);
        const std::vector<float> origL = l;
        eng.process(l.data(), r.data(), kBlock);
        float maxDiff = 0.0f;
        for (int i = 0; i < kBlock; ++i)
            maxDiff = std::max(maxDiff, std::abs(l[i] - origL[i]));
        std::cout << "  Warm 1% max diff from dry: " << maxDiff << "\n";
        CHECK(maxDiff < 0.01f);
    }

    // 2. Hard 100% must saturate even a quiet -16 dBFS (0.15) signal.
    {
        auto s = baseSettings();
        s.macro = 0.0f;
        s.hardDrive = 100.0f;
        const double thd = measureThd(s, 1000.0, 0.15f);
        std::cout << "  Hard 100% at 0.15 amp THD: " << thd << "%\n";
        CHECK(thd > 10.0);
    }

    // 3. Character Bright must boost high frequencies relative to Warm.
    auto highBandRms = [](int character)
    {
        sdblast::BlastEngine eng;
        eng.prepare(kSampleRate, kBlock);
        auto s = baseSettings();
        s.character = character;
        s.warmDrive = 30.0f;
        eng.setSettings(s);
        std::vector<float> l(kBlock), r(kBlock);
        for (int b = 0; b < 8; ++b)
        {
            fillSine(l, r, 0.25f, 8000.0);
            eng.process(l.data(), r.data(), kBlock);
        }
        return rmsOf(l, r);
    };
    const float warmHi = highBandRms(0);
    const float brightHi = highBandRms(2);
    std::cout << "  8 kHz RMS Warm=" << warmHi << " Bright=" << brightHi << "\n";
    CHECK(brightHi > warmHi * 1.2f);
    std::cout << "  [OK] smooth low drive, quiet hard clip, character tone\n";
}
void testCeilingWithAutoGain()
{
    sdblast::BlastEngine eng;
    eng.prepare(kSampleRate, kBlock);
    auto s = baseSettings();
    s.autoGain = true;
    s.safetyCeiling = 1;
    s.inputDriveDb = -18.0f; // push Auto-Gain positive
    s.warmDrive = 50.0f;
    eng.setSettings(s);

    std::vector<float> l(kBlock), r(kBlock);
    for (int b = 0; b < 80; ++b)
    {
        fillSine(l, r, 0.5f, 1000.0);
        eng.process(l.data(), r.data(), kBlock);
    }
    CHECK(eng.getAutoGainDb() > 2.0f);

    // Sudden loud input while Auto-Gain is still positive must stay within ceiling.
    fillSine(l, r, 1.5f, 1000.0);
    eng.process(l.data(), r.data(), kBlock);
    const float ceilingLin = std::pow(10.0f, -0.2f / 20.0f);
    CHECK(peakOf(l, r) <= ceilingLin * 1.001f);
    std::cout << "  [OK] safety ceiling holds even with positive Auto-Gain\n";
}
void testParameterSmoothing()
{
    // A step change of Output (0 dB -> -20 dB) must ramp over
    // ~10 ms instead of stepping at the block boundary (zipper
    // noise), and must settle at the new value.
    sdblast::BlastEngine eng;
    eng.prepare(kSampleRate, kBlock);
    auto s = baseSettings();
    eng.setSettings(s);
    std::vector<float> l(kBlock, 0.5f), r(kBlock, 0.5f);
    eng.process(l.data(), r.data(), kBlock);
    checkNear(l[0], 0.5f, 0.001f, "output 0 dB before step");

    s.outputDb = -20.0f;
    eng.setSettings(s);
    std::fill(l.begin(), l.end(), 0.5f);
    std::fill(r.begin(), r.end(), 0.5f);
    eng.process(l.data(), r.data(), kBlock);
    // First sample after the step is still near the old gain...
    CHECK(l[0] > 0.45f);
    // ...and the gain falls monotonically through the block.
    CHECK(l[kBlock - 1] < l[0]);
    CHECK(l[kBlock - 1] > 0.05f);
    for (int b = 0; b < 40; ++b)
    {
        std::fill(l.begin(), l.end(), 0.5f);
        std::fill(r.begin(), r.end(), 0.5f);
        eng.process(l.data(), r.data(), kBlock);
    }
    checkNear(l[kBlock - 1], 0.05f, 0.001f, "output settles at -20 dB");
    std::cout << "  [OK] parameter smoothing (10 ms ramp, no block step)\n";
}
} // namespace

int main()
{
    std::cout << "Running BlastEngineTest...\n";
    testMacroTargets();
    testPreDriveAndLowWarm();
    testCompParams();
    testSilence();
    testNullMixZero();
    testSubProtect();
    testLowMono();
    testCeiling();
    testAutoGain();
    testNonFiniteInput();
    testSmoothLowDriveAndCharacterTone();
    testCeilingWithAutoGain();
    testParameterSmoothing();
    std::cout << "All BlastEngineTest checks PASSED.\n";
    return 0;
}
