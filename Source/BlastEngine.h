// SD-Blast DSP core (header-only, std-only, no JUCE dependency).
//
// Clean-room implementation of the SD-Blast v1.0 spec (see
// SD-Blast-spec-v1.md). No code, preset data or binary data from any
// existing plugin was used.
//
// Signal flow (per sample, at the rate the engine is prepared at):
//   input gain -> low mono (optional, 140 Hz) -> sub-protect split
//   (Linkwitz-Riley 2nd-order low-pass; the low band bypasses the
//   Hard clip / LPF / compressor but gets 50% Warm) -> Warm (tanh
//   soft saturation with an odd-symmetric x*|x| drive term) and
//   Hard (asymmetric hard clip) blended in parallel -> resonant
//   low-pass -> linked compressor -> recombine -> DC blocker
//   (1st-order, 5 Hz, Wet path only) -> safety limiter (-0.2 dBFS,
//   100 ms release, plus a hard clamp that guarantees the ceiling)
//   -> Auto-Gain (RMS, 400 ms window, 100 ms smoothing, +/-12 dB,
//   slew-limited to 12 dB/s) -> Dry/Wet mix -> output trim.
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
// the whole engine with juce::dsp::Oversampling. The spec table
// lists oversampling for the Warm/Hard/LPF stages only; in v0.1.0
// the compressor and limiter also run at the oversampled rate.
// All time-based parameters (attack, release, RMS windows) are
// converted from the actual sample rate, so their behaviour in
// milliseconds is unchanged. This keeps the engine testable without
// JUCE; splitting the oversampling to the crush stages only is a
// possible later change.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace sdblast
{

// Macro 100% targets per character (spec section 5.1):
// { Warm, Hard, Comp } in percent.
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
        default: return { 100.0f, 0.0f, 35.0f };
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
    int   character = 0;        // 0 Warm, 1 Punch, 2 Bright, 3 Hard
    float macro = 30.0f;        // 0 .. 100 % (used by the wrapper to derive
                                // the effective Warm/Hard/Comp values)
    float inputDriveDb = 0.0f;  // -24 .. +24 dB
    bool  subProtect = true;
    float subBypassHz = 90.0f;  // 40 .. 200 Hz
    bool  lowMono = false;      // 140 Hz fixed
    float warmDrive = 25.0f;    // 0 .. 100 % (effective value)
    float hardDrive = 0.0f;     // 0 .. 100 % (effective value)
    float lpfCutoffHz = 20000.0f; // 20 .. 20000 Hz
    float lpfRes = 0.0f;        // 0 .. 100 %
    float compAmount = 25.0f;   // 0 .. 100 % (effective value)
    bool  thick = false;
    int   oversampling = 2;     // 1, 2 or 4 (handled by the wrapper)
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

class BlastEngine
{
public:
    void prepare(double maxSampleRate, int maxBlockSize)
    {
        maxSampleRate_ = std::max(8000.0, maxSampleRate);
        maxBlockSize_ = std::max(1, maxBlockSize);
        sampleRate_ = maxSampleRate_;
        dryL_.assign(static_cast<size_t>(maxBlockSize_), 0.0f);
        dryR_.assign(static_cast<size_t>(maxBlockSize_), 0.0f);
        reset();
        updateSampleRateCoefficients();
        recomputeTargets();
    }

    void setSampleRate(double sampleRate) noexcept
    {
        const double clamped = std::max(8000.0, sampleRate);
        if (clamped != sampleRate_)
        {
            sampleRate_ = clamped;
            updateSampleRateCoefficients();
        }
    }

    void setSettings(const BlastSettings& s) noexcept
    {
        BlastSettings next = s;
        next.character = std::clamp(s.character, 0, 3);
        next.macro = std::clamp(s.macro, 0.0f, 100.0f);
        next.inputDriveDb = std::clamp(s.inputDriveDb, -24.0f, 24.0f);
        next.subBypassHz = std::clamp(s.subBypassHz, 40.0f, 200.0f);
        next.warmDrive = std::clamp(s.warmDrive, 0.0f, 100.0f);
        next.hardDrive = std::clamp(s.hardDrive, 0.0f, 100.0f);
        next.lpfCutoffHz = std::clamp(s.lpfCutoffHz, 20.0f, 20000.0f);
        next.lpfRes = std::clamp(s.lpfRes, 0.0f, 100.0f);
        next.compAmount = std::clamp(s.compAmount, 0.0f, 100.0f);
        next.oversampling = std::clamp(s.oversampling, 1, 4);
        next.safetyCeiling = std::clamp(s.safetyCeiling, 0, 1);
        next.mix = std::clamp(s.mix, 0.0f, 100.0f);
        next.outputDb = std::clamp(s.outputDb, -24.0f, 12.0f);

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
            || next.macro != settings_.macro
            || next.macroPreDrive != settings_.macroPreDrive
            || next.safetyCeiling != settings_.safetyCeiling
            || next.thick != settings_.thick
            || next.autoGain != settings_.autoGain
            || next.character != settings_.character
            || next.compAmount != settings_.compAmount;
        settings_ = next;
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
        compGain_ = 1.0f;
        compTarget_ = 1.0f;
        compControlCounter_ = 0;
        limiterGain_ = 1.0f;
        inSq_ = 0.0f;
        outSq_ = 0.0f;
        autoGainDb_ = 0.0f;
        lastAutoGainDb_ = 0.0f;
        agGainLin_ = 1.0f;
        smoothedGrDb_ = 0.0f;
        // Parameter smoothers (and biquad coefficients) snap to their
        // targets on the first process() after a reset, so prepare /
        // un-bypass / factor switches start from the current settings
        // instead of ramping from stale values. Changes after that
        // are smoothed per sample (10 ms time constant).
        smoothersPrimed_ = false;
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

    // In-place stereo processing. left/right must hold numSamples each.
    // No allocation, no locks.
    void process(float* left, float* right, int numSamples) noexcept
    {
        if (left == nullptr || right == nullptr || numSamples <= 0)
            return;
        if (static_cast<size_t>(numSamples) > dryL_.size())
            return; // caller prepared for a smaller block; never overrun

        // Parameter targets are cached by recomputeTargets() (called
        // from setSettings() only when a relevant setting changed).
        // The smoothed values (sm*_) move toward them per sample
        // with a 10 ms one-pole time constant, so automation / fast
        // knob moves do not produce block-boundary steps (zipper
        // noise). Biquad coefficients are interpolated the same way
        // (see Biquad). Once every smoother (and coefficient) has
        // converged to its target, the per-sample advance / lerp
        // work is skipped entirely until the next setting change.
        if (!smoothersPrimed_)
        {
            smInGain_ = tInGain_;
            smOutGain_ = tOutGain_;
            smMix_ = tMix_;
            smWarmW_ = tWarmW_;
            smHardW_ = tHardW_;
            smPreDrive_ = tPreDrive_;
            smCeilingLin_ = tCeilingLin_;
            smThick_ = tThick_;
            smAutoGainMix_ = tAutoGainMix_;
            smWarmAsymFactor_ = tWarmAsymFactor_;
            smHardCharGain_ = tHardCharGain_;
            smCompAmount_ = settings_.compAmount;
            smThreshLin_ = tThreshLin_;
            smCompInvDiff_ = tCompInvDiff_;
            compAttackCoeff_ = compAttackCoeffTarget_;
            compReleaseCoeff_ = compReleaseCoeffTarget_;
            for (auto& b : subLp_) b.snapCoeffs();
            for (auto& b : subHp_) b.snapCoeffs();
            for (auto& b : lpf_) b.snapCoeffs();
            for (auto& b : charFilter_) b.snapCoeffs();
            coeffsMoving_ = false;
            smoothersMoving_ = false;
            recomputeDerived();
            smoothersPrimed_ = true;
        }

        // Advance one smoother; returns true when it has converged
        // (snapped exactly onto the target). The snap threshold is
        // relative so large targets (Comp Amount 0..100, gains up
        // to ~16) converge in the same number of samples as small
        // ones.
        auto advance = [this](float& value, float target) noexcept -> bool
        {
            const float eps = 1e-6f * std::max(1.0f, std::abs(target));
            if (std::abs(target - value) <= eps)
            {
                value = target;
                return true;
            }
            value += (target - value) * smoothAlpha_;
            if (std::abs(target - value) <= eps)
            {
                value = target;
                return true;
            }
            return false;
        };

        const bool needDryCopy = settings_.applyMixAndOutput
            && (tMix_ < 1.0f || smMix_ < 0.999999f);

        float minCompGainThisBlock = 1.0f;

        for (int n = 0; n < numSamples; ++n)
        {
            float inL = left[n];
            float inR = right[n];
            if (!std::isfinite(inL)) inL = 0.0f;
            if (!std::isfinite(inR)) inR = 0.0f;
            if (std::abs(inL) < 1e-18f) inL = 0.0f;
            if (std::abs(inR) < 1e-18f) inR = 0.0f;

            if (needDryCopy)
            {
                dryL_[static_cast<size_t>(n)] = inL;
                dryR_[static_cast<size_t>(n)] = inR;
            }

            // Advance the parameter smoothers and interpolate the
            // biquad coefficients toward their targets. Both loops
            // stop as soon as everything has converged (steady
            // state costs two branch checks per sample).
            if (smoothersMoving_)
            {
                bool allConverged = true;
                allConverged &= advance(smInGain_, tInGain_);
                allConverged &= advance(smOutGain_, tOutGain_);
                allConverged &= advance(smMix_, tMix_);
                allConverged &= advance(smWarmW_, tWarmW_);
                allConverged &= advance(smHardW_, tHardW_);
                allConverged &= advance(smPreDrive_, tPreDrive_);
                allConverged &= advance(smCeilingLin_, tCeilingLin_);
                allConverged &= advance(smThick_, tThick_);
                allConverged &= advance(smAutoGainMix_, tAutoGainMix_);
                allConverged &= advance(smWarmAsymFactor_, tWarmAsymFactor_);
                allConverged &= advance(smHardCharGain_, tHardCharGain_);
                allConverged &= advance(smCompAmount_, settings_.compAmount);
                allConverged &= advance(smThreshLin_, tThreshLin_);
                allConverged &= advance(smCompInvDiff_, tCompInvDiff_);
                allConverged &= advance(compAttackCoeff_, compAttackCoeffTarget_);
                allConverged &= advance(compReleaseCoeff_, compReleaseCoeffTarget_);
                smoothersMoving_ = !allConverged;
                recomputeDerived();
            }
            if (coeffsMoving_)
            {
                bool stillMoving = false;
                for (auto& b : subLp_) { b.lerpCoeffs(smoothAlpha_); stillMoving |= !b.converged; }
                for (auto& b : subHp_) { b.lerpCoeffs(smoothAlpha_); stillMoving |= !b.converged; }
                for (auto& b : lpf_) { b.lerpCoeffs(smoothAlpha_); stillMoving |= !b.converged; }
                for (auto& b : charFilter_) { b.lerpCoeffs(smoothAlpha_); stillMoving |= !b.converged; }
                coeffsMoving_ = stillMoving;
            }

            const float warmW = smWarmW_;
            const float hardW = smHardW_;
            const float driveSum = driveSum_;
            const float preDrive = smPreDrive_;
            // fastWarm: u = x + a*x*|x| is odd and fastTanh is odd,
            // so the composition is odd: symmetric input yields no
            // DC and no even harmonics. fastHard is the DC source
            // (asymmetric clip limits); the Wet-path DC blocker
            // after recombination removes the resulting offset.
            auto fastWarm = [this](float x) noexcept -> float
            {
                const float u = x + warmAsym_ * x * std::abs(x);
                return fastTanh(warmK_ * u) * warmInvT_;
            };
            auto fastHard = [this](float x) noexcept -> float
            {
                return std::clamp(x * hardGain_, -hardNeg_, hardPos_);
            };

            float xL = inL * smInGain_;
            float xR = inR * smInGain_;

            // Auto-Gain input RMS: the raw (pre-gain) input.
            // Skipped once Auto-Gain is fully faded out (see the
            // output-RMS update below): re-enabling then starts
            // from the frozen estimates, but the correction is
            // slew-limited to 12 dB/s, so the stale start is
            // inaudible.
            if (settings_.autoGain || smAutoGainMix_ > 1e-6f)
                updateRms(inSq_, 0.5f * (inL * inL + inR * inR));

            // Low mono: 140 Hz low band is averaged across channels.
            // The high band comes from a matching Linkwitz-Riley
            // high-pass (not x - lowpass, whose phase lag would leave
            // a large low-frequency residual in each channel).
            if (settings_.lowMono)
            {
                const float lowL = monoLp_[0].process(monoLp_[1].process(xL));
                const float lowR = monoLp_[2].process(monoLp_[3].process(xR));
                const float monoLow = 0.5f * (lowL + lowR);
                xL = monoLow + monoHp_[0].process(monoHp_[1].process(xL));
                xR = monoLow + monoHp_[2].process(monoHp_[3].process(xR));
            }

            // Sub-protect split: low band bypasses crush / LPF / comp.
            // High band is the matching Linkwitz-Riley high-pass, so
            // low + high is flat in magnitude (all-pass sum).
            float lowL = 0.0f, lowR = 0.0f, highL = xL, highR = xR;
            if (settings_.subProtect)
            {
                lowL = subLp_[0].process(subLp_[1].process(xL));
                lowR = subLp_[2].process(subLp_[3].process(xR));
                highL = subHp_[0].process(subHp_[1].process(xL));
                highR = subHp_[2].process(subHp_[3].process(xR));
            }

            // Warm / Hard in parallel on the high band, driven harder
            // by the Macro-linked pre-drive (see above).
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
                const float hL = (hardW > 0.0f) ? fastHard(drvL) : highL;
                const float hR = (hardW > 0.0f) ? fastHard(drvR) : highR;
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

            // Character tone shaping (Punch / Bright / Hard) on the wet high band.
            // The filter stays in the path while its coefficients
            // are still interpolating back to identity (cutoff
            // returned to bypass): `converged` is the live-vs-
            // target check, so the 5x std::abs coeffsNearIdentity()
            // call is not needed here.
            if ((driveSum > 0.0f || smCompAmount_ > 0.0f)
                && (!charTargetBypass_ || !charFilter_[0].converged))
            {
                crushedL = charFilter_[0].process(crushedL);
                crushedR = charFilter_[1].process(crushedR);
            }

            // Low band also gets some crush (spec 5.7): 50% Warm on
            // the protected low band, so a gabber kick's fundamental
            // (50-150 Hz) gets harmonics instead of passing clean.
            // Hard clip is not applied to the low band, keeping the
            // bottom end from turning to mush. With Warm at 0% the
            // low band is untouched, as before.
            if (settings_.subProtect && warmW > 0.0f)
            {
                lowL = 0.5f * lowL + 0.5f * fastWarm(lowL * preDrive);
                lowR = 0.5f * lowR + 0.5f * fastWarm(lowR * preDrive);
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
            float wetL = dcL_.process(lowL + crushedL);
            float wetR = dcR_.process(lowR + crushedR);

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
                updateRms(outSq_, 0.5f * (wetL * wetL + wetR * wetR));
            if (settings_.autoGain)
            {
                if ((n & 15) == 0)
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
            if (!std::isfinite(outL)) outL = 0.0f;
            if (!std::isfinite(outR)) outR = 0.0f;

            left[n] = outL;
            right[n] = outR;
        }

        const float maxGrThisBlock = -20.0f * std::log10(std::max(minCompGainThisBlock, 1e-6f));
        smoothedGrDb_ = (maxGrThisBlock > smoothedGrDb_)
            ? maxGrThisBlock
            : smoothedGrDb_ * 0.9f + maxGrThisBlock * 0.1f;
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
    // negative limit 75% of the positive limit.
    static float hardShape(float x, float drive01) noexcept
    {
        if (drive01 <= 0.0f)
            return x;
        const float driveGain = 1.0f + drive01 * 2.5f;
        const float pos = 1.0f - 0.7f * drive01; // 1.0 .. 0.3
        const float neg = pos * 0.75f;
        return std::clamp(x * driveGain, -neg, pos);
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

        bool coeffsNearIdentity() const noexcept
        {
            return std::abs(b0 - 1.0f) < 1e-6f && std::abs(b1) < 1e-6f
                && std::abs(b2) < 1e-6f && std::abs(a1) < 1e-6f
                && std::abs(a2) < 1e-6f;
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

    void updateRms(float& sq, float instant) noexcept
    {
        sq += (instant - sq) * (1.0f - rmsCoeff_);
    }

    static float onePoleCoeff(double tauSeconds, double sampleRate) noexcept
    {
        return static_cast<float>(std::exp(-1.0 / (sampleRate * std::max(0.0001, tauSeconds))));
    }

    // Sample-rate-only coefficients: the 140 Hz mono split, the
    // limiter / RMS / smoother time constants and the DC blocker
    // rate. Called from prepare() / setSampleRate() only, so knob
    // moves and automation never recompute them. The biquad
    // targets and comp targets also depend on the sample rate,
    // so they are refreshed here too (via
    // updateParameterCoefficients()).
    void updateSampleRateCoefficients() noexcept
    {
        const double sr = sampleRate_;
        // The 140 Hz mono split never changes: snap it.
        for (int i = 0; i < 4; ++i)
        {
            monoLp_[i].setLowpass(140.0f, 0.70710678f, sr);
            monoLp_[i].snapCoeffs();
            monoHp_[i].setHighpass(140.0f, 0.70710678f, sr);
            monoHp_[i].snapCoeffs();
        }
        limiterAttackCoeff_ = onePoleCoeff(0.00005, sr); // 0.05 ms
        limiterReleaseCoeff_ = onePoleCoeff(0.100, sr);  // 100 ms
        rmsCoeff_ = onePoleCoeff(0.400, sr);             // 400 ms window
        autoGainSmoothCoeff_ = onePoleCoeff(0.100, sr);  // 100 ms smoothing
        smoothAlpha_ = 1.0f - onePoleCoeff(0.010, sr);   // 10 ms smoother
        agSmooth16_ = 1.0f - std::pow(autoGainSmoothCoeff_, 16.0f);
        agMaxStep_ = 12.0f * 16.0f / static_cast<float>(sr);
        dcL_.setSampleRate(sr);
        dcR_.setSampleRate(sr);
        updateParameterCoefficients();
    }

    // Parameter-dependent coefficients: sub-protect split, resonant
    // LPF, character shelf, and the compressor attack/release
    // targets (compAmount / thick / character). Called from
    // setSettings() only when one of those six fields changed
    // (coeffDirty), and from updateSampleRateCoefficients().
    void updateParameterCoefficients() noexcept
    {
        const double sr = sampleRate_;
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

        // Character tone shaping: subtle presence / air shelf per mode.
        float charFreq = 3000.0f;
        float charGainDb = 0.0f;
        if (settings_.character == 1)      { charFreq = 2200.0f; charGainDb = 1.5f; } // Punch
        else if (settings_.character == 2) { charFreq = 3500.0f; charGainDb = 3.0f; } // Bright
        else if (settings_.character == 3) { charFreq = 2500.0f; charGainDb = 2.0f; } // Hard
        charTargetBypass_ = (charGainDb == 0.0f);
        for (int i = 0; i < 2; ++i)
        {
            if (charTargetBypass_)
                charFilter_[i].setIdentity();
            else
                charFilter_[i].setHighShelf(charFreq, charGainDb, sr);
        }

        const CompParams cp = compParams(settings_.compAmount, settings_.thick, settings_.character);
        compAttackCoeffTarget_ = onePoleCoeff(cp.attackMs * 0.001, sr);
        compReleaseCoeffTarget_ = onePoleCoeff(cp.releaseMs * 0.001, sr);
        coeffsMoving_ = false;
        for (const auto& b : subLp_) coeffsMoving_ |= !b.converged;
        for (const auto& b : subHp_) coeffsMoving_ |= !b.converged;
        for (const auto& b : lpf_) coeffsMoving_ |= !b.converged;
        for (const auto& b : charFilter_) coeffsMoving_ |= !b.converged;
        // Comp attack/release coefficient targets may have moved.
        smoothersMoving_ = true;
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
        smoothersMoving_ = true;
    }

    // Derived per-sample crush constants. Only the part whose
    // inputs moved is recomputed: when only Output / Mix (or any
    // other non-crush smoother) is moving, smoothersMoving_ is
    // true but the Warm inputs are unchanged, so the fastTanh /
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
        if (smHardW_ != prevHardW_ || smHardCharGain_ != prevHardCharGain_)
        {
            prevHardW_ = smHardW_;
            prevHardCharGain_ = smHardCharGain_;
            hardGain_ = (1.0f + smHardW_ * 2.5f) * smHardCharGain_;
            hardPos_ = 1.0f - 0.7f * smHardW_;
            hardNeg_ = hardPos_ * 0.75f;
        }
    }

    // dB <-> linear conversions via exp2/log2 (same identities
    // as the compressor): 10*log10(x) == k10OverLog2_10*log2(x),
    // 10^(dB/20) == exp2(dB * kLog2_10Over20).
    static constexpr float k10OverLog2_10 = 3.010299956639812f; // 10 * log10(2)
    static constexpr float kLog2_10Over20 = 0.1660964047443681f; // log2(10) / 20

    BlastSettings settings_;
    double sampleRate_ = 44100.0;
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
    float smoothAlpha_ = 0.0f;
    float agSmooth16_ = 0.0f;
    float agMaxStep_ = 0.0f;
    float agGainLin_ = 1.0f;
    bool smoothersMoving_ = true;
    bool coeffsMoving_ = true;

    // Derived crush constants (see recomputeDerived()).
    float driveSum_ = 0.0f;
    float warmK_ = 0.5f;
    float warmInvT_ = 1.0f;
    float warmAsym_ = 0.0f;
    float hardGain_ = 1.0f;
    float hardPos_ = 1.0f;
    float hardNeg_ = 0.75f;
    // Last inputs recomputeDerived() was computed from (-1 =
    // "never", outside the 0..1 / 0.2..0.25 ranges).
    float prevWarmW_ = -1.0f;
    float prevWarmAsymFactor_ = -1.0f;
    float prevHardW_ = -1.0f;
    float prevHardCharGain_ = -1.0f;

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
    // sample in process(); snapped to target after reset()).
    bool smoothersPrimed_ = false;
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
    float smCompAmount_ = 0.0f;
    float smThreshLin_ = 1.0f;
    float smCompInvDiff_ = 0.0f;

    float compAttackCoeff_ = 0.0f;
    float compReleaseCoeff_ = 0.0f;
    float compAttackCoeffTarget_ = 0.0f;
    float compReleaseCoeffTarget_ = 0.0f;
    float limiterAttackCoeff_ = 0.0f;
    float limiterReleaseCoeff_ = 0.0f;
    float rmsCoeff_ = 0.0f;
    float autoGainSmoothCoeff_ = 0.0f;

    float compEnv_ = 0.0f;
    float compGain_ = 1.0f;
    float compTarget_ = 1.0f;
    int compControlCounter_ = 0;
    float limiterGain_ = 1.0f;
    float inSq_ = 0.0f;
    float outSq_ = 0.0f;
    float autoGainDb_ = 0.0f;
    float lastAutoGainDb_ = 0.0f;
    float smoothedGrDb_ = 0.0f;

    std::vector<float> dryL_;
    std::vector<float> dryR_;
};

} // namespace sdblast
