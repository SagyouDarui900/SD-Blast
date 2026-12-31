// SD-Blast DSP core (header-only, std-only, no JUCE dependency).
//
// Clean-room implementation of the SD-Blast v1.0 spec (see
// SD-Blast-spec-v1.md). No code, preset data or binary data from any
// existing plugin was used.
//
// Signal flow (per sample, at the rate the engine is prepared at):
//   input gain -> low mono (optional, 140 Hz) -> sub-protect split
//   (Linkwitz-Riley 2nd-order low-pass; the low band bypasses the
//   Hard clip / LPF / compressor but gets Sub Warm saturation when
//   enabled) -> Warm (tanh soft saturation with an odd-symmetric
//   x*|x| drive term) and Hard (asymmetric hard clip, or Bitcrush /
//   Rectify / Wavefold for Characters 4/5/6) blended in parallel ->
//   resonant low-pass -> linked compressor -> recombine -> DC
//   blocker (1st-order, 5 Hz, Wet path only) -> safety limiter
//   (-0.2 dBFS, 100 ms release, plus a hard clamp that guarantees
//   the ceiling) -> Auto-Gain (RMS, 400 ms window, 100 ms smoothing,
//   +/-12 dB, slew-limited to 12 dB/s) -> Dry/Wet mix -> output
//   trim -> Safety Ceiling (final clamp: the output never exceeds
//   the ceiling, whatever the Output trim is).
//
// The DC blocker sits after recombination and before the limiter,
// on the Wet path only. The asymmetric Hard clip (negative limit
// 75% of the positive limit) generates a DC offset from symmetric
// input (0.125 * hardPos in the fully-clipped square-wave limit);
// the blocker removes it before the limiter detector. The Dry path
// never passes through the blocker, so Mix 0% still returns the
// input unchanged. Warm does not need the blocker for its own
// sake: x + a*x*|x| is an odd function and tanh is odd, so their
// composition is odd and produces no DC (and no even harmonics)
// from a symmetric input.
//
// The dry signal for the mix is the raw input (before input gain),
// so Mix 0% returns the input unchanged (when output trim is 0 dB).
//
// Oversampling note: the host wrapper (PluginProcessor) upsamples
// the crush stages only (input gain, low mono, sub-protect split,
// Warm / Hard, character shelf, low-band Warm, resonant LPF) with
// juce::dsp::Oversampling. The compressor, limiter, Auto-Gain and
// Mix / Output run at the base rate (audit fix 2026-12-22: before,
// the whole engine ran at the oversampled rate, which wasted CPU
// on the dynamics stages). All time-based parameters (attack,
// release, RMS windows) are converted from the rate of the stage
// they belong to, so their behaviour in milliseconds is unchanged.
// The crush stage and the dynamics stage are separate entry points
// (processCrush / processDynamics); process() runs both at the
// base rate (1x) with output near-identical to the pre-split
// single pass (see testOneXOutputIdentity: the input-RMS estimate
// now sees the remainder of the current block, so the Auto-Gain
// target differs by about 6e-6). At 2x/4x/8x the dynamics stages
// run at the base rate, so the output differs slightly from the
// pre-split build (see testOsSplitOutputClose); the difference is
// a rate change, not a parameter change, and needs a listening
// check on the real machine.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace sdblast
{

// Macro 100% targets per character (spec section 5.1):
// { Warm, Hard, Comp } in percent. Characters 4/5/6 (Bitcrush /
// Rectify / Wavefold, audit fix 2026-12-22) are aggressive crush
// flavours: their targets are initial values and need a listening
// check on the real machine.
struct MacroTargets
{
    float warm = 0.0f;
    float hard = 0.0f;
    float comp = 0.0f;
};

inline MacroTargets macroTargets(int character) noexcept
{
    switch (character)
    {
        case 0: return { 100.0f,  0.0f, 35.0f }; // Warm
        case 1: return { 50.0f, 40.0f, 60.0f }; // Punch
        case 2: return { 30.0f, 50.0f, 40.0f }; // Bright
        case 3: return { 50.0f, 80.0f, 60.0f }; // Hard
        case 4: return { 30.0f, 80.0f, 50.0f }; // Bitcrush
        case 5: return { 20.0f, 90.0f, 40.0f }; // Rectify
        case 6: return { 40.0f, 70.0f, 50.0f }; // Wavefold
        default: return { 100.0f, 0.0f, 35.0f };
    }
}

// Hard-path shaper per character (audit fix 2026-12-22): 0 is the
// classic asymmetric hard clip, 1 Bitcrush, 2 Rectify, 3 Wavefold.
// Out-of-range characters fall back to the classic clip.
inline int hardShaperForCharacter(int character) noexcept
{
    switch (character)
    {
        case 4: return 1; // Bitcrush
        case 5: return 2; // Rectify
        case 6: return 3; // Wavefold
        default: return 0;
    }
}

// Character tone shelf (frequency, gain dB). The new shaper
// characters share the Hard shelf (Bitcrush / Rectify) or the
// Bright shelf (Wavefold); the values are initial and need a
// listening check. Shared by the engine and the visualizer so the
// drawn curve cannot drift from the audio path.
inline void charShelf(int character, float& freqHz, float& gainDb) noexcept
{
    switch (character)
    {
        case 1: freqHz = 2200.0f; gainDb = 1.5f; break; // Punch
        case 2: freqHz = 3500.0f; gainDb = 3.0f; break; // Bright
        case 3: freqHz = 2500.0f; gainDb = 2.0f; break; // Hard
        case 4: freqHz = 2500.0f; gainDb = 2.0f; break; // Bitcrush
        case 5: freqHz = 2500.0f; gainDb = 2.0f; break; // Rectify
        case 6: freqHz = 3500.0f; gainDb = 3.0f; break; // Wavefold
        default: freqHz = 3000.0f; gainDb = 0.0f; break; // Warm: no shelf
    }
}

// One-knob compressor mapping (spec section 5.4). Linear interpolation
// between the 0% / 50% / 100% anchor points.
struct CompParams
{
    float ratio = 1.0f;
    float thresholdDb = 0.0f;
    float attackMs = 10.0f;
    float releaseMs = 150.0f;
};

inline CompParams compParams(float compAmount, bool thick, int character = 0) noexcept
{
    const float a = std::clamp(compAmount, 0.0f, 100.0f) / 100.0f;
    CompParams p;
    if (a <= 0.5f)
    {
        const float t = a / 0.5f;
        p.ratio = 1.0f + t * (4.0f - 1.0f);
        p.thresholdDb = 0.0f + t * (-12.0f - 0.0f);
        p.attackMs = 10.0f + t * (7.0f - 10.0f);
    }
    else
    {
        const float t = (a - 0.5f) / 0.5f;
        p.ratio = 4.0f + t * (8.0f - 4.0f);
        p.thresholdDb = -12.0f + t * (-24.0f - (-12.0f));
        p.attackMs = 7.0f + t * (5.0f - 7.0f);
    }
    if (character == 1) // Punch: slower attack lets drum transients snap through
        p.attackMs += 6.0f;
    p.releaseMs = 150.0f;
    if (thick)
    {
        p.ratio *= 1.5f;
        p.thresholdDb -= 6.0f;
        p.releaseMs = 250.0f;
    }
    return p;
}

struct BlastSettings
{
    int   character = 0;        // 0 Warm, 1 Punch, 2 Bright, 3 Hard,
                                // 4 Bitcrush, 5 Rectify, 6 Wavefold
    float macro = 30.0f;        // 0 .. 100 % (used by the wrapper to derive
                                // the effective Warm/Hard/Comp values)
    float inputDriveDb = 0.0f;  // -24 .. +24 dB
    bool  subProtect = true;
    float subBypassHz = 90.0f;  // 40 .. 200 Hz
    // Low-band Warm amount (audit fix 2026-12-22): 0 = the protected
    // low band passes clean, 0.5 = the previous always-on 50% blend.
    float subWarmAmount = 0.5f; // 0 .. 1
    bool  lowMono = false;      // 140 Hz fixed
    float warmDrive = 25.0f;    // 0 .. 100 % (effective value)
    float hardDrive = 0.0f;     // 0 .. 100 % (effective value)
    float lpfCutoffHz = 20000.0f; // 20 .. 20000 Hz
    float lpfRes = 0.0f;        // 0 .. 100 %
    float compAmount = 25.0f;   // 0 .. 100 % (effective value)
    bool  thick = false;
    int   oversampling = 2;     // 1, 2, 4 or 8 (handled by the wrapper)
    bool  autoGain = true;
    int   safetyCeiling = 1;    // 0 = Off, 1 = -0.2 dB
    float mix = 100.0f;         // 0 .. 100 %
    float outputDb = 0.0f;      // -24 .. +12 dB
    bool  macroPreDrive = true; // true when Macro drives crush pre-gain
    // The oversampling wrapper applies Mix / Output itself (against
    // the integer-delayed dry signal) and sets this to false. The
    // engine still tracks the Mix / Output smoothing targets, so
    // switching back to 1x does not ramp from 100% / 0 dB.
    bool  applyMixAndOutput = true;
};

// GR meter release (review §3.2): the meter falls with a 150 ms time
// constant, so the fall time does not depend on block size or sample
// rate. Returns the per-block one-pole coefficient for a block of
// numSamples at the dynamics-stage (base) rate: after one time
// constant of audio the meter has fallen to 1/e of its peak.
inline float grReleaseCoeff(int numSamples, double baseRate) noexcept
{
    constexpr float kGrReleaseSec = 0.15f;
    return std::exp(-static_cast<float>(numSamples)
                    / (kGrReleaseSec * static_cast<float>(baseRate)));
}

class BlastEngine
{
public:
    void prepare(double maxSampleRate, int maxBlockSize)
    {
        maxSampleRate_ = std::max(8000.0, maxSampleRate);
        maxBlockSize_ = std::max(1, maxBlockSize);
        sampleRate_ = maxSampleRate_;
        baseRate_ = maxSampleRate_;
        dryL_.assign(static_cast<size_t>(maxBlockSize_), 0.0f);
        dryR_.assign(static_cast<size_t>(maxBlockSize_), 0.0f);
        lowL_.assign(static_cast<size_t>(maxBlockSize_), 0.0f);
        lowR_.assign(static_cast<size_t>(maxBlockSize_), 0.0f);
        reset();
        updateSampleRateCoefficients();
        recomputeTargets();
    }

    // Crush-stage rate (base rate x oversampling factor). The
    // wrapper calls this on oversampling factor switches.
    void setSampleRate(double sampleRate) noexcept
    {
        const double clamped = std::max(8000.0, sampleRate);
        if (clamped != sampleRate_)
        {
            sampleRate_ = clamped;
            updateSampleRateCoefficients();
        }
    }

    // Base (host) rate: the dynamics stage (compressor, limiter,
    // Auto-Gain, DC blocker) runs at this rate. Set once in
    // prepareToPlay; it never changes during a session.
    void setBaseRate(double sampleRate) noexcept
    {
        const double clamped = std::max(8000.0, sampleRate);
        if (clamped != baseRate_)
        {
            baseRate_ = clamped;
            updateSampleRateCoefficients();
        }
    }

    static constexpr float kMaxSafeSample = 1.0e6f;

    static float sanitizeSample(float x) noexcept
    {
        return std::isfinite(x) ? std::clamp(x, -kMaxSafeSample, kMaxSafeSample) : 0.0f;
    }

    static float finiteOr(float x, float fallback) noexcept
    {
        return std::isfinite(x) ? x : fallback;
    }

    void setSettings(const BlastSettings& s) noexcept
    {
        BlastSettings next = s;
        next.character = std::clamp(s.character, 0, 6);
        next.macro = std::clamp(finiteOr(s.macro, 30.0f), 0.0f, 100.0f);
        next.inputDriveDb = std::clamp(finiteOr(s.inputDriveDb, 0.0f), -24.0f, 24.0f);
        next.subBypassHz = std::clamp(finiteOr(s.subBypassHz, 90.0f), 40.0f, 200.0f);
        next.subWarmAmount = std::clamp(finiteOr(s.subWarmAmount, 0.5f), 0.0f, 1.0f);
        next.warmDrive = std::clamp(finiteOr(s.warmDrive, 25.0f), 0.0f, 100.0f);
        next.hardDrive = std::clamp(finiteOr(s.hardDrive, 0.0f), 0.0f, 100.0f);
        next.lpfCutoffHz = std::clamp(finiteOr(s.lpfCutoffHz, 20000.0f), 20.0f, 20000.0f);
        next.lpfRes = std::clamp(finiteOr(s.lpfRes, 0.0f), 0.0f, 100.0f);
        next.compAmount = std::clamp(finiteOr(s.compAmount, 25.0f), 0.0f, 100.0f);
        next.oversampling = std::clamp(s.oversampling, 1, 8);
        next.safetyCeiling = std::clamp(s.safetyCeiling, 0, 1);
        next.mix = std::clamp(finiteOr(s.mix, 100.0f), 0.0f, 100.0f);
        next.outputDb = std::clamp(finiteOr(s.outputDb, 0.0f), -24.0f, 12.0f);

        const bool coeffDirty = !coeffsValid_
            || next.subBypassHz != settings_.subBypassHz
            || next.lpfCutoffHz != settings_.lpfCutoffHz
            || next.lpfRes != settings_.lpfRes
            || next.compAmount != settings_.compAmount
            || next.thick != settings_.thick
            || next.character != settings_.character;
        // Smoother targets (dB -> linear conversions etc.) are
        // cached and recomputed only when a field they depend on
        // changed. setSettings() is called every block by the
        // wrapper, but with unchanged settings this costs only the
        // comparisons below (no pow/exp in process()).
        const bool targetsDirty = !targetsValid_
            || next.inputDriveDb != settings_.inputDriveDb
            || next.outputDb != settings_.outputDb
            || next.mix != settings_.mix
            || next.warmDrive != settings_.warmDrive
            || next.hardDrive != settings_.hardDrive
            || next.subWarmAmount != settings_.subWarmAmount
            || next.macro != settings_.macro
            || next.macroPreDrive != settings_.macroPreDrive
            || next.safetyCeiling != settings_.safetyCeiling
            || next.thick != settings_.thick
            || next.autoGain != settings_.autoGain
            || next.character != settings_.character
            || next.compAmount != settings_.compAmount;
        settings_ = next;
        hardShaper_ = hardShaperForCharacter(settings_.character);
        if (coeffDirty)
            updateParameterCoefficients();
        if (targetsDirty)
            recomputeTargets();
    }

    void reset() noexcept
    {
        for (auto& b : subLp_) b.reset();
        for (auto& b : subHp_) b.reset();
        for (auto& b : monoLp_) b.reset();
        for (auto& b : monoHp_) b.reset();
        for (auto& b : lpf_) b.reset();
        for (auto& b : charFilter_) b.reset();
        dcL_.reset();
        dcR_.reset();
        compEnv_ = 0.0f;
        dryCopyValid_ = false;
        compGain_ = 1.0f;
        compTarget_ = 1.0f;
        compControlCounter_ = 0;
        agCounter_ = 0;
        limiterGain_ = 1.0f;
        inSq_ = 0.0f;
        outSq_ = 0.0f;
        autoGainDb_ = 0.0f;
        lastAutoGainDb_ = 0.0f;
        agGainLin_ = 1.0f;
        smoothedGrDb_ = 0.0f;
        prevSubProtect_ = false;
        prevLowMono_ = false;
        prevCharActive_ = false;
        // Parameter smoothers (and biquad coefficients) snap to their
        // targets on the first process() after a reset, so prepare /
        // un-bypass / factor switches start from the current settings
        // instead of ramping from stale values. Changes after that
        // are smoothed per sample (10 ms time constant).
        crushPrimed_ = false;
        dynPrimed_ = false;
    }

    // Reset all filter / envelope state but keep the Auto-Gain
    // correction (and its RMS estimates), so returning from bypass
    // does not restart the correction from 0 dB and re-converge
    // audibly. Used by the wrapper on bypass entry and on
    // oversampling factor switches.
    void resetPreservingAutoGain() noexcept
    {
        const float savedDb = autoGainDb_;
        const float savedLastDb = lastAutoGainDb_;
        const float savedInSq = inSq_;
        const float savedOutSq = outSq_;
        reset();
        autoGainDb_ = savedDb;
        lastAutoGainDb_ = savedLastDb;
        inSq_ = savedInSq;
        outSq_ = savedOutSq;
        agGainLin_ = std::exp2(savedDb * kLog2_10Over20);
    }

    // Advance one smoother; returns true when it has converged
    // (snapped exactly onto the target). The snap threshold is
    // relative so large targets (Comp Amount 0..100, gains up
    // to ~16) converge in the same number of samples as small
    // ones. alpha is the stage's 10 ms one-pole step.
    static bool advanceSmoother(float& value, float target, float alpha) noexcept
    {
        const float eps = 1e-6f * std::max(1.0f, std::abs(target));
        if (std::abs(target - value) <= eps)
        {
            value = target;
            return true;
        }
        value += (target - value) * alpha;
        if (std::abs(target - value) <= eps)
        {
            value = target;
            return true;
        }
        return false;
    }

    // Hard-path shaper for the current character (see
    // hardShaperForCharacter): the classic asymmetric clip, or
    // Bitcrush / Rectify / Wavefold for Characters 4/5/6. Uses the
    // smoothed Hard drive and character gain.
    float shapeHard(float x) noexcept
    {
        return hardShapeMode(x, smHardW_, hardShaper_, smHardCharGain_);
    }

    // Crush stage (oversampled rate): input gain -> low mono ->
    // sub-protect split -> Warm / Hard in parallel -> character
    // shelf -> low-band Warm -> resonant LPF. Writes the high band
    // into left/right and the low band into lowL/lowR. The input
    // RMS (Auto-Gain) is updated here from the raw input, and the
    // Dry copy for the Mix is made here when the engine applies
    // Mix / Output itself (1x path; the wrapper applies Mix /
    // Output itself at 2x/4x/8x). No allocation, no locks.
    void processCrush(float* left, float* right, int numSamples, float* lowL, float* lowR) noexcept
    {
        if (left == nullptr || right == nullptr || numSamples <= 0)
            return;
        if (static_cast<size_t>(numSamples) > dryL_.size())
            return; // caller prepared for a smaller block; never overrun

        if (!crushPrimed_)
        {
            smInGain_ = tInGain_;
            smWarmW_ = tWarmW_;
            smHardW_ = tHardW_;
            smPreDrive_ = tPreDrive_;
            smWarmAsymFactor_ = tWarmAsymFactor_;
            smHardCharGain_ = tHardCharGain_;
            smSubWarmAmount_ = settings_.subWarmAmount;
            prevSubProtect_ = settings_.subProtect;
            prevLowMono_ = settings_.lowMono;
            prevCharActive_ = (tWarmW_ + tHardW_ > 0.0f || settings_.compAmount > 0.0f) && !charTargetBypass_;
            for (auto& b : subLp_) b.snapCoeffs();
            for (auto& b : subHp_) b.snapCoeffs();
            for (auto& b : lpf_) b.snapCoeffs();
            for (auto& b : charFilter_) b.snapCoeffs();
            coeffsMoving_ = false;
            crushSmoothersMoving_ = false;
            recomputeDerived();
            crushPrimed_ = true;
        }

        const bool needDryCopy = settings_.applyMixAndOutput
            && (tMix_ < 1.0f || smMix_ < 0.999999f);
        dryCopyValid_ = needDryCopy;

        for (int n = 0; n < numSamples; ++n)
        {
            float inL = sanitizeSample(left[n]);
            float inR = sanitizeSample(right[n]);
            if (std::abs(inL) < 1e-18f) inL = 0.0f;
            if (std::abs(inR) < 1e-18f) inR = 0.0f;

            if (needDryCopy)
            {
                dryL_[static_cast<size_t>(n)] = inL;
                dryR_[static_cast<size_t>(n)] = inR;
            }

            // Advance the crush parameter smoothers and interpolate
            // the biquad coefficients toward their targets. Both
            // loops stop as soon as everything has converged
            // (steady state costs two branch checks per sample).
            if (crushSmoothersMoving_)
            {
                bool allConverged = true;
                allConverged &= advanceSmoother(smInGain_, tInGain_, smoothAlphaCrush_);
                allConverged &= advanceSmoother(smWarmW_, tWarmW_, smoothAlphaCrush_);
                allConverged &= advanceSmoother(smHardW_, tHardW_, smoothAlphaCrush_);
                allConverged &= advanceSmoother(smPreDrive_, tPreDrive_, smoothAlphaCrush_);
                allConverged &= advanceSmoother(smWarmAsymFactor_, tWarmAsymFactor_, smoothAlphaCrush_);
                allConverged &= advanceSmoother(smHardCharGain_, tHardCharGain_, smoothAlphaCrush_);
                allConverged &= advanceSmoother(smSubWarmAmount_, settings_.subWarmAmount, smoothAlphaCrush_);
                crushSmoothersMoving_ = !allConverged;
                recomputeDerived();
            }
            if (coeffsMoving_)
            {
                bool stillMoving = false;
                for (auto& b : subLp_) { b.lerpCoeffs(smoothAlphaCrush_); stillMoving |= !b.converged; }
                for (auto& b : subHp_) { b.lerpCoeffs(smoothAlphaCrush_); stillMoving |= !b.converged; }
                for (auto& b : lpf_) { b.lerpCoeffs(smoothAlphaCrush_); stillMoving |= !b.converged; }
                for (auto& b : charFilter_) { b.lerpCoeffs(smoothAlphaCrush_); stillMoving |= !b.converged; }
                coeffsMoving_ = stillMoving;
            }

            const float warmW = smWarmW_;
            const float hardW = smHardW_;
            const float driveSum = driveSum_;
            const float preDrive = smPreDrive_;
            // fastWarm: u = x + a*x*|x| is odd and fastTanh is odd,
            // so the composition is odd: symmetric input yields no
            // DC and no even harmonics. The Hard shaper is the DC
            // source for the classic asymmetric clip (and for
            // Rectify, which is all-positive); the Wet-path DC
            // blocker after recombination removes the resulting
            // offset.
            auto fastWarm = [this](float x) noexcept -> float
            {
                const float u = x + warmAsym_ * x * std::abs(x);
                return fastTanh(warmK_ * u) * warmInvT_;
            };

            float xL = inL * smInGain_;
            float xR = inR * smInGain_;

            // Auto-Gain input RMS: the raw (pre-gain) input.
            // Skipped once Auto-Gain is fully faded out (see the
            // output-RMS update in processDynamics): re-enabling
            // then starts from the frozen estimates, but the
            // correction is slew-limited to 12 dB/s, so the stale
            // start is inaudible.
            // Use crush-rate RMS coeff so the 400 ms input RMS window
            // matches the base-rate output RMS window at 2x/4x/8x OS.
            if (settings_.autoGain || smAutoGainMix_ > 1e-6f)
                updateRms(inSq_, 0.5f * (inL * inL + inR * inR), rmsCoeffCrush_);

            // Low mono: 140 Hz low band is averaged across channels.
            // The high band comes from a matching Linkwitz-Riley
            // high-pass (not x - lowpass, whose phase lag would leave
            // a large low-frequency residual in each channel).
            if (settings_.lowMono)
            {
                if (!prevLowMono_)
                {
                    for (auto& b : monoLp_) b.reset();
                    for (auto& b : monoHp_) b.reset();
                }
                // (Local names avoid shadowing the lowL/lowR output
                // parameters of this function.)
                const float monoLowL = monoLp_[0].process(monoLp_[1].process(xL));
                const float monoLowR = monoLp_[2].process(monoLp_[3].process(xR));
                const float monoLow = 0.5f * (monoLowL + monoLowR);
                xL = monoLow + monoHp_[0].process(monoHp_[1].process(xL));
                xR = monoLow + monoHp_[2].process(monoHp_[3].process(xR));
            }
            prevLowMono_ = settings_.lowMono;

            // Sub-protect split: low band bypasses crush / LPF / comp.
            // High band is the matching Linkwitz-Riley high-pass, so
            // low + high is flat in magnitude (all-pass sum).
            float lowLv = 0.0f, lowRv = 0.0f, highL = xL, highR = xR;
            if (settings_.subProtect)
            {
                if (!prevSubProtect_)
                {
                    for (auto& b : subLp_) b.reset();
                    for (auto& b : subHp_) b.reset();
                }
                lowLv = subLp_[0].process(subLp_[1].process(xL));
                lowRv = subLp_[2].process(subLp_[3].process(xR));
                highL = subHp_[0].process(subHp_[1].process(xL));
                highR = subHp_[2].process(subHp_[3].process(xR));
            }
            prevSubProtect_ = settings_.subProtect;

            // Warm / Hard in parallel on the high band, driven harder
            // by the Macro-linked pre-drive (see recomputeTargets).
            // For warmW + hardW <= 1.0, blend smoothly with the dry high band
            // so 0% -> 1% has no sudden jump and adding Hard doesn't dilute Warm.
            float crushedL = highL;
            float crushedR = highR;
            if (driveSum > 0.0f)
            {
                // One shared pre-drive product per channel: Warm
                // and Hard both used to multiply highL/highR by
                // preDrive separately.
                const float drvL = highL * preDrive;
                const float drvR = highR * preDrive;
                const float wL = (warmW > 0.0f) ? fastWarm(drvL) : highL;
                const float wR = (warmW > 0.0f) ? fastWarm(drvR) : highR;
                const float hL = (hardW > 0.0f) ? shapeHard(drvL) : highL;
                const float hR = (hardW > 0.0f) ? shapeHard(drvR) : highR;
                if (driveSum <= 1.0f)
                {
                    const float cleanW = 1.0f - driveSum;
                    crushedL = cleanW * highL + warmW * wL + hardW * hL;
                    crushedR = cleanW * highR + warmW * wR + hardW * hR;
                }
                else
                {
                    crushedL = (warmW * wL + hardW * hL) / driveSum;
                    crushedR = (warmW * wR + hardW * hR) / driveSum;
                }
            }

            // Character tone shaping (Punch / Bright / Hard, and the
            // shaper characters) on the wet high band. The filter
            // stays in the path while its coefficients are still
            // interpolating back to identity (cutoff returned to
            // bypass): `converged` is the live-vs-target check, so
            // the 5x std::abs coeffsNearIdentity() call is not
            // needed here. smCompAmount_ is a dynamics smoother:
            // the crush stage reads the value left by the previous
            // dynamics pass, so the gate can lag one block behind
            // a Comp change (inaudible: the coefficients decide
            // the sound, this only skips an identity filter).
            const bool charActive = (driveSum > 0.0f || smCompAmount_ > 0.0f)
                && (!charTargetBypass_ || !charFilter_[0].converged);
            if (charActive)
            {
                if (!prevCharActive_)
                    for (auto& b : charFilter_) b.reset();
                crushedL = charFilter_[0].process(crushedL);
                crushedR = charFilter_[1].process(crushedR);
            }
            prevCharActive_ = charActive;

            // Low band also gets some crush (spec 5.7): Sub Warm
            // saturation on the protected low band, so a gabber
            // kick's fundamental (50-150 Hz) gets harmonics instead
            // of passing clean. Hard clip is not applied to the low
            // band, keeping the bottom end from turning to mush.
            // With Warm at 0% or Sub Warm Off the low band is
            // untouched, as before.
            if (settings_.subProtect && warmW > 0.0f && smSubWarmAmount_ > 1e-6f)
            {
                const float a = smSubWarmAmount_;
                lowLv = (1.0f - a) * lowLv + a * fastWarm(lowLv * preDrive);
                lowRv = (1.0f - a) * lowRv + a * fastWarm(lowRv * preDrive);
            }

            // Resonant low-pass on the crushed high band. While the
            // coefficients are still interpolating back to identity
            // (cutoff returned to 20 kHz / Res 0) the filter stays in
            // the path, so engaging / disengaging it has no step.
            // `converged` replaces the coeffsNearIdentity() check.
            if (!lpfTargetBypass_ || !lpf_[0].converged)
            {
                crushedL = lpf_[0].process(crushedL);
                crushedR = lpf_[1].process(crushedR);
            }

            left[n] = crushedL;
            right[n] = crushedR;
            if (lowL != nullptr && lowR != nullptr)
            {
                lowL[n] = lowLv;
                lowR[n] = lowRv;
            }
        }
    }

    // Dynamics stage (base rate): linked compressor (high band) ->
    // Thick -> recombine -> DC blocker -> limiter -> Auto-Gain ->
    // Mix / Output. left/right hold the high band on entry and the
    // final output on exit; lowL/lowR hold the low band. No
    // allocation, no locks.
    void processDynamics(float* left, float* right, const float* lowL, const float* lowR, int numSamples) noexcept
    {
        if (left == nullptr || right == nullptr || lowL == nullptr || lowR == nullptr || numSamples <= 0)
            return;
        if (static_cast<size_t>(numSamples) > dryL_.size())
            return; // caller prepared for a smaller block; never overrun

        if (!dynPrimed_)
        {
            smOutGain_ = tOutGain_;
            smMix_ = tMix_;
            smCeilingLin_ = tCeilingLin_;
            smThick_ = tThick_;
            smAutoGainMix_ = tAutoGainMix_;
            smCompAmount_ = settings_.compAmount;
            smThreshLin_ = tThreshLin_;
            smCompInvDiff_ = tCompInvDiff_;
            compAttackCoeff_ = compAttackCoeffTarget_;
            compReleaseCoeff_ = compReleaseCoeffTarget_;
            dynSmoothersMoving_ = false;
            dynPrimed_ = true;
        }

        // Explicit data flow from processCrush(): inSq_ has already
        // advanced to the end of the chunk during processCrush(), so
        // at sample n=0 of processDynamics() the Auto-Gain RMS window
        // leads outSq_ by up to one block (e.g. ~42.7 ms at 48 kHz /
        // 2048 samples, ~10.7% of the 400 ms window); both RMS
        // estimators share the same 400 ms time constant.
        const bool needDryCopy = settings_.applyMixAndOutput && dryCopyValid_;

        float minCompGainThisBlock = 1.0f;

        for (int n = 0; n < numSamples; ++n)
        {
            float crushedL = left[n];
            float crushedR = right[n];
            const float lowLv = lowL[n];
            const float lowRv = lowR[n];

            if (dynSmoothersMoving_)
            {
                bool allConverged = true;
                allConverged &= advanceSmoother(smOutGain_, tOutGain_, smoothAlphaDyn_);
                allConverged &= advanceSmoother(smMix_, tMix_, smoothAlphaDyn_);
                allConverged &= advanceSmoother(smCeilingLin_, tCeilingLin_, smoothAlphaDyn_);
                allConverged &= advanceSmoother(smThick_, tThick_, smoothAlphaDyn_);
                allConverged &= advanceSmoother(smAutoGainMix_, tAutoGainMix_, smoothAlphaDyn_);
                allConverged &= advanceSmoother(smCompAmount_, settings_.compAmount, smoothAlphaDyn_);
                allConverged &= advanceSmoother(smThreshLin_, tThreshLin_, smoothAlphaDyn_);
                allConverged &= advanceSmoother(smCompInvDiff_, tCompInvDiff_, smoothAlphaDyn_);
                allConverged &= advanceSmoother(compAttackCoeff_, compAttackCoeffTarget_, smoothAlphaDyn_);
                allConverged &= advanceSmoother(compReleaseCoeff_, compReleaseCoeffTarget_, smoothAlphaDyn_);
                dynSmoothersMoving_ = !allConverged;
            }

            // Linked compressor on the high band. The gain-curve
            // target is recomputed at an 8-sample control rate
            // (the envelope and the gain smoothing still run per
            // sample, so holding the target for 8 samples is
            // inaudible: 42 us at 192 kHz against 5 ms attack).
            // exp2/log2 replaces pow: measured on this toolchain
            // powf costs 18.7 ns/call, exp2f/log2f 15.5 ns/call
            // with max error 6e-8; a 1024-entry table costs the
            // same as exp2/log2 (the log2 dominates) with larger
            // error and a fixed-exponent restriction, so the
            // control rate plus exp2/log2 is the chosen form.
            if (smCompInvDiff_ > 1e-6f || tCompInvDiff_ > 1e-6f)
            {
                const float det = std::max(std::abs(crushedL), std::abs(crushedR));
                // Steady-silence skip: with no detector signal, a
                // ~zero envelope and unity gain, the envelope
                // update would stay ~zero, the target would stay
                // 1 and the gain multiply would be a no-op, so
                // the whole update is skipped. The effect is
                // small (det is still computed: it is the test),
                // and the condition is conservative. The control
                // counter freezes while silent; the next non-
                // silent sample recomputes the target at once.
                if (!(det < 1e-6f && compEnv_ < 1e-6f && compGain_ >= 0.99999f))
                {
                    const float envCoeff = (det > compEnv_) ? compAttackCoeff_ : compReleaseCoeff_;
                    compEnv_ += (det - compEnv_) * (1.0f - envCoeff);
                    if (compControlCounter_ == 0)
                    {
                        compTarget_ = (compEnv_ > smThreshLin_ && compEnv_ > 0.0f)
                            ? std::exp2(smCompInvDiff_ * std::log2(smThreshLin_ / compEnv_))
                            : 1.0f;
                    }
                    compControlCounter_ = (compControlCounter_ + 1) & 7;
                    const float compCoeff = (compTarget_ < compGain_) ? compAttackCoeff_ : compReleaseCoeff_;
                    compGain_ += (compTarget_ - compGain_) * (1.0f - compCoeff);
                    crushedL *= compGain_;
                    crushedR *= compGain_;
                    if (compGain_ < minCompGainThisBlock)
                        minCompGainThisBlock = compGain_;
                }
            }
            else
            {
                compEnv_ = 0.0f;
        dryCopyValid_ = false;
                compGain_ = 1.0f;
                compTarget_ = 1.0f;
                compControlCounter_ = 0;
            }
            if (smThick_ > 1e-6f)
            {
                // Low-cost polynomial density/warmth boost for Thick
                // mode, crossfaded by the smoothed Thick amount.
                const float thickL = (crushedL * 1.18f) / (1.0f + 0.18f * std::abs(crushedL));
                const float thickR = (crushedR * 1.18f) / (1.0f + 0.18f * std::abs(crushedR));
                crushedL += (thickL - crushedL) * smThick_;
                crushedR += (thickR - crushedR) * smThick_;
            }

            // Recombine, remove DC on the Wet path only, then the
            // safety limiter. The Dry signal used for the Mix is
            // the raw input and never passes through the blocker,
            // so Mix 0% still nulls exactly.
            float wetL = dcL_.process(lowLv + crushedL);
            float wetR = dcR_.process(lowRv + crushedR);

            const float peak = std::max(std::abs(wetL), std::abs(wetR));
            float limTarget = 1.0f;
            if (peak > smCeilingLin_ && peak > 0.0f)
                limTarget = smCeilingLin_ / peak;
            const float limCoeff = (limTarget < limiterGain_) ? limiterAttackCoeff_ : limiterReleaseCoeff_;
            limiterGain_ += (limTarget - limiterGain_) * (1.0f - limCoeff);
            wetL *= limiterGain_;
            wetR *= limiterGain_;
            wetL = std::clamp(wetL, -smCeilingLin_, smCeilingLin_);
            wetR = std::clamp(wetR, -smCeilingLin_, smCeilingLin_);

            // Auto-Gain output RMS: post-limiter wet signal, pre-mix.
            // Update gain curve every 16 samples (400 ms RMS window makes 16-sample
            // control rate indistinguishable while reducing log/pow CPU by 16x).
            // Skipped once Auto-Gain is fully faded out (same gate
            // as the input RMS above); the correction is
            // slew-limited to 12 dB/s on re-enable, so the frozen
            // estimates cannot jump the gain.
            if (settings_.autoGain || smAutoGainMix_ > 1e-6f)
                updateRms(outSq_, 0.5f * (wetL * wetL + wetR * wetR), rmsCoeff_);
            if (settings_.autoGain)
            {
                if (agCounter_ == 0)
                {
                    float targetDb = 0.0f;
                    if (inSq_ > 1e-12f && outSq_ > 1e-12f)
                        // 10*log10(x) == (10*log10(2)) * log2(x);
                        // 10^(dB/20) == exp2(dB * log2(10)/20).
                        targetDb = std::clamp(k10OverLog2_10 * std::log2(inSq_ / outSq_), -12.0f, 12.0f);
                    autoGainDb_ += (targetDb - autoGainDb_) * agSmooth16_;
                    autoGainDb_ = std::clamp(autoGainDb_, lastAutoGainDb_ - agMaxStep_, lastAutoGainDb_ + agMaxStep_);
                    lastAutoGainDb_ = autoGainDb_;
                    agGainLin_ = std::exp2(autoGainDb_ * kLog2_10Over20);
                }
                agCounter_ = (agCounter_ + 1) & 15;
            }
            if (smAutoGainMix_ > 1e-6f)
            {
                // Crossfade the Auto-Gain correction in / out with
                // the smoothed amount instead of stepping it.
                const float agApplied = 1.0f + (agGainLin_ - 1.0f) * smAutoGainMix_;
                wetL *= agApplied;
                wetR *= agApplied;
            }
            else if (!settings_.autoGain)
            {
                autoGainDb_ = 0.0f;
                lastAutoGainDb_ = 0.0f;
                agGainLin_ = 1.0f;
            }

            // Final wet ceiling guard after Auto-Gain so 1x and 2x/4x share
            // identical ceiling behaviour even when Auto-Gain boosts heavily.
            // When the Auto-Gain mix has fully faded out the gain
            // above is exactly 1, so the wet signal is unchanged
            // since the first clamp and this second clamp is skipped.
            if (smAutoGainMix_ > 1e-6f)
            {
                wetL = std::clamp(wetL, -smCeilingLin_, smCeilingLin_);
                wetR = std::clamp(wetR, -smCeilingLin_, smCeilingLin_);
            }

            const float effMix = settings_.applyMixAndOutput ? smMix_ : 1.0f;
            const float effOutGain = settings_.applyMixAndOutput ? smOutGain_ : 1.0f;
            float outL = (needDryCopy ? (dryL_[static_cast<size_t>(n)] * (1.0f - effMix) + wetL * effMix) : wetL) * effOutGain;
            float outR = (needDryCopy ? (dryR_[static_cast<size_t>(n)] * (1.0f - effMix) + wetR * effMix) : wetR) * effOutGain;

            // Safety Ceiling is the final stage (audit fix 2026-12-22):
            // after the Output trim, so the output never exceeds the
            // ceiling whatever the trim is. The target (not the
            // smoothed value) is used, so the guarantee holds from
            // the moment the ceiling is enabled instead of after
            // the 10 ms smoother ramp. Only when the engine applies
            // Mix / Output itself (1x); at 2x/4x/8x the wrapper
            // clamps after its own Mix / Output.
            if (settings_.applyMixAndOutput && settings_.safetyCeiling == 1)
            {
                outL = std::clamp(outL, -tCeilingLin_, tCeilingLin_);
                outR = std::clamp(outR, -tCeilingLin_, tCeilingLin_);
            }
            if (!std::isfinite(outL)) outL = 0.0f;
            if (!std::isfinite(outR)) outR = 0.0f;

            left[n] = outL;
            right[n] = outR;
        }

        const float maxGrThisBlock = -20.0f * std::log10(std::max(minCompGainThisBlock, 1e-6f));
        // Time-constant release (review §3.2): the old per-block 0.9f
        // made the fall time ~6 ms at 64 samples / 96 kHz and ~440 ms
        // at 2048 samples / 44.1 kHz. The rise stays immediate.
        // BlastVisualizer.h has a second, UI-side smoothing stage
        // (0.75f/0.25f one-pole, rise immediate); it is left as is
        // because it only smooths the already time-based value and
        // does not reintroduce block-size dependence.
        const float grCoeff = grReleaseCoeff(numSamples, baseRate_);
        smoothedGrDb_ = (maxGrThisBlock > smoothedGrDb_)
            ? maxGrThisBlock
            : smoothedGrDb_ * grCoeff + maxGrThisBlock * (1.0f - grCoeff);
    }

    // In-place stereo processing at the base rate (1x). Runs the
    // crush stage and then the dynamics stage on the same buffers;
    // the output is near-identical to the pre-split single-pass
    // process() (see testOneXOutputIdentity in BlastEngineTest).
    // No allocation, no locks.
    void process(float* left, float* right, int numSamples) noexcept
    {
        if (left == nullptr || right == nullptr || numSamples <= 0)
            return;
        if (static_cast<size_t>(numSamples) > lowL_.size())
            return; // caller prepared for a smaller block; never overrun
        processCrush(left, right, numSamples, lowL_.data(), lowR_.data());
        processDynamics(left, right, lowL_.data(), lowR_.data(), numSamples);
    }

    float getGainReductionDb() const noexcept { return smoothedGrDb_; }
    float getAutoGainDb() const noexcept { return autoGainDb_; }
    double getSampleRate() const noexcept { return sampleRate_; }

    // Rational Padé approximation for tanh (error < 1e-5 across [-4.97, 4.97]).
    static float fastTanh(float z) noexcept
    {
        if (z >= 4.97f)  return 1.0f;
        if (z <= -4.97f) return -1.0f;
        const float z2 = z * z;
        return z * (135135.0f + z2 * (17325.0f + z2 * (378.0f + z2)))
                 / (135135.0f + z2 * (62370.0f + z2 * (3150.0f + 28.0f * z2)));
    }

    // Warm: tanh soft saturation. Drive 0 returns the input unchanged.
    // k grows with drive. The x*|x| term is an odd function, so the
    // composition with tanh stays odd: symmetric input produces no
    // DC offset and no even harmonics (the term only steepens the
    // drive symmetrically for larger |x|). The DC source in this
    // engine is the asymmetric Hard clip, handled by the Wet-path
    // DC blocker.
    static float warmShape(float x, float drive01, int character = 0) noexcept
    {
        if (drive01 <= 0.0f)
            return x;
        const float k = 0.5f + drive01 * 4.0f; // 0.5 .. 4.5
        const float asym = ((character == 0) ? 0.25f : 0.20f) * drive01;
        const float u = x + asym * x * std::abs(x);
        const float t = fastTanh(k);
        return (t > 1e-6f) ? fastTanh(k * u) / t : x;
    }

    // Hard: asymmetric hard clip with input gain boost so low-level
    // tracks still saturate smoothly. Positive limit 1 - 0.7*drive,
    // negative limit 75% of the positive limit. charGain is the
    // character gain (1.2 for Hard, 1.0 otherwise).
    static float hardShape(float x, float drive01, float charGain = 1.0f) noexcept
    {
        if (drive01 <= 0.0f)
            return x;
        const float driveGain = (1.0f + drive01 * 2.5f) * charGain;
        const float pos = 1.0f - 0.7f * drive01; // 1.0 .. 0.3
        const float neg = pos * 0.75f;
        return std::clamp(x * driveGain, -neg, pos);
    }

    // Bitcrush: quantize the driven signal to a bit depth that
    // falls with drive (12 bits at drive 0, 4 bits at drive 100%).
    // Drive 0 returns the input unchanged, like hardShape.
    static float bitcrushShape(float x, float drive01, float charGain = 1.0f) noexcept
    {
        if (drive01 <= 0.0f)
            return x;
        const int bits = static_cast<int>(std::lround(12.0f - 8.0f * std::clamp(drive01, 0.0f, 1.0f)));
        const float levels = static_cast<float>((1 << bits) - 1);
        const float q = std::clamp(x * (1.0f + drive01 * 2.5f) * charGain, -1.0f, 1.0f);
        return std::round(q * levels) / levels;
    }

    // Rectify: full-wave rectification of the driven signal. The
    // output is never negative; the Wet-path DC blocker removes
    // the resulting DC offset. Drive 0 returns the input unchanged.
    static float rectifyShape(float x, float drive01, float charGain = 1.0f) noexcept
    {
        if (drive01 <= 0.0f)
            return x;
        return std::abs(x * (1.0f + drive01 * 2.5f) * charGain);
    }

    // Wavefold: triangle-fold the driven signal into [-1, 1].
    // Drive 0 returns the input unchanged.
    static float wavefoldShape(float x, float drive01, float charGain = 1.0f) noexcept
    {
        if (drive01 <= 0.0f)
            return x;
        float y = x * (1.0f + drive01 * 2.5f) * charGain;
        float t = (y + 1.0f) * 0.25f;
        t = (t - std::floor(t)) * 4.0f;
        return (t < 2.0f) ? (t - 1.0f) : (3.0f - t);
    }

    // Hard-path shaper dispatch (mode from hardShaperForCharacter).
    // Mode 0 is the classic clip; unknown modes fall back to it.
    static float hardShapeMode(float x, float drive01, int mode, float charGain = 1.0f) noexcept
    {
        switch (mode)
        {
            case 1: return bitcrushShape(x, drive01, charGain);
            case 2: return rectifyShape(x, drive01, charGain);
            case 3: return wavefoldShape(x, drive01, charGain);
            default: return hardShape(x, drive01, charGain);
        }
    }

private:
    // Direct-form-II transposed biquad. The set* functions write
    // target coefficients; the live coefficients interpolate toward
    // them per sample (lerpCoeffs), so cutoff / shelf changes do
    // not step. snapCoeffs() jumps straight to the target (used
    // after prepare / reset and for the fixed 140 Hz mono split).
    struct Biquad
    {
        float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
        float tb0 = 1.0f, tb1 = 0.0f, tb2 = 0.0f, ta1 = 0.0f, ta2 = 0.0f;
        float z1 = 0.0f, z2 = 0.0f;
        // True when the live coefficients equal the targets (within
        // the snap threshold). lerpCoeffs() is a no-op then, and
        // the engine skips the whole lerp loop once all 12 lerped
        // biquads are converged.
        bool converged = true;

        void reset() noexcept { z1 = z2 = 0.0f; }

        void snapCoeffs() noexcept
        {
            b0 = tb0; b1 = tb1; b2 = tb2; a1 = ta1; a2 = ta2;
            converged = true;
        }

        void refreshConverged() noexcept
        {
            converged = std::abs(tb0 - b0) < 1e-7f && std::abs(tb1 - b1) < 1e-7f
                && std::abs(tb2 - b2) < 1e-7f && std::abs(ta1 - a1) < 1e-7f
                && std::abs(ta2 - a2) < 1e-7f;
            if (converged)
                snapCoeffs();
        }

        void lerpCoeffs(float alpha) noexcept
        {
            if (converged)
                return;
            b0 += (tb0 - b0) * alpha;
            b1 += (tb1 - b1) * alpha;
            b2 += (tb2 - b2) * alpha;
            a1 += (ta1 - a1) * alpha;
            a2 += (ta2 - a2) * alpha;
            refreshConverged();
        }

        void setIdentity() noexcept
        {
            tb0 = 1.0f; tb1 = 0.0f; tb2 = 0.0f; ta1 = 0.0f; ta2 = 0.0f;
            refreshConverged();
        }

        // Nyquist guard: clamp the design frequency to
        // sampleRate * 0.49 before computing w0. At 1x oversampling
        // with a low host rate (e.g. 32 kHz) an unclamped 19999 Hz
        // cutoff gives w0 >= pi, sin(w0) <= 0 and a pole outside the
        // unit circle. The clamp is applied here, where the target
        // coefficients are computed, so the per-sample coefficient
        // interpolation is unaffected.
        static double safeW0(float freqHz, double sampleRate) noexcept
        {
            const double safeFreq = std::clamp(static_cast<double>(freqHz), 1.0, sampleRate * 0.49);
            return 2.0 * 3.141592653589793 * safeFreq / sampleRate;
        }

        void setLowpass(float freqHz, float q, double sampleRate) noexcept
        {
            const double w0 = safeW0(freqHz, sampleRate);
            const double alpha = std::sin(w0) / (2.0 * static_cast<double>(q));
            const double cosw = std::cos(w0);
            const double a0 = 1.0 + alpha;
            tb0 = static_cast<float>((1.0 - cosw) / 2.0 / a0);
            tb1 = static_cast<float>((1.0 - cosw) / a0);
            tb2 = tb0;
            ta1 = static_cast<float>(-2.0 * cosw / a0);
            ta2 = static_cast<float>((1.0 - alpha) / a0);
            refreshConverged();
        }

        void setHighpass(float freqHz, float q, double sampleRate) noexcept
        {
            const double w0 = safeW0(freqHz, sampleRate);
            const double alpha = std::sin(w0) / (2.0 * static_cast<double>(q));
            const double cosw = std::cos(w0);
            const double a0 = 1.0 + alpha;
            tb0 = static_cast<float>((1.0 + cosw) / 2.0 / a0);
            tb1 = static_cast<float>(-(1.0 + cosw) / a0);
            tb2 = tb0;
            ta1 = static_cast<float>(-2.0 * cosw / a0);
            ta2 = static_cast<float>((1.0 - alpha) / a0);
            refreshConverged();
        }

        void setHighShelf(float freqHz, float gainDb, double sampleRate) noexcept
        {
            const double A = std::pow(10.0, static_cast<double>(gainDb) / 40.0);
            const double w0 = safeW0(freqHz, sampleRate);
            const double cosw = std::cos(w0);
            const double sinw = std::sin(w0);
            const double alpha = sinw / 1.4142135623730951; // S = 1 (Q = 1/sqrt(2))
            const double twoSqrtAAlpha = 2.0 * std::sqrt(A) * alpha;
            const double a0 = (A + 1.0) - (A - 1.0) * cosw + twoSqrtAAlpha;
            tb0 = static_cast<float>(A * ((A + 1.0) + (A - 1.0) * cosw + twoSqrtAAlpha) / a0);
            tb1 = static_cast<float>(-2.0 * A * ((A - 1.0) + (A + 1.0) * cosw) / a0);
            tb2 = static_cast<float>(A * ((A + 1.0) + (A - 1.0) * cosw - twoSqrtAAlpha) / a0);
            ta1 = static_cast<float>(2.0 * ((A - 1.0) - (A + 1.0) * cosw) / a0);
            ta2 = static_cast<float>(((A + 1.0) - (A - 1.0) * cosw - twoSqrtAAlpha) / a0);
            refreshConverged();
        }

        float process(float x) noexcept
        {
            const float y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            if (!std::isfinite(y + z1 + z2))
            {
                z1 = 0.0f;
                z2 = 0.0f;
                return 0.0f;
            }
            return y;
        }
    };

    // 1st-order DC blocker: y[n] = x[n] - x[n-1] + R * y[n-1] with
    // R = exp(-2*pi*5/sr). State is double: at 192 kHz R is
    // 0.999836..., and float state would quantize the slow decay.
    // Time constant 31.8 ms; phase shift at 50 Hz is 5.7 degrees.
    struct DcBlocker
    {
        double r = 0.9993;
        double xPrev = 0.0;
        double yPrev = 0.0;

        void setSampleRate(double sampleRate) noexcept
        {
            r = std::exp(-2.0 * 3.141592653589793 * 5.0 / sampleRate);
        }

        void reset() noexcept { xPrev = 0.0; yPrev = 0.0; }

        float process(float x) noexcept
        {
            const double y = static_cast<double>(x) - xPrev + r * yPrev;
            xPrev = static_cast<double>(x);
            yPrev = y;
            return static_cast<float>(y);
        }
    };

    void updateRms(float& sq, float instant, float coeff) noexcept
    {
        sq += (instant - sq) * (1.0f - coeff);
        if (!std::isfinite(sq))
            sq = 0.0f;
    }

    static float onePoleCoeff(double tauSeconds, double sampleRate) noexcept
    {
        return static_cast<float>(std::exp(-1.0 / (sampleRate * std::max(0.0001, tauSeconds))));
    }

    // Sample-rate-only coefficients. The crush-stage filters (140 Hz
    // mono split) use the crush rate; the dynamics-stage time
    // constants (limiter, RMS, Auto-Gain, DC blocker) and the
    // dynamics smoothers use the base rate. The crush smoothers use
    // the crush rate. Called from prepare() / setSampleRate() /
    // setBaseRate() only, so knob moves and automation never
    // recompute them. The biquad targets and comp targets also
    // depend on the sample rate, so they are refreshed here too
    // (via updateParameterCoefficients()).
    void updateSampleRateCoefficients() noexcept
    {
        const double crushSr = sampleRate_;
        const double baseSr = baseRate_;
        // The 140 Hz mono split never changes: snap it.
        for (int i = 0; i < 4; ++i)
        {
            monoLp_[i].setLowpass(140.0f, 0.70710678f, crushSr);
            monoLp_[i].snapCoeffs();
            monoHp_[i].setHighpass(140.0f, 0.70710678f, crushSr);
            monoHp_[i].snapCoeffs();
        }
        limiterAttackCoeff_ = onePoleCoeff(0.00005, baseSr); // 0.05 ms
        limiterReleaseCoeff_ = onePoleCoeff(0.100, baseSr);  // 100 ms
        rmsCoeff_ = onePoleCoeff(0.400, baseSr);             // 400 ms window (base rate)
        rmsCoeffCrush_ = onePoleCoeff(0.400, crushSr);       // 400 ms window (crush/OS rate)
        const float autoGainSmoothCoeff = onePoleCoeff(0.100, baseSr);  // 100 ms smoothing
        smoothAlphaCrush_ = 1.0f - onePoleCoeff(0.010, crushSr); // 10 ms smoother
        smoothAlphaDyn_ = 1.0f - onePoleCoeff(0.010, baseSr);    // 10 ms smoother
        agSmooth16_ = 1.0f - std::pow(autoGainSmoothCoeff, 16.0f);
        agMaxStep_ = 12.0f * 16.0f / static_cast<float>(baseSr);
        dcL_.setSampleRate(baseSr);
        dcR_.setSampleRate(baseSr);
        updateParameterCoefficients();
    }

    // Parameter-dependent coefficients: sub-protect split, resonant
    // LPF, character shelf, and the compressor attack/release
    // targets (compAmount / thick / character). Called from
    // setSettings() only when one of those six fields changed
    // (coeffDirty), and from updateSampleRateCoefficients().
    void updateParameterCoefficients() noexcept
    {
        const double sr = sampleRate_; // crush rate for the biquads
        // Linkwitz-Riley 2nd-order crossover: two cascaded Butterworth
        // (Q = 1/sqrt(2)) low-pass sections and two matching high-pass
        // sections. Low + high is flat in magnitude (all-pass sum).
        for (int i = 0; i < 4; ++i)
        {
            subLp_[i].setLowpass(settings_.subBypassHz, 0.70710678f, sr);
            subHp_[i].setHighpass(settings_.subBypassHz, 0.70710678f, sr);
        }

        // Resonant LPF: Q from 0.707 (Res 0%) to ~8 (Res 100%).
        const float res = settings_.lpfRes * 0.01f;
        const float q = 0.70710678f + res * res * 7.3f;
        lpfTargetBypass_ = (settings_.lpfCutoffHz >= 20000.0f && settings_.lpfRes <= 0.0f);
        for (int i = 0; i < 2; ++i)
        {
            if (lpfTargetBypass_)
                lpf_[i].setIdentity();
            else
                lpf_[i].setLowpass(settings_.lpfCutoffHz, q, sr);
        }

        // Character tone shaping: subtle presence / air shelf per mode
        // (shared table with the visualizer, see charShelf()).
        float charFreq = 3000.0f;
        float charGainDb = 0.0f;
        charShelf(settings_.character, charFreq, charGainDb);
        charTargetBypass_ = (charGainDb == 0.0f);
        for (int i = 0; i < 2; ++i)
        {
            if (charTargetBypass_)
                charFilter_[i].setIdentity();
            else
                charFilter_[i].setHighShelf(charFreq, charGainDb, sr);
        }

        const CompParams cp = compParams(settings_.compAmount, settings_.thick, settings_.character);
        compAttackCoeffTarget_ = onePoleCoeff(cp.attackMs * 0.001, baseRate_);
        compReleaseCoeffTarget_ = onePoleCoeff(cp.releaseMs * 0.001, baseRate_);
        coeffsMoving_ = false;
        for (const auto& b : subLp_) coeffsMoving_ |= !b.converged;
        for (const auto& b : subHp_) coeffsMoving_ |= !b.converged;
        for (const auto& b : lpf_) coeffsMoving_ |= !b.converged;
        for (const auto& b : charFilter_) coeffsMoving_ |= !b.converged;
        // Comp attack/release coefficient targets may have moved.
        dynSmoothersMoving_ = true;
        coeffsValid_ = true;
    }

    // Recompute the cached smoother targets from settings_. Called
    // from setSettings() only when a field they depend on changed,
    // and once from prepare(). This is where the dB -> linear pow
    // calls live now; process() itself performs none per block.
    void recomputeTargets() noexcept
    {
        tInGain_ = std::pow(10.0f, settings_.inputDriveDb / 20.0f);
        tOutGain_ = std::pow(10.0f, settings_.outputDb / 20.0f);
        tMix_ = settings_.mix * 0.01f;
        tWarmW_ = settings_.warmDrive * 0.01f;
        tHardW_ = settings_.hardDrive * 0.01f;
        // Macro-linked pre-drive (spec 5.2): 12 dB * (Macro/100)^3
        // into the crush stages only (Macro 100 -> +12 dB, 70 -> +4.1 dB,
        // 30 -> +0.3 dB). The cubic curve keeps low Macro settings
        // clean: a linear 0-12 dB ramp would already add +3.6 dB at
        // Macro 30%, pushing the Auto-Gain correction a quiet signal
        // driven hard by Warm needs past its +/-12 dB limit (measured
        // +3.9 dB residual). It is applied inside the crush paths (not
        // to the clean signal), so Macro 0% stays clean and Mix 0%
        // still returns the input unchanged.
        const float macroFrac = settings_.macroPreDrive ? (settings_.macro * 0.01f) : 0.0f;
        const float preDriveDb = 12.0f * macroFrac * macroFrac * macroFrac;
        tPreDrive_ = std::pow(10.0f, preDriveDb / 20.0f);
        tCeilingLin_ = (settings_.safetyCeiling == 1)
            ? std::pow(10.0f, -0.2f / 20.0f) : 10.0f;
        tThick_ = settings_.thick ? 1.0f : 0.0f;
        tAutoGainMix_ = settings_.autoGain ? 1.0f : 0.0f;
        tWarmAsymFactor_ = (settings_.character == 0) ? 0.25f : 0.20f;
        tHardCharGain_ = (settings_.character == 3) ? 1.2f : 1.0f;

        const CompParams cp = compParams(settings_.compAmount, settings_.thick, settings_.character);
        tThreshLin_ = std::pow(10.0f, cp.thresholdDb / 20.0f);
        const float compRatio = std::max(1.0f, cp.ratio);
        tCompInvDiff_ = 1.0f - 1.0f / compRatio;

        targetsValid_ = true;
        crushSmoothersMoving_ = true;
        dynSmoothersMoving_ = true;
    }

    // Derived per-sample crush constants. Only the part whose
    // inputs moved is recomputed: when only Output / Mix (or any
    // other non-crush smoother) is moving, crushSmoothersMoving_
    // is true but the Warm inputs are unchanged, so the fastTanh /
    // division below is skipped. The previous inputs start at
    // -1 (outside the 0..1 range), so the first call always
    // computes. driveSum_ itself is one add and always updated.
    void recomputeDerived() noexcept
    {
        driveSum_ = smWarmW_ + smHardW_;
        if (smWarmW_ != prevWarmW_ || smWarmAsymFactor_ != prevWarmAsymFactor_)
        {
            prevWarmW_ = smWarmW_;
            prevWarmAsymFactor_ = smWarmAsymFactor_;
            warmK_ = 0.5f + smWarmW_ * 4.0f;
            const float warmTanhK = (smWarmW_ > 0.0f) ? fastTanh(warmK_) : 1.0f;
            warmInvT_ = (warmTanhK > 1e-6f) ? (1.0f / warmTanhK) : 1.0f;
            warmAsym_ = smWarmAsymFactor_ * smWarmW_;
        }
    }

    // dB <-> linear conversions via exp2/log2 (same identities
    // as the compressor): 10*log10(x) == k10OverLog2_10*log2(x),
    // 10^(dB/20) == exp2(dB * kLog2_10Over20).
    static constexpr float k10OverLog2_10 = 3.010299956639812f; // 10 * log10(2)
    static constexpr float kLog2_10Over20 = 0.1660964047443681f; // log2(10) / 20

    BlastSettings settings_;
    double sampleRate_ = 44100.0; // crush-stage rate (base x OS factor)
    double baseRate_ = 44100.0;   // host rate (dynamics-stage rate)
    double maxSampleRate_ = 44100.0;
    int maxBlockSize_ = 512;
    bool coeffsValid_ = false;
    bool targetsValid_ = false;

    // Cached smoother targets (see recomputeTargets()).
    float tInGain_ = 1.0f;
    float tOutGain_ = 1.0f;
    float tMix_ = 1.0f;
    float tWarmW_ = 0.0f;
    float tHardW_ = 0.0f;
    float tPreDrive_ = 1.0f;
    float tCeilingLin_ = 10.0f;
    float tThick_ = 0.0f;
    float tAutoGainMix_ = 0.0f;
    float tWarmAsymFactor_ = 0.25f;
    float tHardCharGain_ = 1.0f;
    float tThreshLin_ = 1.0f;
    float tCompInvDiff_ = 0.0f;
    float smoothAlphaCrush_ = 0.0f; // 10 ms one-pole step at the crush rate
    float smoothAlphaDyn_ = 0.0f;   // 10 ms one-pole step at the base rate
    float agSmooth16_ = 0.0f;
    float agMaxStep_ = 0.0f;
    float agGainLin_ = 1.0f;
    bool crushSmoothersMoving_ = true;
    bool dynSmoothersMoving_ = true;
    bool coeffsMoving_ = true;

    // Derived crush constants (see recomputeDerived()).
    float driveSum_ = 0.0f;
    int hardShaper_ = 0; // from hardShaperForCharacter(character)
    float warmK_ = 0.5f;
    float warmInvT_ = 1.0f;
    float warmAsym_ = 0.0f;
    // Last inputs recomputeDerived() was computed from (-1 =
    // "never", outside the 0..1 / 0.2..0.25 ranges).
    float prevWarmW_ = -1.0f;
    float prevWarmAsymFactor_ = -1.0f;

    DcBlocker dcL_;
    DcBlocker dcR_;

    std::array<Biquad, 4> subLp_;  // [L1, L2, R1, R2] cascaded pairs
    std::array<Biquad, 4> subHp_;  // matching high-pass pairs
    std::array<Biquad, 4> monoLp_; // [L1, L2, R1, R2] at 140 Hz
    std::array<Biquad, 4> monoHp_; // matching high-pass pairs at 140 Hz
    std::array<Biquad, 2> lpf_;    // [L, R]
    std::array<Biquad, 2> charFilter_; // [L, R]
    bool lpfTargetBypass_ = true;
    bool charTargetBypass_ = true;

    // Smoothed parameter values (10 ms one-pole, advanced per
    // sample in the stage that uses them; snapped to target after
    // reset()). Crush smoothers advance in processCrush, dynamics
    // smoothers in processDynamics.
    bool crushPrimed_ = false;
    bool dynPrimed_ = false;
    float smInGain_ = 1.0f;
    float smOutGain_ = 1.0f;
    float smMix_ = 1.0f;
    float smWarmW_ = 0.0f;
    float smHardW_ = 0.0f;
    float smPreDrive_ = 1.0f;
    float smCeilingLin_ = 10.0f;
    float smThick_ = 0.0f;
    float smAutoGainMix_ = 0.0f;
    float smWarmAsymFactor_ = 0.25f;
    float smHardCharGain_ = 1.0f;
    float smSubWarmAmount_ = 0.5f;
    float smCompAmount_ = 0.0f;
    float smThreshLin_ = 1.0f;
    float smCompInvDiff_ = 0.0f;
    bool prevSubProtect_ = false;
    bool prevLowMono_ = false;
    bool prevCharActive_ = false;
    bool dryCopyValid_ = false;

    float compAttackCoeff_ = 0.0f;
    float compReleaseCoeff_ = 0.0f;
    float compAttackCoeffTarget_ = 0.0f;
    float compReleaseCoeffTarget_ = 0.0f;
    float limiterAttackCoeff_ = 0.0f;
    float limiterReleaseCoeff_ = 0.0f;
    float rmsCoeff_ = 0.0f;
    float rmsCoeffCrush_ = 0.0f;

    float compEnv_ = 0.0f;
    float compGain_ = 1.0f;
    float compTarget_ = 1.0f;
    int compControlCounter_ = 0;
    int agCounter_ = 0;
    float limiterGain_ = 1.0f;
    float inSq_ = 0.0f;
    float outSq_ = 0.0f;
    float autoGainDb_ = 0.0f;
    float lastAutoGainDb_ = 0.0f;
    float smoothedGrDb_ = 0.0f;

    std::vector<float> dryL_;
    std::vector<float> dryR_;
    // Low-band scratch for the 1x process() (crush -> dynamics).
    std::vector<float> lowL_;
    std::vector<float> lowR_;
};

} // namespace sdblast
