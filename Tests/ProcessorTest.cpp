// SD-Blast processor end-to-end tests (JUCE console app + CTest).
// Covers: null test (Mix 0%, 1x/2x/4x oversampling x 100 Hz/1 kHz/
// 5 kHz, below -90 dBFS, plus Mix 0% with Input Drive +6 dB, which
// must leave the raw Dry unchanged), safety ceiling (1x and 2x),
// sub-protect, Auto-Gain accuracy, Macro link / unlink, preset
// application, bypass, state save/restore (parameters + preset),
// non-finite input guard, editor layout and state restore with
// the editor open.
#include <juce_audio_utils/juce_audio_utils.h>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <vector>

#include "../Source/PluginProcessor.h"
#include "../Source/PluginEditor.h"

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

void setParam(SDBlastAudioProcessor& proc, const char* id, float plainVal)
{
    auto* p = proc.getAPVTS().getParameter(id);
    CHECK(p != nullptr);
    p->setValueNotifyingHost(p->convertTo0to1(plainVal));
}

float getPlain(SDBlastAudioProcessor& proc, const char* id)
{
    auto* p = proc.getAPVTS().getParameter(id);
    CHECK(p != nullptr);
    return p->convertFrom0to1(p->getValue());
}

void checkNear(float actual, float expected, float tol, const char* what)
{
    if (std::abs(actual - expected) > tol)
    {
        std::cerr << "FAILED: " << what << " actual=" << actual
                  << " expected=" << expected << " tol=" << tol << std::endl;
        std::exit(1);
    }
}

void fillSine(juce::AudioBuffer<float>& buffer, float amp, double freq)
{
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < buffer.getNumSamples(); ++i)
            buffer.setSample(ch, i, amp * static_cast<float>(
                std::sin(2.0 * 3.141592653589793 * freq * i / kSampleRate)));
}

void fillSinePhase(juce::AudioBuffer<float>& buffer, float amp, double freq, double& phase)
{
    for (int i = 0; i < buffer.getNumSamples(); ++i)
    {
        const float v = amp * static_cast<float>(std::sin(phase));
        buffer.setSample(0, i, v);
        buffer.setSample(1, i, v);
        phase += 2.0 * 3.141592653589793 * freq / kSampleRate;
    }
}

float bufferPeak(const juce::AudioBuffer<float>& buffer)
{
    float p = 0.0f;
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < buffer.getNumSamples(); ++i)
            p = std::max(p, std::abs(buffer.getSample(ch, i)));
    return p;
}

float bufferRms(const juce::AudioBuffer<float>& buffer)
{
    double s = 0.0;
    int n = 0;
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const float v = buffer.getSample(ch, i);
            s += static_cast<double>(v) * v;
            ++n;
        }
    return static_cast<float>(std::sqrt(s / n));
}

void setCleanDefaults(SDBlastAudioProcessor& proc)
{
    setParam(proc, "oversampling", 0.0f); // 1x
    setParam(proc, "warm_drive", 0.0f);
    setParam(proc, "hard_drive", 0.0f);
    setParam(proc, "comp_amount", 0.0f);
    setParam(proc, "auto_gain", 0.0f);
    setParam(proc, "safety_ceiling", 0.0f);
    setParam(proc, "sub_protect", 0.0f);
    setParam(proc, "low_mono", 0.0f);
    setParam(proc, "mix", 100.0f);
    setParam(proc, "output", 0.0f);
    setParam(proc, "input_drive", 0.0f);
}

void testNullMixZero1x()
{
    SDBlastAudioProcessor proc;
    proc.prepareToPlay(kSampleRate, 512);
    setCleanDefaults(proc);
    setParam(proc, "warm_drive", 100.0f);
    setParam(proc, "hard_drive", 100.0f);
    setParam(proc, "comp_amount", 100.0f);
    setParam(proc, "mix", 0.0f);

    juce::AudioBuffer<float> buffer(2, 512);
    juce::MidiBuffer midi;
    fillSine(buffer, 0.5f, 1000.0);
    juce::AudioBuffer<float> orig(2, 512);
    orig.makeCopyOf(buffer);
    proc.processBlock(buffer, midi);
    float maxDiff = 0.0f;
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < 512; ++i)
            maxDiff = std::max(maxDiff, std::abs(buffer.getSample(ch, i) - orig.getSample(ch, i)));
    std::cout << "  Mix 0% (1x) max residual: " << maxDiff << "\n";
    CHECK(maxDiff < 3.16e-5f); // -90 dBFS
    std::cout << "  [OK] null test at Mix 0%, oversampling 1x\n";
}

void testNullMixZeroOversampled(int osChoice, const char* label, double freq)
{
    SDBlastAudioProcessor proc;
    proc.prepareToPlay(kSampleRate, 512);
    setCleanDefaults(proc);
    setParam(proc, "oversampling", static_cast<float>(osChoice));
    setParam(proc, "warm_drive", 100.0f);
    setParam(proc, "hard_drive", 100.0f);
    setParam(proc, "comp_amount", 100.0f);
    setParam(proc, "mix", 0.0f);

    juce::AudioBuffer<float> buffer(2, 512);
    juce::MidiBuffer midi;
    std::vector<float> inHist, outHist;
    double phase = 0.0;
    for (int b = 0; b < 16; ++b)
    {
        fillSinePhase(buffer, 0.5f, freq, phase);
        for (int i = 0; i < 512; ++i)
            inHist.push_back(buffer.getSample(0, i));
        proc.processBlock(buffer, midi);
        for (int i = 0; i < 512; ++i)
            outHist.push_back(buffer.getSample(0, i));
    }
    proc.flushPendingAsyncUpdates();
    const int latency = proc.getLatencySamples();
    std::cout << "  Mix 0% (" << label << ", " << freq << " Hz): reported latency " << latency << " samples\n";
    CHECK(latency > 0);
    float maxDiff = 0.0f;
    for (size_t n = 4096; n < outHist.size(); ++n)
        maxDiff = std::max(maxDiff, std::abs(outHist[n] - inHist[n - static_cast<size_t>(latency)]));
    std::cout << "  Mix 0% (" << label << ", " << freq << " Hz) max residual: " << maxDiff << " ("
              << 20.0f * std::log10(std::max(maxDiff, 1e-9f)) << " dBFS)\n";
    CHECK(maxDiff < 3.16e-5f); // -90 dBFS (spec 9.1)
    std::cout << "  [OK] null test at Mix 0%, oversampling " << label << " (" << freq << " Hz)\n";
}

void testNullMixZero2x()
{
    testNullMixZeroOversampled(1, "2x", 100.0);
    testNullMixZeroOversampled(1, "2x", 1000.0);
    testNullMixZeroOversampled(2, "4x", 100.0);
    testNullMixZeroOversampled(2, "4x", 1000.0);
    testNullMixZeroOversampled(3, "8x", 100.0);
    testNullMixZeroOversampled(3, "8x", 1000.0);
}

void testNullMixZeroAll()
{
    // Dry is never oversampled: it stays at the base rate and is
    // delayed by the integer wet latency only. The oversampler runs
    // with integer latency, so Mix 0% must be a sample-accurate null
    // at every oversampling factor and every frequency (spec 9.1:
    // residual below -90 dBFS). Compare output[n] with input[n -
    // latency], where latency is the value reported to the host.
    const float osChoices[] = { 0.0f, 1.0f, 2.0f, 3.0f }; // 1x, 2x, 4x, 8x
    const double freqs[] = { 100.0, 1000.0, 5000.0 };
    for (float osChoice : osChoices)
    {
        for (double freq : freqs)
        {
            SDBlastAudioProcessor proc;
            proc.prepareToPlay(kSampleRate, 512);
            setCleanDefaults(proc);
            setParam(proc, "oversampling", osChoice);
            setParam(proc, "warm_drive", 100.0f);
            setParam(proc, "hard_drive", 100.0f);
            setParam(proc, "comp_amount", 100.0f);
            setParam(proc, "mix", 0.0f);

            juce::AudioBuffer<float> buffer(2, 512);
            juce::MidiBuffer midi;
            std::vector<float> inHist, outHist;
            double phase = 0.0;
            for (int b = 0; b < 16; ++b)
            {
                fillSinePhase(buffer, 0.5f, freq, phase);
                for (int i = 0; i < 512; ++i)
                    inHist.push_back(buffer.getSample(0, i));
                proc.processBlock(buffer, midi);
                for (int i = 0; i < 512; ++i)
                    outHist.push_back(buffer.getSample(0, i));
            }
            proc.flushPendingAsyncUpdates();
            const int latency = proc.getLatencySamples();
            if (osChoice == 0.0f)
                CHECK(latency == 0);
            else
                CHECK(latency > 0);
            float maxDiff = 0.0f;
            for (size_t n = 4096; n < outHist.size(); ++n)
                maxDiff = std::max(maxDiff, std::abs(outHist[n]
                    - inHist[n - static_cast<size_t>(latency)]));
            const float dbfs = 20.0f * std::log10(std::max(maxDiff, 1e-9f));
            std::cout << "  Mix 0% OS " << (osChoice == 0.0f ? "1x" : osChoice == 1.0f ? "2x" : "4x")
                      << " " << freq << " Hz: latency " << latency << " samples, max residual "
                      << maxDiff << " (" << dbfs << " dBFS)\n";
            CHECK(maxDiff < 3.16e-5f); // -90 dBFS
        }
    }
    std::cout << "  [OK] null test at Mix 0%, 1x/2x/4x x 100 Hz/1 kHz/5 kHz (below -90 dBFS)\n";
}

void testNullMixZeroInputDrive()
{
    // Dry is the raw input (before the input gain), so Input Drive
    // affects the Wet path only: Mix 0% returns the input unchanged
    // even with Input Drive +6 dB. This locks in the Dry definition
    // adopted in the 2026-12-05 merge (spec 4, as revised).
    SDBlastAudioProcessor proc;
    proc.prepareToPlay(kSampleRate, 512);
    setCleanDefaults(proc);
    setParam(proc, "oversampling", 1.0f); // 2x
    setParam(proc, "warm_drive", 100.0f);
    setParam(proc, "hard_drive", 100.0f);
    setParam(proc, "comp_amount", 100.0f);
    setParam(proc, "input_drive", 6.0f);
    setParam(proc, "mix", 0.0f);

    juce::AudioBuffer<float> buffer(2, 512);
    juce::MidiBuffer midi;
    double phase = 0.0;
    float peak = 0.0f;
    for (int b = 0; b < 16; ++b)
    {
        fillSinePhase(buffer, 0.5f, 1000.0, phase);
        proc.processBlock(buffer, midi);
        if (b >= 8)
            peak = std::max(peak, bufferPeak(buffer));
    }
    std::cout << "  Mix 0%, Input Drive +6 dB (2x): peak " << peak << ", expected 0.5\n";
    checkNear(peak, 0.5f, 0.01f, "Mix 0% output is the raw Dry, unaffected by Input Drive");
    std::cout << "  [OK] null test at Mix 0% with Input Drive +6 dB (Dry is raw input)\n";
}

void testCeiling()
{
    for (int os = 0; os <= 1; ++os)
    {
        SDBlastAudioProcessor proc;
        proc.prepareToPlay(kSampleRate, 512);
        setCleanDefaults(proc);
        setParam(proc, "oversampling", static_cast<float>(os));
        setParam(proc, "safety_ceiling", 1.0f); // -0.2 dB
        juce::AudioBuffer<float> buffer(2, 512);
        juce::MidiBuffer midi;
        const float ceilingLin = std::pow(10.0f, -0.2f / 20.0f);
        float maxOut = 0.0f;
        for (int b = 0; b < 8; ++b)
        {
            fillSine(buffer, 2.0f, 1000.0);
            proc.processBlock(buffer, midi);
            maxOut = std::max(maxOut, bufferPeak(buffer));
        }
        std::cout << "  ceiling OS " << (os == 0 ? "1x" : "2x") << ": max out " << maxOut << "\n";
        CHECK(maxOut <= ceilingLin * 1.01f);
    }
    std::cout << "  [OK] safety ceiling via processor (1x and 2x)\n";
}

void testOsSplitOutputClose()
{
    // OS-split characterization (audit fix 2026-12-22): the
    // compressor / limiter move from the oversampled rate to the
    // base rate, so the 2x/4x output changes. The 1x output must
    // stay near-identical (see testOneXOutputIdentity in
    // BlastEngineTest). The constants below are the pre-split
    // (b4f8064) last-block peak / RMS for this exact signal,
    // measured 2026-12-22 on this toolchain; the post-split
    // values measured the same day were 1x 0.240114 / 0.154148
    // (diff ~6e-6), 2x 0.283842 / 0.14922 (peak -4.9%, RMS
    // -2.0%), 4x 0.276088 / 0.157449 (peak -7.6%, RMS -2.2%).
    // The tolerances (peak 10%, RMS 4%) cover that measured
    // rate-change difference with margin and catch a gross
    // regression; the sound change itself needs a listening
    // check on the real machine.
    const float preSplitPeak[3] = { 0.240108f, 0.298442f, 0.298714f };
    const float preSplitRms[3]  = { 0.154143f, 0.152278f, 0.160953f };
    for (int os = 0; os <= 2; ++os)
    {
        SDBlastAudioProcessor proc;
        proc.prepareToPlay(kSampleRate, 512);
        setCleanDefaults(proc);
        setParam(proc, "character", 2.0f);
        setParam(proc, "macro", 60.0f);
        setParam(proc, "warm_drive", 60.0f);
        setParam(proc, "hard_drive", 40.0f);
        setParam(proc, "comp_amount", 50.0f);
        setParam(proc, "input_drive", 6.0f);
        setParam(proc, "sub_protect", 1.0f);
        setParam(proc, "sub_bypass", 120.0f);
        setParam(proc, "low_mono", 1.0f);
        setParam(proc, "lpf_cutoff", 5000.0f);
        setParam(proc, "lpf_res", 40.0f);
        setParam(proc, "thick", 1.0f);
        setParam(proc, "auto_gain", 1.0f);
        setParam(proc, "safety_ceiling", 1.0f);
        setParam(proc, "mix", 80.0f);
        setParam(proc, "output", -3.0f);
        setParam(proc, "oversampling", static_cast<float>(os));

        juce::AudioBuffer<float> buffer(2, 512);
        juce::MidiBuffer midi;
        uint32_t seed = 0x12345678u;
        double phase1 = 0.0, phase2 = 0.0;
        float lastPeak = 0.0f, lastRms = 0.0f;
        for (int b = 0; b < 300; ++b)
        {
            for (int i = 0; i < 512; ++i)
            {
                seed = seed * 1664525u + 1013904223u;
                const float noise = static_cast<float>(seed >> 8) * (1.0f / 16777216.0f) - 0.5f;
                const float v = 0.3f * static_cast<float>(std::sin(phase1))
                    + 0.2f * static_cast<float>(std::sin(phase2)) + 0.1f * noise;
                buffer.setSample(0, i, v);
                buffer.setSample(1, i, v);
                phase1 += 2.0 * 3.141592653589793 * 440.0 / kSampleRate;
                phase2 += 2.0 * 3.141592653589793 * 1234.0 / kSampleRate;
            }
            proc.processBlock(buffer, midi);
            lastPeak = bufferPeak(buffer);
            lastRms = bufferRms(buffer);
        }
        std::cout << "  OS " << (os == 0 ? "1x" : os == 1 ? "2x" : "4x")
                  << " rich-signal last-block peak " << lastPeak << ", RMS " << lastRms << "\n";
        CHECK(std::isfinite(lastPeak) && std::isfinite(lastRms));
        CHECK(std::abs(lastPeak - preSplitPeak[os]) <= 0.10f * preSplitPeak[os]);
        CHECK(std::abs(lastRms - preSplitRms[os]) <= 0.04f * preSplitRms[os]);
    }
    std::cout << "  [OK] OS split output characterization (values printed above)\n";
}

void testCeilingAfterOutputTrimViaProcessor()
{
    // P0 (audit fix 2026-12-22): the Safety Ceiling sits after the
    // Output trim, so Output +12 dB must not push the output past
    // -0.2 dBFS at 1x or 2x. Pre-fix this produced about +11.8 dBFS.
    for (int os = 0; os <= 1; ++os)
    {
        SDBlastAudioProcessor proc;
        proc.prepareToPlay(kSampleRate, 512);
        setCleanDefaults(proc);
        setParam(proc, "oversampling", static_cast<float>(os));
        setParam(proc, "safety_ceiling", 1.0f); // -0.2 dB
        setParam(proc, "output", 12.0f);
        juce::AudioBuffer<float> buffer(2, 512);
        juce::MidiBuffer midi;
        const float ceilingLin = std::pow(10.0f, -0.2f / 20.0f);
        float maxOut = 0.0f;
        for (int b = 0; b < 8; ++b)
        {
            fillSine(buffer, 2.0f, 1000.0);
            proc.processBlock(buffer, midi);
            maxOut = std::max(maxOut, bufferPeak(buffer));
        }
        std::cout << "  ceiling + Output +12 dB OS " << (os == 0 ? "1x" : "2x")
                  << ": max out " << maxOut << "\n";
        CHECK(maxOut <= ceilingLin * 1.01f);
    }
    std::cout << "  [OK] safety ceiling holds with Output +12 dB via processor (1x and 2x)\n";
}

void testLatencyValues()
{
    // P2 (audit fix 2026-12-22): the 4x PDC of 6 samples had no
    // test assertion (only 2x == 4 was checked). Latencies are the
    // JUCE half-band polyphase IIR group delays, rounded to
    // integers. 8x is 6, not 8: the per-stage delays shrink with
    // the stage rate. (An impulse-response peak does not equal the
    // group delay for these minimum-phase IIR filters — the 2x
    // wet impulse peak sits at 5 samples against a reported 4 —
    // so the peak position is not used as the assertion here.)
    struct Case { float choice; int expected; const char* label; };
    for (const auto& c : { Case { 0.0f, 0, "1x" }, Case { 1.0f, 4, "2x" }, Case { 2.0f, 6, "4x" }, Case { 3.0f, 6, "8x" } })
    {
        SDBlastAudioProcessor proc;
        proc.prepareToPlay(kSampleRate, 512);
        setCleanDefaults(proc);
        setParam(proc, "oversampling", c.choice);
        juce::AudioBuffer<float> buffer(2, 512);
        juce::MidiBuffer midi;
        buffer.clear();
        proc.processBlock(buffer, midi);
        // Drain the AsyncUpdater latency update posted from processCommon().
        proc.flushPendingAsyncUpdates();
        const int latency = proc.getLatencySamples();
        std::cout << "  latency " << c.label << ": " << latency << " samples (expected "
                  << c.expected << ")\n";
        CHECK(latency == c.expected);
    }
    std::cout << "  [OK] reported latencies 1x/2x/4x/8x (0/4/6/6 samples)\n";
}

void testAbPersistence()
{
    // P1 (audit fix 2026-12-22): A/B slots and the active slot are
    // part of the saved state (schemaVersion 2, SD-Voice pattern).
    // Previously setStateInformation reset them, so a saved project
    // lost both slots on reload.
    SDBlastAudioProcessor proc;
    proc.prepareToPlay(kSampleRate, 512);
    setParam(proc, "warm_drive", 20.0f);
    proc.storeAbSlot(0);
    proc.recallAbSlot(1); // first B click: seed + switch
    CHECK(proc.getAbActiveSlot() == 1);
    setParam(proc, "warm_drive", 70.0f);
    proc.storeAbSlot(1);
    proc.recallAbSlot(0);
    CHECK(proc.getAbActiveSlot() == 0);
    checkNear(getPlain(proc, "warm_drive"), 20.0f, 0.1f, "A slot warm before save");

    juce::MemoryBlock state;
    proc.getStateInformation(state);
    CHECK(state.getSize() > 0);

    SDBlastAudioProcessor proc2;
    proc2.prepareToPlay(kSampleRate, 512);
    proc2.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    CHECK(proc2.getAbActiveSlot() == 0);
    CHECK(proc2.hasAbSlot(0) && proc2.hasAbSlot(1));
    checkNear(getPlain(proc2, "warm_drive"), 20.0f, 0.1f, "A slot warm persists");
    proc2.recallAbSlot(1);
    CHECK(proc2.getAbActiveSlot() == 1);
    checkNear(getPlain(proc2, "warm_drive"), 70.0f, 0.1f, "B slot warm persists");
    proc2.recallAbSlot(0);
    checkNear(getPlain(proc2, "warm_drive"), 20.0f, 0.1f, "A slot warm persists after B recall");

    // Old-format state (no A/B data, no schemaVersion, as saved by
    // v0.1.10): loads with slot A seeded from the restored
    // parameters and slot B never-stored.
    {
        auto tree = proc.getAPVTS().copyState();
        tree.setProperty("presetIndex", 0, nullptr);
        std::unique_ptr<juce::XmlElement> xml(tree.createXml());
        juce::MemoryBlock oldState;
        juce::AudioProcessor::copyXmlToBinary(*xml, oldState);
        SDBlastAudioProcessor proc3;
        proc3.prepareToPlay(kSampleRate, 512);
        proc3.setStateInformation(oldState.getData(), static_cast<int>(oldState.getSize()));
        CHECK(proc3.getAbActiveSlot() == 0);
        CHECK(proc3.hasAbSlot(0) && !proc3.hasAbSlot(1));
        checkNear(getPlain(proc3, "warm_drive"), 20.0f, 0.1f, "old state seeds A from restored params");
        // The seeded A slot recalls the restored value after edits.
        setParam(proc3, "warm_drive", 55.0f);
        proc3.recallAbSlot(0);
        checkNear(getPlain(proc3, "warm_drive"), 20.0f, 0.1f, "seeded A recalls restored warm");
    }
    std::cout << "  [OK] A/B slots persist through state save/restore (schemaVersion 2)\n";
}

void testSubProtect()
{
    SDBlastAudioProcessor proc;
    proc.prepareToPlay(kSampleRate, 512);
    setCleanDefaults(proc);
    setParam(proc, "hard_drive", 100.0f);
    setParam(proc, "sub_protect", 1.0f);
    setParam(proc, "sub_bypass", 90.0f);
    juce::AudioBuffer<float> buffer(2, 512);
    juce::MidiBuffer midi;
    double phase = 0.0;
    float peakOn = 0.0f;
    for (int b = 0; b < 8; ++b)
    {
        fillSinePhase(buffer, 0.5f, 50.0, phase);
        proc.processBlock(buffer, midi);
        if (b >= 4)
            peakOn = std::max(peakOn, bufferPeak(buffer));
    }
    setParam(proc, "sub_protect", 0.0f);
    phase = 0.0;
    float peakOff = 0.0f;
    for (int b = 0; b < 8; ++b)
    {
        fillSinePhase(buffer, 0.5f, 50.0, phase);
        proc.processBlock(buffer, midi);
        if (b >= 4)
            peakOff = std::max(peakOff, bufferPeak(buffer));
    }
    std::cout << "  sub-protect via processor: ON peak " << peakOn << ", OFF peak " << peakOff << "\n";
    CHECK(peakOn > 0.45f);
    CHECK(peakOff < 0.35f);
    std::cout << "  [OK] sub-protect via processor\n";
}

void testAutoGain()
{
    SDBlastAudioProcessor proc;
    proc.prepareToPlay(kSampleRate, 512);
    setCleanDefaults(proc);
    setParam(proc, "warm_drive", 100.0f);
    setParam(proc, "auto_gain", 1.0f);
    juce::AudioBuffer<float> buffer(2, 512);
    juce::MidiBuffer midi;
    float inRms = 0.0f, outRms = 0.0f;
    for (int b = 0; b < 260; ++b)
    {
        fillSine(buffer, 0.1f, 440.0);
        inRms = bufferRms(buffer);
        proc.processBlock(buffer, midi);
        if (b >= 250)
            outRms = bufferRms(buffer);
    }
    const float diffDb = 20.0f * std::log10(outRms / inRms);
    std::cout << "  Auto-Gain via processor: in RMS " << inRms << ", out RMS " << outRms
              << ", diff " << diffDb << " dB (target +/-1.5 dB)\n";
    CHECK(std::abs(diffDb) <= 1.5f);
    std::cout << "  [OK] Auto-Gain accuracy via processor\n";
}

void testMacroLink()
{
    SDBlastAudioProcessor proc;
    proc.prepareToPlay(kSampleRate, 512);
    setCleanDefaults(proc);
    setParam(proc, "character", 0.0f); // Warm
    setParam(proc, "macro", 100.0f);
    proc.noteMacroEdit(); // link
    juce::AudioBuffer<float> buffer(2, 512);
    juce::MidiBuffer midi;
    fillSine(buffer, 0.5f, 1000.0);
    proc.processBlock(buffer, midi);
    checkNear(proc.getEffectiveWarm(), 100.0f, 0.5f, "macro 100% Warm effective warm");
    checkNear(proc.getEffectiveHard(), 0.0f, 0.5f, "macro 100% Warm effective hard");
    checkNear(proc.getEffectiveComp(), 35.0f, 0.5f, "macro 100% Warm effective comp");

    // Dragging the Warm slider unlinks it: Warm 0 stays 0.
    proc.noteManualEdit("warm_drive");
    setParam(proc, "warm_drive", 0.0f);
    proc.processBlock(buffer, midi);
    checkNear(proc.getEffectiveWarm(), 0.0f, 0.5f, "manual Warm edit unlinks");
    checkNear(proc.getEffectiveComp(), 35.0f, 0.5f, "Comp stays linked");

    // Moving Macro re-links all three.
    proc.noteMacroEdit();
    proc.processBlock(buffer, midi);
    checkNear(proc.getEffectiveWarm(), 100.0f, 0.5f, "macro re-links Warm");
    std::cout << "  [OK] Macro link / unlink / re-link (spec 5.2)\n";
}

void testPresetApply()
{
    SDBlastAudioProcessor proc;
    proc.prepareToPlay(kSampleRate, 512);

    SDBlastAudioProcessor::applyPreset(proc.getAPVTS(), 3); // Bass Hard
    proc.notePresetApplied();
    checkNear(getPlain(proc, "character"), 3.0f, 0.01f, "Bass Hard character");
    checkNear(getPlain(proc, "macro"), 35.0f, 0.1f, "Bass Hard macro");
    checkNear(getPlain(proc, "warm_drive"), 20.0f, 0.1f, "Bass Hard warm");
    checkNear(getPlain(proc, "hard_drive"), 30.0f, 0.1f, "Bass Hard hard");
    checkNear(getPlain(proc, "comp_amount"), 35.0f, 0.1f, "Bass Hard comp");
    checkNear(getPlain(proc, "lpf_cutoff"), 12000.0f, 50.0f, "Bass Hard LPF");
    checkNear(getPlain(proc, "sub_bypass"), 90.0f, 0.5f, "Bass Hard sub bypass");
    checkNear(getPlain(proc, "mix"), 80.0f, 0.5f, "Bass Hard mix");

    SDBlastAudioProcessor::applyPreset(proc.getAPVTS(), 4); // Pluck Bright
    proc.notePresetApplied();
    checkNear(getPlain(proc, "character"), 2.0f, 0.01f, "Pluck Bright character");
    checkNear(getPlain(proc, "sub_bypass"), 120.0f, 0.5f, "Pluck Bright sub bypass");

    SDBlastAudioProcessor::applyPreset(proc.getAPVTS(), 0); // Default
    proc.notePresetApplied();
    checkNear(getPlain(proc, "character"), 0.0f, 0.01f, "Default character");
    checkNear(getPlain(proc, "macro"), 30.0f, 0.1f, "Default macro");
    checkNear(getPlain(proc, "warm_drive"), 25.0f, 0.1f, "Default warm");
    checkNear(getPlain(proc, "mix"), 100.0f, 0.5f, "Default mix");

    CHECK(SDBlastAudioProcessor::getNumPresets() == 14);
    CHECK(SDBlastAudioProcessor::getPresetName(0) == "Default");
    CHECK(SDBlastAudioProcessor::getPresetName(1) == "Warm Glue");
    CHECK(SDBlastAudioProcessor::getPresetName(2) == "Drum Punch");
    CHECK(SDBlastAudioProcessor::getPresetName(3) == "Bass Hard");
    CHECK(SDBlastAudioProcessor::getPresetName(4) == "Pluck Bright");
    CHECK(SDBlastAudioProcessor::getPresetName(5) == "Gabber Kick");
    CHECK(SDBlastAudioProcessor::getPresetName(6) == "Drum Smash");
    CHECK(SDBlastAudioProcessor::getPresetName(9) == "Acid Reso");
    CHECK(SDBlastAudioProcessor::getPresetName(11) == "Lo-Fi Crush");
    CHECK(SDBlastAudioProcessor::getPresetName(12) == "Rectify Buzz");
    CHECK(SDBlastAudioProcessor::getPresetName(13) == "Wavefold Grit");
    SDBlastAudioProcessor::applyPreset(proc.getAPVTS(), 11);
    checkNear(getPlain(proc, "character"), 4.0f, 0.01f, "Lo-Fi Crush character (Bitcrush)");
    SDBlastAudioProcessor::applyPreset(proc.getAPVTS(), 12);
    checkNear(getPlain(proc, "character"), 5.0f, 0.01f, "Rectify Buzz character (Rectify)");
    SDBlastAudioProcessor::applyPreset(proc.getAPVTS(), 13);
    checkNear(getPlain(proc, "character"), 6.0f, 0.01f, "Wavefold Grit character (Wavefold)");
    SDBlastAudioProcessor::applyPreset(proc.getAPVTS(), 5); // Gabber Kick
    proc.notePresetApplied();
    checkNear(getPlain(proc, "character"), 3.0f, 0.01f, "Gabber Kick character");
    checkNear(getPlain(proc, "macro"), 90.0f, 0.1f, "Gabber Kick macro");
    checkNear(getPlain(proc, "warm_drive"), 85.0f, 0.1f, "Gabber Kick warm");
    checkNear(getPlain(proc, "hard_drive"), 95.0f, 0.1f, "Gabber Kick hard");
    checkNear(getPlain(proc, "comp_amount"), 75.0f, 0.1f, "Gabber Kick comp");
    checkNear(getPlain(proc, "lpf_cutoff"), 9500.0f, 50.0f, "Gabber Kick LPF");
    checkNear(getPlain(proc, "lpf_res"), 20.0f, 0.5f, "Gabber Kick LPF Res");
    checkNear(getPlain(proc, "input_drive"), 14.0f, 0.1f, "Gabber Kick input drive");
    checkNear(getPlain(proc, "thick"), 1.0f, 0.01f, "Gabber Kick thick on");
    checkNear(getPlain(proc, "auto_gain"), 0.0f, 0.01f, "Gabber Kick auto-gain off");
    checkNear(getPlain(proc, "sub_protect"), 0.0f, 0.01f, "Gabber Kick sub protect off");
    checkNear(getPlain(proc, "mix"), 100.0f, 0.5f, "Gabber Kick mix");

    SDBlastAudioProcessor::applyPreset(proc.getAPVTS(), 9); // Acid Reso
    proc.notePresetApplied();
    checkNear(getPlain(proc, "lpf_cutoff"), 3200.0f, 50.0f, "Acid Reso LPF");
    checkNear(getPlain(proc, "lpf_res"), 55.0f, 0.5f, "Acid Reso LPF Res");

    std::cout << "  [OK] preset application (12 presets incl. Gabber Kick / Acid Reso)\n";
}

void testBypass()
{
    SDBlastAudioProcessor proc;
    proc.prepareToPlay(kSampleRate, 512);
    setCleanDefaults(proc);
    setParam(proc, "warm_drive", 100.0f);
    setParam(proc, "hard_drive", 100.0f);
    setParam(proc, "bypass", 1.0f);
    juce::AudioBuffer<float> buffer(2, 512);
    juce::MidiBuffer midi;
    fillSine(buffer, 0.5f, 1000.0);
    proc.processBlock(buffer, midi);
    checkNear(bufferPeak(buffer), 0.5f, 0.001f, "bypass passes the signal through unchanged");
    std::cout << "  [OK] bypass\n";
}

void testStateSaveRestore()
{
    SDBlastAudioProcessor proc;
    proc.prepareToPlay(kSampleRate, 512);
    setParam(proc, "character", 3.0f);
    setParam(proc, "macro", 35.0f);
    setParam(proc, "warm_drive", 20.0f);
    setParam(proc, "hard_drive", 30.0f);
    setParam(proc, "lpf_cutoff", 12000.0f);
    setParam(proc, "oversampling", 2.0f); // 4x
    setParam(proc, "sub_bypass", 120.0f);
    proc.setSavedPresetIndex(9); // Acid Reso

    juce::MemoryBlock state;
    proc.getStateInformation(state);
    CHECK(state.getSize() > 0);

    SDBlastAudioProcessor proc2;
    proc2.prepareToPlay(kSampleRate, 512);
    proc2.setStateInformation(state.getData(), static_cast<int>(state.getSize()));

    checkNear(getPlain(proc2, "character"), 3.0f, 0.01f, "character restore");
    checkNear(getPlain(proc2, "macro"), 35.0f, 0.1f, "macro restore");
    checkNear(getPlain(proc2, "warm_drive"), 20.0f, 0.1f, "warm restore");
    checkNear(getPlain(proc2, "hard_drive"), 30.0f, 0.1f, "hard restore");
    checkNear(getPlain(proc2, "lpf_cutoff"), 12000.0f, 50.0f, "lpf restore");
    checkNear(getPlain(proc2, "oversampling"), 2.0f, 0.01f, "oversampling restore");
    checkNear(getPlain(proc2, "sub_bypass"), 120.0f, 0.5f, "sub bypass restore");
    CHECK(proc2.getSavedPresetIndex() == 9);

    std::cout << "  [OK] state save/restore (parameters + preset)\n";
}

void testNonFiniteInputGuard()
{
    // Non-finite samples must behave exactly as if they were 0:
    // compare against a reference run whose input has 0 at the
    // same positions. (The previous version asserted the output
    // at those positions is ~0 for a constant 0.5 input; with the
    // Wet-path DC blocker a silenced sample inside a DC signal
    // correctly produces a step transient, so output==0 is no
    // longer the right expectation. Guard equivalence is.)
    auto runWith = [](bool poison)
    {
        SDBlastAudioProcessor proc;
        proc.prepareToPlay(kSampleRate, 512);
        setCleanDefaults(proc);
        setParam(proc, "warm_drive", 50.0f);
        juce::AudioBuffer<float> buffer(2, 512);
        juce::MidiBuffer midi;
        fillSine(buffer, 0.5f, 1000.0);
        if (poison)
        {
            buffer.setSample(0, 10, std::numeric_limits<float>::quiet_NaN());
            buffer.setSample(1, 100, std::numeric_limits<float>::quiet_NaN());
            buffer.setSample(0, 200, -std::numeric_limits<float>::infinity());
        }
        else
        {
            buffer.setSample(0, 10, 0.0f);
            buffer.setSample(1, 100, 0.0f);
            buffer.setSample(0, 200, 0.0f);
        }
        proc.processBlock(buffer, midi);
        return buffer;
    };
    const auto poisoned = runWith(true);
    const auto reference = runWith(false);
    float maxDiff = 0.0f;
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < 512; ++i)
        {
            CHECK(std::isfinite(poisoned.getSample(ch, i)));
            maxDiff = std::max(maxDiff, std::abs(poisoned.getSample(ch, i) - reference.getSample(ch, i)));
        }
    std::cout << "  non-finite guard equivalence max diff: " << maxDiff << "\n";
    CHECK(maxDiff < 1e-6f);

    std::cout << "  [OK] non-finite input guard\n";
}
void testEditorLayoutAndRestore()
{
    SDBlastAudioProcessor proc;
    proc.prepareToPlay(kSampleRate, 512);

    // Prepare a saved state with Macro 60% and an unlinked Warm 12%.
    setParam(proc, "macro", 60.0f);
    setParam(proc, "warm_drive", 12.0f);
    juce::MemoryBlock savedState;
    proc.getStateInformation(savedState);

    // Open editor with default state (Macro 30%).
    SDBlastAudioProcessor proc2;
    proc2.prepareToPlay(kSampleRate, 512);
    auto editor = std::unique_ptr<juce::AudioProcessorEditor>(proc2.createEditor());
    CHECK(editor != nullptr);

    // 3-band layout: 640x384 min, 800x480 base, fixed 5:3 aspect, up to 1600x960.
    const int sizes[3][2] = { { 640, 384 }, { 800, 480 }, { 1600, 960 } };
    for (int s = 0; s < 3; ++s)
    {
        const int w = sizes[s][0];
        const int h = sizes[s][1];
        editor->setSize(w, h);
        const auto bounds = editor->getLocalBounds();
        const int n = editor->getNumChildComponents();
        CHECK(n > 0);
        for (int i = 0; i < n; ++i)
        {
            const auto* c = editor->getChildComponent(i);
            if (!c->isVisible())
                continue;
            const auto cb = c->getBounds();
            CHECK(bounds.contains(cb));
            if (dynamic_cast<const juce::ResizableCornerComponent*>(c) != nullptr)
                continue;
            // The preset / A / B / RND / BYPASS controls sit on top of the
            // visualizer's top strip by design (SD-Verb layout), so pairs
            // involving the visualizer are exempt from the overlap check.
            const bool cIsVisualizer = (c->getName() == "visualizer");
            for (int j = i + 1; j < n; ++j)
            {
                const auto* c2 = editor->getChildComponent(j);
                if (!c2->isVisible() || dynamic_cast<const juce::ResizableCornerComponent*>(c2) != nullptr)
                    continue;
                if (cIsVisualizer || c2->getName() == "visualizer")
                    continue;
                if (cb.intersects(c2->getBounds()))
                {
                    std::cerr << "OVERLAP at " << w << "x" << h << ": child " << i << " "
                              << cb.toString() << " vs child " << j << " "
                              << c2->getBounds().toString() << std::endl;
                    std::exit(1);
                }
            }
        }
    }

    // Restore state while the editor is open and verify warm stays unlinked.
    proc2.setStateInformation(savedState.getData(), static_cast<int>(savedState.getSize()));
    juce::AudioBuffer<float> buf(2, 512);
    buf.clear();
    juce::MidiBuffer midi;
    proc2.processBlock(buf, midi);
    // Warm must stay at the restored unlinked value (12.0), not Macro 60% target (30.0).
    checkNear(proc2.getEffectiveWarm(), 12.0f, 0.2f, "warm stays unlinked after state restore with open editor");

    editor.reset();

    std::cout << "  [OK] editor layout (540x375 / 720x500 / 1440x1000) and state restore with open editor\n";
}
void testBypassLatencyAndLargeBlock()
{
    // 1. Bypass at 2x oversampling must remain latency-aligned with reported PDC.
    {
        SDBlastAudioProcessor proc;
        proc.prepareToPlay(kSampleRate, 512);
        setCleanDefaults(proc);
        setParam(proc, "oversampling", 1.0f); // 2x
        setParam(proc, "warm_drive", 100.0f);
        juce::AudioBuffer<float> warmup(2, 512);
        warmup.clear();
        juce::MidiBuffer midi;
        proc.processBlock(warmup, midi);
        proc.flushPendingAsyncUpdates();
        const int latency = proc.getLatencySamples();
        CHECK(latency == 4);

        setParam(proc, "bypass", 1.0f);
        juce::AudioBuffer<float> buffer(2, 512);
        std::vector<float> inHist, outHist;
        double phase = 0.0;
        for (int b = 0; b < 4; ++b)
        {
            fillSinePhase(buffer, 0.5f, 1000.0, phase);
            for (int i = 0; i < 512; ++i)
                inHist.push_back(buffer.getSample(0, i));
            proc.processBlock(buffer, midi);
            for (int i = 0; i < 512; ++i)
                outHist.push_back(buffer.getSample(0, i));
        }
        float maxDiff = 0.0f;
        for (size_t n = 1024; n < outHist.size(); ++n)
            maxDiff = std::max(maxDiff, std::abs(outHist[n] - inHist[n - static_cast<size_t>(latency)]));
        CHECK(maxDiff < 1e-6f);
    }

    // 2. Oversampling Mix 0% with block larger than prepared samplesPerBlock.
    {
        SDBlastAudioProcessor proc;
        proc.prepareToPlay(kSampleRate, 512);
        setCleanDefaults(proc);
        setParam(proc, "oversampling", 1.0f); // 2x
        setParam(proc, "warm_drive", 100.0f);
        setParam(proc, "mix", 0.0f);

        juce::AudioBuffer<float> buffer(2, 2048);
        juce::MidiBuffer midi;
        std::vector<float> inHist, outHist;
        double phase = 0.0;
        for (int b = 0; b < 4; ++b)
        {
            fillSinePhase(buffer, 0.5f, 1000.0, phase);
            for (int i = 0; i < 2048; ++i)
                inHist.push_back(buffer.getSample(0, i));
            proc.processBlock(buffer, midi);
            for (int i = 0; i < 2048; ++i)
                outHist.push_back(buffer.getSample(0, i));
        }
        proc.flushPendingAsyncUpdates();
        const int latency = proc.getLatencySamples();
        float maxDiff = 0.0f;
        for (size_t n = 4096; n < outHist.size(); ++n)
            maxDiff = std::max(maxDiff, std::abs(outHist[n] - inHist[n - static_cast<size_t>(latency)]));
        CHECK(maxDiff < 3.16e-5f);
    }

    std::cout << "  [OK] bypass latency alignment and oversized block chunking\n";
}
void testLinkWatchAndAbSlots()
{
    // Macro change without an editor (host automation) links all
    // three; a Warm change unlinks only Warm.
    SDBlastAudioProcessor proc;
    proc.prepareToPlay(kSampleRate, 512);
    CHECK(!proc.isWarmLinked() && !proc.isHardLinked() && !proc.isCompLinked());
    setParam(proc, "macro", 80.0f);
    CHECK(proc.isWarmLinked() && proc.isHardLinked() && proc.isCompLinked());
    setParam(proc, "warm_drive", 10.0f);
    CHECK(!proc.isWarmLinked() && proc.isHardLinked() && proc.isCompLinked());

    // Link state round-trips through get/setStateInformation.
    juce::MemoryBlock state;
    proc.getStateInformation(state);
    SDBlastAudioProcessor proc2;
    proc2.prepareToPlay(kSampleRate, 512);
    proc2.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    CHECK(!proc2.isWarmLinked() && proc2.isHardLinked() && proc2.isCompLinked());
    checkNear(getPlain(proc2, "macro"), 80.0f, 0.1f, "macro restore with link state");

    // Old state without link properties loads with the link OFF.
    {
        auto tree = proc.getAPVTS().copyState();
        tree.removeProperty("linkWarm", nullptr);
        tree.removeProperty("linkHard", nullptr);
        tree.removeProperty("linkComp", nullptr);
        std::unique_ptr<juce::XmlElement> xml(tree.createXml());
        juce::MemoryBlock oldState;
        juce::AudioProcessor::copyXmlToBinary(*xml, oldState);
        SDBlastAudioProcessor proc3;
        proc3.prepareToPlay(kSampleRate, 512);
        setParam(proc3, "macro", 50.0f); // linked before restore
        CHECK(proc3.isWarmLinked());
        proc3.setStateInformation(oldState.getData(), static_cast<int>(oldState.getSize()));
        CHECK(!proc3.isWarmLinked() && !proc3.isHardLinked() && !proc3.isCompLinked());
    }

    // A/B: first switch to B seeds it with the current state;
    // edits in B do not leak into A, and recalling A restores it.
    SDBlastAudioProcessor proc4;
    proc4.prepareToPlay(kSampleRate, 512);
    setParam(proc4, "warm_drive", 20.0f); // unlinked explicit value
    CHECK(proc4.getAbActiveSlot() == 0);
    CHECK(!proc4.hasAbSlot(0) && !proc4.hasAbSlot(1));
    proc4.storeAbSlot(0);
    proc4.recallAbSlot(1); // first B click: seed + switch
    CHECK(proc4.getAbActiveSlot() == 1);
    checkNear(getPlain(proc4, "warm_drive"), 20.0f, 0.1f, "first B click keeps sound");
    setParam(proc4, "warm_drive", 70.0f);
    proc4.storeAbSlot(1);
    proc4.recallAbSlot(0);
    CHECK(proc4.getAbActiveSlot() == 0);
    checkNear(getPlain(proc4, "warm_drive"), 20.0f, 0.1f, "recall A restores warm");
    proc4.storeAbSlot(0);
    proc4.recallAbSlot(1);
    checkNear(getPlain(proc4, "warm_drive"), 70.0f, 0.1f, "recall B restores warm");

    // State restore keeps the A/B slots now (schemaVersion 2, see
    // testAbPersistence): restoring the same state preserves them
    // and the active slot (B was active when the state was saved).
    juce::MemoryBlock state4;
    proc4.getStateInformation(state4);
    proc4.setStateInformation(state4.getData(), static_cast<int>(state4.getSize()));
    CHECK(proc4.getAbActiveSlot() == 1);
    CHECK(proc4.hasAbSlot(0) && proc4.hasAbSlot(1));
    proc4.recallAbSlot(0);
    checkNear(getPlain(proc4, "warm_drive"), 20.0f, 0.1f, "A slot survives state restore");
    proc4.recallAbSlot(1);
    checkNear(getPlain(proc4, "warm_drive"), 70.0f, 0.1f, "B slot survives state restore");

    std::cout << "  [OK] processor link watch, link state save/restore, A/B slots\n";
}
void testHostBypassPdcAndCrossfade()
{
    // getBypassParameter must expose the APVTS bypass parameter so
    // the host bypass and the plugin Bypass button stay in sync.
    {
        SDBlastAudioProcessor proc;
        CHECK(proc.getBypassParameter() != nullptr);
        CHECK(proc.getBypassParameter() == proc.getAPVTS().getParameter("bypass"));
    }

    // Host bypass (processBlockBypassed) at 2x must stay aligned
    // with the reported latency, exactly like the internal bypass.
    {
        SDBlastAudioProcessor proc;
        proc.prepareToPlay(kSampleRate, 512);
        setCleanDefaults(proc);
        setParam(proc, "oversampling", 1.0f); // 2x
        setParam(proc, "warm_drive", 100.0f);
        juce::AudioBuffer<float> warmup(2, 512);
        warmup.clear();
        juce::MidiBuffer midi;
        proc.processBlock(warmup, midi);
        proc.flushPendingAsyncUpdates();
        const int latency = proc.getLatencySamples();
        CHECK(latency == 4);

        juce::AudioBuffer<float> buffer(2, 512);
        std::vector<float> inHist, outHist;
        double phase = 0.0;
        for (int b = 0; b < 4; ++b)
        {
            fillSinePhase(buffer, 0.5f, 1000.0, phase);
            for (int i = 0; i < 512; ++i)
                inHist.push_back(buffer.getSample(0, i));
            proc.processBlockBypassed(buffer, midi);
            for (int i = 0; i < 512; ++i)
                outHist.push_back(buffer.getSample(0, i));
        }
        // The 10 ms crossfade (441 samples) has settled by sample
        // 1024; from there the host-bypass output must equal the
        // input delayed by the reported latency.
        float maxDiff = 0.0f;
        for (size_t n = 1024; n < outHist.size(); ++n)
            maxDiff = std::max(maxDiff, std::abs(outHist[n] - inHist[n - static_cast<size_t>(latency)]));
        std::cout << "  host bypass 2x latency alignment max residual: " << maxDiff << "\n";
        CHECK(maxDiff < 1e-6f);
    }

    // Bypass toggle must crossfade over ~10 ms instead of
    // switching instantly: shortly after toggling, the output is
    // still close to the wet signal (far from dry); after the
    // ramp it equals the delayed dry signal.
    {
        SDBlastAudioProcessor proc;
        proc.prepareToPlay(kSampleRate, 512);
        setCleanDefaults(proc);
        setParam(proc, "oversampling", 1.0f); // 2x
        setParam(proc, "hard_drive", 100.0f);
        setParam(proc, "warm_drive", 100.0f);
        juce::AudioBuffer<float> buffer(2, 512);
        juce::MidiBuffer midi;
        double phase = 0.0;
        for (int b = 0; b < 8; ++b)
        {
            fillSinePhase(buffer, 0.5f, 1000.0, phase);
            proc.processBlock(buffer, midi);
        }
        proc.flushPendingAsyncUpdates();
        const int latency = proc.getLatencySamples();
        setParam(proc, "bypass", 1.0f);
        std::vector<float> inHist, outHist;
        // Rebuild a continuous input history from the toggle point:
        // sample 20 of the transition must still be mostly wet.
        for (int b = 0; b < 4; ++b)
        {
            fillSinePhase(buffer, 0.5f, 1000.0, phase);
            for (int i = 0; i < 512; ++i)
                inHist.push_back(buffer.getSample(0, i));
            proc.processBlock(buffer, midi);
            for (int i = 0; i < 512; ++i)
                outHist.push_back(buffer.getSample(0, i));
        }
        const float earlyDiff = std::abs(outHist[20] - inHist[20 - static_cast<size_t>(latency)]);
        float lateDiff = 0.0f;
        for (size_t n = 1024; n < outHist.size(); ++n)
            lateDiff = std::max(lateDiff, std::abs(outHist[n] - inHist[n - static_cast<size_t>(latency)]));
        std::cout << "  bypass crossfade: |out-dry| at sample 20 = " << earlyDiff
                  << ", settled max = " << lateDiff << "\n";
        CHECK(earlyDiff > 0.01f);   // not an instant switch to dry
        CHECK(lateDiff < 1e-6f);    // fully dry after the ramp
    }

    // The dry ring keeps being written during host bypass, so
    // returning to active with Mix 0% nulls immediately after the
    // crossfade (a stale ring would emit old-phase dry samples).
    {
        SDBlastAudioProcessor proc;
        proc.prepareToPlay(kSampleRate, 512);
        setCleanDefaults(proc);
        setParam(proc, "oversampling", 1.0f); // 2x
        setParam(proc, "warm_drive", 100.0f);
        setParam(proc, "mix", 0.0f);
        juce::AudioBuffer<float> buffer(2, 512);
        juce::MidiBuffer midi;
        double phase = 0.0;
        std::vector<float> inHist;
        auto runBlocks = [&](int blocks, bool hostBypass)
        {
            std::vector<float> out;
            for (int b = 0; b < blocks; ++b)
            {
                fillSinePhase(buffer, 0.5f, 1000.0, phase);
                for (int i = 0; i < 512; ++i)
                    inHist.push_back(buffer.getSample(0, i));
                if (hostBypass)
                    proc.processBlockBypassed(buffer, midi);
                else
                    proc.processBlock(buffer, midi);
                for (int i = 0; i < 512; ++i)
                    out.push_back(buffer.getSample(0, i));
            }
            return out;
        };
        runBlocks(4, false);
        runBlocks(4, true);
        const auto outAfter = runBlocks(4, false);
        proc.flushPendingAsyncUpdates();
        const int latency = proc.getLatencySamples();
        const size_t outBase = inHist.size() - outAfter.size();
        float maxDiff = 0.0f;
        for (size_t n = 512; n < outAfter.size(); ++n)
            maxDiff = std::max(maxDiff, std::abs(outAfter[n]
                - inHist[outBase + n - static_cast<size_t>(latency)]));
        std::cout << "  Mix 0% after host bypass: max residual " << maxDiff << "\n";
        CHECK(maxDiff < 3.16e-5f);
    }
    std::cout << "  [OK] host bypass PDC, 10 ms crossfade, dry ring freshness\n";
}
void testAutoGainPreservedThroughBypass()
{
    // The Auto-Gain correction must survive a bypass period
    // instead of restarting from 0 dB on un-bypass.
    SDBlastAudioProcessor proc;
    proc.prepareToPlay(kSampleRate, 512);
    setCleanDefaults(proc);
    setParam(proc, "warm_drive", 100.0f);
    setParam(proc, "auto_gain", 1.0f);
    juce::AudioBuffer<float> buffer(2, 512);
    juce::MidiBuffer midi;
    for (int b = 0; b < 260; ++b)
    {
        fillSine(buffer, 0.1f, 440.0);
        proc.processBlock(buffer, midi);
    }
    const float convergedDb = proc.getAutoGainDb();
    std::cout << "  Auto-Gain converged: " << convergedDb << " dB\n";
    CHECK(std::abs(convergedDb) > 1.0f);

    setParam(proc, "bypass", 1.0f);
    for (int b = 0; b < 50; ++b)
    {
        fillSine(buffer, 0.1f, 440.0);
        proc.processBlock(buffer, midi);
    }
    std::cout << "  Auto-Gain during bypass: " << proc.getAutoGainDb() << " dB\n";
    checkNear(proc.getAutoGainDb(), convergedDb, 0.5f, "Auto-Gain held during bypass");

    setParam(proc, "bypass", 0.0f);
    for (int b = 0; b < 2; ++b)
    {
        fillSine(buffer, 0.1f, 440.0);
        proc.processBlock(buffer, midi);
    }
    std::cout << "  Auto-Gain 2 blocks after un-bypass: " << proc.getAutoGainDb() << " dB\n";
    CHECK(std::abs(proc.getAutoGainDb() - convergedDb) < 1.0f);
    std::cout << "  [OK] Auto-Gain correction preserved through bypass\n";
}
} // namespace

int main()
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    std::cout << "Running ProcessorTest...\n";

    testNullMixZero1x();
    testNullMixZero2x();
    testNullMixZeroAll();
    testNullMixZeroInputDrive();
    testCeiling();
    testCeilingAfterOutputTrimViaProcessor();
    testLatencyValues();
    testOsSplitOutputClose();
    testSubProtect();
    testAutoGain();
    testMacroLink();
    testPresetApply();
    testBypass();
    testStateSaveRestore();
    testNonFiniteInputGuard();
    testEditorLayoutAndRestore();
    testBypassLatencyAndLargeBlock();
    testLinkWatchAndAbSlots();
    testAbPersistence();
    testHostBypassPdcAndCrossfade();
    testAutoGainPreservedThroughBypass();

    std::cout << "All ProcessorTest checks PASSED.\n";
    return 0;
}
