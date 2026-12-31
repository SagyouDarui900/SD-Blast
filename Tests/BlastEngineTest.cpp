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

void testGrReleaseTimeConstant()
{
    // Review §3.2: the GR meter release is a 150 ms time constant, so
    // the fall time must not depend on block size or sample rate.
    // One time constant of audio (0.15 s = 6615 samples at 44.1 kHz)
    // leaves 1/e of the peak.
    checkNear(sdblast::grReleaseCoeff(6615, 44100.0), std::exp(-1.0f), 0.001f,
              "one tau of samples leaves 1/e");
    // Same total time split into small vs large blocks: 103 x 64
    // samples (6592) vs 13 x 512 samples (6656) must agree closely.
    float small = 1.0f, large = 1.0f;
    for (int i = 0; i < 103; ++i)
        small *= sdblast::grReleaseCoeff(64, 44100.0);
    for (int i = 0; i < 13; ++i)
        large *= sdblast::grReleaseCoeff(512, 44100.0);
    std::cout << "  GR release after ~0.15 s: 64-sample blocks " << small
              << ", 512-sample blocks " << large << " (target 1/e = 0.368)\n";
    CHECK(std::abs(small - large) < 0.01f);
    checkNear(small, std::exp(-1.0f), 0.02f, "small blocks decay to ~1/e");
    checkNear(large, std::exp(-1.0f), 0.02f, "large blocks decay to ~1/e");
    // Same 1 ms of audio at different sample rates must agree.
    checkNear(sdblast::grReleaseCoeff(96, 96000.0),
              sdblast::grReleaseCoeff(44, 44100.0), 1e-4f,
              "1 ms at 96 kHz vs 44.1 kHz");
    std::cout << "  [OK] GR meter release is a 150 ms time constant (block/SR independent)\n";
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
// Each pass feeds a FRESH copy of the sine (the previous version
// re-processed the output in place 40 times, which let the Hard
// clip's DC offset accumulate pass over pass and inflated the
// 50 Hz reading to 52.95%; with the Wet-path DC blocker that
// accumulation no longer happens. Fresh-input steady-state THD is
// unchanged by the blocker: e.g. Macro 100% Hard at 1 kHz measures
// 37.09% before and 37.08% after, with the output mean going from
// 0.0123 to ~0.)
double measureThd(sdblast::BlastSettings s, double freq, float amp)
{
    const int cycles = 16;
    const int n = static_cast<int>(std::lround(cycles * kSampleRate / freq));
    sdblast::BlastEngine eng;
    eng.prepare(kSampleRate, kBlock);
    eng.setSettings(s);
    std::vector<float> in(static_cast<size_t>(n)), buf(static_cast<size_t>(n)), bufR(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i)
        in[static_cast<size_t>(i)] = amp * static_cast<float>(
            std::sin(2.0 * 3.141592653589793 * freq * static_cast<double>(i) / kSampleRate));
    for (int b = 0; b < 40; ++b)
    {
        buf = in;
        bufR = in;
        for (int off = 0; off < n; off += kBlock)
            eng.process(buf.data() + off, bufR.data() + off, std::min(kBlock, n - off));
    }
    const double fund = goertzelMag(buf, freq, n);
    double harmSq = 0.0;
    for (int h = 2; h <= 10; ++h)
        harmSq += std::pow(goertzelMag(buf, freq * h, n), 2);
    return std::sqrt(harmSq) / fund * 100.0;
}

void testPreDriveAndLowWarm()
{
    // (a) Macro 100% Hard must be far hotter than before the redesign
    // (old: THD 4.44% at 1 kHz, amp 0.5). Fresh-input steady-state
    // measurement: 37.08%.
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
    // (a2) Macro 100% Warm: fresh-input steady-state 39.56% (was 9.38%).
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
    // gets 50% Warm. Fresh-input steady-state: 11.22%.
    {
        auto s = baseSettings();
        s.macro = 0.0f;
        s.warmDrive = 100.0f;
        s.hardDrive = 100.0f;
        s.subProtect = true;
        s.subBypassHz = 90.0f;
        const double thd = measureThd(s, 100.0, 0.5f);
        std::cout << "  100 Hz W100+H100 Sub ON THD: " << thd << "%\n";
        CHECK(thd > 8.0);
    }
    // (b2) 50 Hz: the kick fundamental itself is saturated by the
    // low-band Warm. Compare against Hard-only (Warm 0%), where the
    // protected low band passes clean and only the small high-band
    // residue is clipped. Fresh-input steady-state: W100+H100
    // 10.88% vs H100-only ~2%.
    {
        auto s = baseSettings();
        s.macro = 0.0f;
        s.warmDrive = 100.0f;
        s.hardDrive = 100.0f;
        s.subProtect = true;
        s.subBypassHz = 90.0f;
        const double thdWarm = measureThd(s, 50.0, 0.5f);
        s.warmDrive = 0.0f;
        const double thdHardOnly = measureThd(s, 50.0, 0.5f);
        std::cout << "  50 Hz Sub ON THD: W100+H100 " << thdWarm
                  << "%, H100 only " << thdHardOnly << "%\n";
        CHECK(thdWarm > 8.0);
        CHECK(thdWarm > thdHardOnly * 3.0);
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
    // noise), and must settle at the new value. Uses a 1 kHz sine
    // (continuous phase) measured by RMS: the previous version
    // used a constant 0.5 signal, which the Wet-path DC blocker
    // now correctly decays to zero, so a DC probe no longer
    // measures the output gain.
    sdblast::BlastEngine eng;
    eng.prepare(kSampleRate, kBlock);
    auto s = baseSettings();
    eng.setSettings(s);
    std::vector<float> l(kBlock), r(kBlock);
    double phase = 0.0;
    auto runBlock = [&]()
    {
        for (int i = 0; i < kBlock; ++i)
        {
            const float v = 0.5f * static_cast<float>(std::sin(phase));
            l[static_cast<size_t>(i)] = v;
            r[static_cast<size_t>(i)] = v;
            phase += 2.0 * 3.141592653589793 * 1000.0 / kSampleRate;
        }
        eng.process(l.data(), r.data(), kBlock);
        return rmsOf(l, r);
    };
    const float rmsBefore = runBlock();
    checkNear(rmsBefore, 0.5f / std::sqrt(2.0f), 0.01f, "output 0 dB before step");

    s.outputDb = -20.0f;
    eng.setSettings(s);
    const float rmsStepBlock = runBlock();
    // The step block (11.6 ms) sits between the old and new gains:
    // neither stepped straight to -20 dB (RMS 0.035) nor still at
    // 0 dB (RMS 0.354).
    std::cout << "  Output step block RMS: " << rmsStepBlock << " (0 dB: " << rmsBefore << ")\n";
    CHECK(rmsStepBlock > 0.08f);
    CHECK(rmsStepBlock < rmsBefore * 0.85f);
    float rmsSettled = 0.0f;
    for (int b = 0; b < 40; ++b)
        rmsSettled = runBlock();
    checkNear(rmsSettled, 0.05f / std::sqrt(2.0f), 0.003f, "output settles at -20 dB");
    std::cout << "  [OK] parameter smoothing (10 ms ramp, no block step)\n";
}

void testDcBlocker()
{
    // 1. Warm is an odd function: warmShape(-x) == -warmShape(x),
    // so it generates no DC from symmetric input. Hard is the DC
    // source: its clip limits are asymmetric (0.3 / -0.225 at
    // drive 100%).
    for (float x : { -2.0f, -0.7f, -0.1f, 0.3f, 1.5f })
        checkNear(sdblast::BlastEngine::warmShape(-x, 1.0f),
                  -sdblast::BlastEngine::warmShape(x, 1.0f), 1e-6f, "warmShape is odd");
    checkNear(sdblast::BlastEngine::hardShape(10.0f, 1.0f), 0.3f, 1e-6f, "hard positive limit");
    checkNear(sdblast::BlastEngine::hardShape(-10.0f, 1.0f), -0.225f, 1e-6f, "hard negative limit");

    // 2. Hard 100% on a symmetric sine: without a DC blocker the
    // output mean would be ~0.025 (measured on the pre-blocker
    // engine at 1 kHz, amp 0.15). With the Wet-path blocker the
    // steady-state mean must be ~0 while clipping still happens.
    {
        sdblast::BlastEngine eng;
        eng.prepare(kSampleRate, kBlock);
        auto s = baseSettings();
        s.hardDrive = 100.0f;
        eng.setSettings(s);
        std::vector<float> l(kBlock), r(kBlock);
        double phase = 0.0;
        double meanSum = 0.0;
        long meanCount = 0;
        float peak = 0.0f;
        for (int b = 0; b < 120; ++b)
        {
            for (int i = 0; i < kBlock; ++i)
            {
                const float v = 0.8f * static_cast<float>(std::sin(phase));
                l[static_cast<size_t>(i)] = v;
                r[static_cast<size_t>(i)] = v;
                phase += 2.0 * 3.141592653589793 * 200.0 / kSampleRate;
            }
            eng.process(l.data(), r.data(), kBlock);
            if (b >= 100)
            {
                for (int i = 0; i < kBlock; ++i)
                    meanSum += l[static_cast<size_t>(i)];
                meanCount += kBlock;
                peak = std::max(peak, peakOf(l, r));
            }
        }
        const double mean = meanSum / static_cast<double>(meanCount);
        std::cout << "  Hard 100% 200 Hz: steady-state mean " << mean << ", peak " << peak << "\n";
        CHECK(std::abs(mean) < 0.002);
        CHECK(peak > 0.2f); // still clipped, not silenced
    }

    // 3. Mix 0% null is preserved with the blocker in the Wet path
    // (the Dry path never passes through it).
    {
        sdblast::BlastEngine eng;
        eng.prepare(kSampleRate, kBlock);
        auto s = baseSettings();
        s.hardDrive = 100.0f;
        s.warmDrive = 100.0f;
        s.mix = 0.0f;
        eng.setSettings(s);
        std::vector<float> l(kBlock), r(kBlock);
        fillSine(l, r, 0.8f, 200.0);
        const std::vector<float> origL = l, origR = r;
        eng.process(l.data(), r.data(), kBlock);
        float maxDiff = 0.0f;
        for (int i = 0; i < kBlock; ++i)
            maxDiff = std::max(maxDiff, std::max(std::abs(l[i] - origL[i]), std::abs(r[i] - origR[i])));
        std::cout << "  Mix 0% with DC blocker in Wet: max residual " << maxDiff << "\n";
        CHECK(maxDiff < 3.16e-5f);
    }

    // 4. A DC input on the Wet path decays to ~0 (5 Hz blocker,
    // 31.8 ms time constant; 100 blocks = 1.16 s).
    {
        sdblast::BlastEngine eng;
        eng.prepare(kSampleRate, kBlock);
        eng.setSettings(baseSettings());
        std::vector<float> l(kBlock), r(kBlock);
        for (int b = 0; b < 100; ++b)
        {
            std::fill(l.begin(), l.end(), 0.5f);
            std::fill(r.begin(), r.end(), 0.5f);
            eng.process(l.data(), r.data(), kBlock);
        }
        std::cout << "  DC input 0.5 after 1.16 s: peak " << peakOf(l, r) << "\n";
        CHECK(peakOf(l, r) < 0.005f);
    }
    std::cout << "  [OK] DC blocker (Wet only, Mix 0% null preserved)\n";
}

void testAutoGainPreservedReset()
{
    // resetPreservingAutoGain() keeps the converged correction so
    // un-bypassing does not restart from 0 dB; plain reset()
    // clears it.
    sdblast::BlastEngine eng;
    eng.prepare(kSampleRate, kBlock);
    auto s = baseSettings();
    s.warmDrive = 100.0f;
    s.autoGain = true;
    eng.setSettings(s);
    std::vector<float> l(kBlock), r(kBlock);
    for (int b = 0; b < 260; ++b)
    {
        fillSine(l, r, 0.1f, 440.0);
        eng.process(l.data(), r.data(), kBlock);
    }
    const float convergedDb = eng.getAutoGainDb();
    std::cout << "  Auto-Gain converged: " << convergedDb << " dB\n";
    CHECK(std::abs(convergedDb) > 1.0f);

    eng.resetPreservingAutoGain();
    checkNear(eng.getAutoGainDb(), convergedDb, 1e-6f, "preserving reset keeps Auto-Gain dB");
    for (int b = 0; b < 5; ++b)
    {
        fillSine(l, r, 0.1f, 440.0);
        eng.process(l.data(), r.data(), kBlock);
    }
    std::cout << "  Auto-Gain 5 blocks after preserving reset: " << eng.getAutoGainDb() << " dB\n";
    CHECK(std::abs(eng.getAutoGainDb() - convergedDb) < 1.0f);

    eng.reset();
    checkNear(eng.getAutoGainDb(), 0.0f, 1e-6f, "plain reset clears Auto-Gain dB");
    std::cout << "  [OK] Auto-Gain preserved across resetPreservingAutoGain()\n";
}

void testCoeffAndSmootherConvergence()
{
    // After a parameter change the smoothers / coefficient lerps
    // converge and stop; the steady-state output must then match
    // a fresh engine that snapped straight to the same settings
    // (same signal, settled filters), and a mid-stream change
    // must stay finite throughout.
    auto s = baseSettings();
    s.warmDrive = 60.0f;
    s.hardDrive = 40.0f;
    s.compAmount = 50.0f;
    s.subProtect = true;
    s.lpfCutoffHz = 5000.0f;
    s.lpfRes = 40.0f;

    auto runSteady = [&](sdblast::BlastEngine& eng, int blocks)
    {
        std::vector<float> l(kBlock), r(kBlock);
        double phase = 0.0;
        float lastRms = 0.0f;
        for (int b = 0; b < blocks; ++b)
        {
            for (int i = 0; i < kBlock; ++i)
            {
                const float v = 0.5f * static_cast<float>(std::sin(phase));
                l[static_cast<size_t>(i)] = v;
                r[static_cast<size_t>(i)] = v;
                phase += 2.0 * 3.141592653589793 * 1000.0 / kSampleRate;
            }
            eng.process(l.data(), r.data(), kBlock);
            for (int i = 0; i < kBlock; ++i)
            {
                CHECK(std::isfinite(l[static_cast<size_t>(i)]));
                CHECK(std::isfinite(r[static_cast<size_t>(i)]));
            }
            lastRms = rmsOf(l, r);
        }
        return lastRms;
    };

    sdblast::BlastEngine engA;
    engA.prepare(kSampleRate, kBlock);
    engA.setSettings(s);
    const float rmsFresh = runSteady(engA, 200);

    sdblast::BlastEngine engB;
    engB.prepare(kSampleRate, kBlock);
    engB.setSettings(baseSettings());
    runSteady(engB, 50);
    engB.setSettings(s); // mid-stream change: smoothers + lerps run, then converge
    const float rmsChanged = runSteady(engB, 200);

    std::cout << "  steady RMS fresh=" << rmsFresh << " after-change=" << rmsChanged << "\n";
    CHECK(std::abs(rmsFresh - rmsChanged) < 0.005f);
    std::cout << "  [OK] smoother/coeff convergence reaches the snapped steady state\n";
}
void testCeilingAfterOutputTrim()
{
    // P0 (audit fix 2026-12-22): the Safety Ceiling sits after the
    // Output trim, so Output +12 dB must not push the output past
    // -0.2 dBFS. Pre-fix the trim was applied after the ceiling
    // and this input produced about +11.8 dBFS.
    sdblast::BlastEngine eng;
    eng.prepare(kSampleRate, kBlock);
    auto s = baseSettings();
    s.safetyCeiling = 1;
    s.outputDb = 12.0f;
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
    std::cout << "  ceiling + Output +12 dB: max out " << maxOut << ", ceiling " << ceilingLin << "\n";
    CHECK(maxOut <= ceilingLin * 1.001f);
    std::cout << "  [OK] safety ceiling holds with Output +12 dB (ceiling after trim)\n";
}

void testSubWarmOff()
{
    // P1 (audit fix 2026-12-22): Sub Protect's low-band Warm is
    // switchable (subWarmAmount 0 = clean low band, 0.5 = the
    // previous always-on 50% blend). 50 Hz, Warm 100% + Hard 100%,
    // Sub Protect ON: with 0 the low band passes clean (measured
    // THD 0.02%, like Hard-only); with 0.5 it is saturated
    // (measured THD 10.88%).
    auto s = baseSettings();
    s.macro = 0.0f;
    s.warmDrive = 100.0f;
    s.hardDrive = 100.0f;
    s.subProtect = true;
    s.subBypassHz = 90.0f;
    s.subWarmAmount = 0.0f;
    const double thdOff = measureThd(s, 50.0, 0.5f);
    s.subWarmAmount = 0.5f;
    const double thdHalf = measureThd(s, 50.0, 0.5f);
    std::cout << "  50 Hz Sub ON THD: subWarm 0: " << thdOff << "%, 0.5: " << thdHalf << "%\n";
    CHECK(thdOff < 3.0);
    CHECK(thdHalf > 8.0);
    CHECK(thdHalf > thdOff * 3.0);
    std::cout << "  [OK] Sub Protect low-band Warm switch (0% / 50%)\n";
}

void testHardShapers()
{
    // P2 (audit fix 2026-12-22): Bitcrush / Rectify / Wavefold
    // shapers (Characters 4/5/6) as alternatives to the classic
    // asymmetric hard clip (Character 0..3 keep the classic clip).
    CHECK(sdblast::hardShaperForCharacter(0) == 0);
    CHECK(sdblast::hardShaperForCharacter(3) == 0);
    CHECK(sdblast::hardShaperForCharacter(4) == 1);
    CHECK(sdblast::hardShaperForCharacter(5) == 2);
    CHECK(sdblast::hardShaperForCharacter(6) == 3);
    CHECK(sdblast::hardShaperForCharacter(7) == 0);
    CHECK(sdblast::hardShaperForCharacter(-1) == 0);

    // Classic: unchanged (positive limit 0.3, negative -0.225 at drive 100%).
    checkNear(sdblast::BlastEngine::hardShape(10.0f, 1.0f), 0.3f, 1e-6f, "classic hard positive limit");
    checkNear(sdblast::BlastEngine::hardShapeMode(10.0f, 1.0f, 0), 0.3f, 1e-6f, "hardShapeMode classic");

    // Bitcrush: drive 100% quantizes to 4 bits (15 levels over [-1, 1]).
    // Input gain is 1 + 2.5 * drive, so 0.5 -> 1.75 -> clamped to 1.0.
    checkNear(sdblast::BlastEngine::bitcrushShape(0.5f, 1.0f), 1.0f, 1e-6f, "bitcrush clamps and quantizes");
    // 0.1 -> 0.35 -> nearest 1/15 step: 0.35 * 15 = 5.25 -> 5/15.
    checkNear(sdblast::BlastEngine::bitcrushShape(0.1f, 1.0f), 5.0f / 15.0f, 1e-6f, "bitcrush 4-bit step");
    checkNear(sdblast::BlastEngine::bitcrushShape(0.37f, 0.0f), 0.37f, 1e-6f, "bitcrush drive 0 identity");
    checkNear(sdblast::BlastEngine::hardShapeMode(0.1f, 1.0f, 1), 5.0f / 15.0f, 1e-6f, "hardShapeMode bitcrush");

    // Rectify: full-wave, output never negative.
    checkNear(sdblast::BlastEngine::rectifyShape(-0.5f, 1.0f), 1.75f, 1e-6f, "rectify negative input");
    checkNear(sdblast::BlastEngine::rectifyShape(0.5f, 1.0f), 1.75f, 1e-6f, "rectify positive input");
    checkNear(sdblast::BlastEngine::rectifyShape(0.37f, 0.0f), 0.37f, 1e-6f, "rectify drive 0 identity");
    CHECK(sdblast::BlastEngine::rectifyShape(-2.0f, 0.5f) >= 0.0f);
    checkNear(sdblast::BlastEngine::hardShapeMode(-0.5f, 1.0f, 2), 1.75f, 1e-6f, "hardShapeMode rectify");

    // Wavefold: triangle fold into [-1, 1] (gain 1 + 2.5 * drive).
    // 0.5 * 3.5 = 1.75 -> 2 - 1.75 = 0.25; 1.0 * 3.5 = 3.5 -> 3.5 - 4 = -0.5.
    checkNear(sdblast::BlastEngine::wavefoldShape(0.5f, 1.0f), 0.25f, 1e-6f, "wavefold 1.75 -> 0.25");
    checkNear(sdblast::BlastEngine::wavefoldShape(1.0f, 1.0f), -0.5f, 1e-6f, "wavefold 3.5 -> -0.5");
    checkNear(sdblast::BlastEngine::wavefoldShape(-0.5f, 1.0f), -0.25f, 1e-6f, "wavefold -1.75 -> -0.25");
    checkNear(sdblast::BlastEngine::wavefoldShape(0.37f, 0.0f), 0.37f, 1e-6f, "wavefold drive 0 identity");
    CHECK(std::abs(sdblast::BlastEngine::wavefoldShape(2.0f, 1.0f)) <= 1.0f);
    checkNear(sdblast::BlastEngine::hardShapeMode(0.5f, 1.0f, 3), 0.25f, 1e-6f, "hardShapeMode wavefold");

    // Through the engine: the new characters saturate hard (THD well
    // above the clean path) and differ from the classic Hard character.
    for (int character : { 4, 5, 6 })
    {
        auto s = baseSettings();
        s.character = character;
        s.macro = 0.0f;
        s.warmDrive = 30.0f;
        s.hardDrive = 80.0f;
        s.compAmount = 0.0f;
        const double thd = measureThd(s, 1000.0, 0.5f);
        std::cout << "  character " << character << " THD 1 kHz: " << thd << "%\n";
        CHECK(thd > 10.0);
    }
    std::cout << "  [OK] Bitcrush / Rectify / Wavefold shapers (Characters 4/5/6)\n";
}

void testOneXOutputIdentity()
{
    // Output-identity guard for the OS-split refactor (audit fix
    // 2026-12-22): at 1x the crush and dynamics stages run at the
    // same rate, so splitting the single-pass process() into two
    // stages must not change the output. Constants recorded from
    // the pre-split build on this toolchain (2026-12-22); the
    // input is a deterministic mix of sines plus a fixed-seed
    // pseudo-random sequence, so the run is reproducible.
    // Note: the match is near-identical, not bit-identical. The
    // input-RMS estimate (Auto-Gain) is now updated in the crush
    // pass, so when the Auto-Gain target updates in the dynamics
    // pass it has already seen the remainder of the current block
    // (up to 512 samples / 11.6 ms of a 400 ms window). Measured
    // effect on this signal: peak/RMS/sample differ by about
    // 6e-6 (below -100 dBFS); the tolerance below (1e-4) covers
    // it with headroom while still catching any real DSP mistake
    // (a wrong coefficient moves the output by far more).
    auto s = baseSettings();
    s.character = 2;
    s.macro = 60.0f;
    s.inputDriveDb = 6.0f;
    s.subProtect = true;
    s.subBypassHz = 120.0f;
    s.lowMono = true;
    s.warmDrive = 60.0f;
    s.hardDrive = 40.0f;
    s.lpfCutoffHz = 5000.0f;
    s.lpfRes = 40.0f;
    s.compAmount = 50.0f;
    s.thick = true;
    s.autoGain = true;
    s.safetyCeiling = 1;
    s.mix = 80.0f;
    s.outputDb = -3.0f;

    sdblast::BlastEngine eng;
    eng.prepare(kSampleRate, kBlock);
    eng.setSettings(s);
    std::vector<float> l(kBlock), r(kBlock);
    uint32_t seed = 0x12345678u;
    auto nextRand = [&seed]()
    {
        seed = seed * 1664525u + 1013904223u;
        return static_cast<float>(seed >> 8) * (1.0f / 16777216.0f) - 0.5f;
    };
    double phase1 = 0.0, phase2 = 0.0;
    float lastPeak = 0.0f, lastRms = 0.0f, lastSample = 0.0f;
    for (int b = 0; b < 300; ++b)
    {
        for (int i = 0; i < kBlock; ++i)
        {
            const float v = 0.3f * static_cast<float>(std::sin(phase1))
                + 0.2f * static_cast<float>(std::sin(phase2))
                + 0.1f * nextRand();
            l[static_cast<size_t>(i)] = v;
            r[static_cast<size_t>(i)] = v;
            phase1 += 2.0 * 3.141592653589793 * 440.0 / kSampleRate;
            phase2 += 2.0 * 3.141592653589793 * 1234.0 / kSampleRate;
        }
        eng.process(l.data(), r.data(), kBlock);
        lastPeak = peakOf(l, r);
        lastRms = rmsOf(l, r);
        lastSample = l[100];
    }
    std::cout << "  1x identity: last-block peak " << lastPeak << ", RMS " << lastRms
              << ", sample[100] " << lastSample << "\n";
    // Pre-split baseline (2026-12-22): peak 0.235373, RMS 0.153163,
    // sample[100] -0.11942. Post-split measured: peak 0.235378,
    // RMS 0.153168, sample[100] -0.119426.
    checkNear(lastPeak, 0.235373f, 1e-4f, "1x identity peak");
    checkNear(lastRms, 0.153163f, 1e-4f, "1x identity RMS");
    checkNear(lastSample, -0.11942f, 1e-4f, "1x identity sample[100]");
    std::cout << "  [OK] 1x output identity (pre-split constants, tol 1e-4)\n";
}

} // namespace

int main()
{
    std::cout << "Running BlastEngineTest...\n";
    testMacroTargets();
    testGrReleaseTimeConstant();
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
    testDcBlocker();
    testAutoGainPreservedReset();
    testCoeffAndSmootherConvergence();
    testCeilingAfterOutputTrim();
    testSubWarmOff();
    testHardShapers();
    testOneXOutputIdentity();
    std::cout << "All BlastEngineTest checks PASSED.\n";
    return 0;
}
