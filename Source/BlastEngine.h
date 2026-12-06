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
//   soft saturation, small
//   asymmetric component) and Hard (asymmetric hard clip) blended
//   in parallel -> resonant low-pass -> linked compressor
//   -> safety limiter (-0.2 dBFS, 100 ms release, plus a hard clamp
//   that guarantees the ceiling) -> Auto-Gain (RMS, 400 ms window,
//   100 ms smoothing, +/-12 dB, slew-limited to 12 dB/s)
//   -> Dry/Wet mix -> output trim.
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
        updateCoefficients();
    }

    void setSampleRate(double sampleRate) noexcept
    {
        const double clamped = std::max(8000.0, sampleRate);
        if (clamped != sampleRate_)
        {
            sampleRate_ = clamped;
            updateCoefficients();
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
        settings_ = next;
        if (coeffDirty)
            updateCoefficients();
    }

    void reset() noexcept
    {
        for (auto& b : subLp_) b.reset();
        for (auto& b : subHp_) b.reset();
        for (auto& b : monoLp_) b.reset();
        for (auto& b : monoHp_) b.reset();
        for (auto& b : lpf_) b.reset();
        for (auto& b : charFilter_) b.reset();
        compEnv_ = 0.0f;
        compGain_ = 1.0f;
        limiterGain_ = 1.0f;
        inSq_ = 0.0f;
        outSq_ = 0.0f;
        autoGainDb_ = 0.0f;
        smoothedGrDb_ = 0.0f;
        peakHoldDb_ = -100.0f;
        inPeakHoldDb_ = -100.0f;
    }

    // In-place stereo processing. left/right must hold numSamples each.
    // No allocation, no locks.
    void process(float* left, float* right, int numSamples) noexcept
    {
        if (left == nullptr || right == nullptr || numSamples <= 0)
            return;
        if (static_cast<size_t>(numSamples) > dryL_.size())
            return; // caller prepared for a smaller block; never overrun

        const float inGain = std::pow(10.0f, settings_.inputDriveDb / 20.0f);
        const float outGain = std::pow(10.0f, settings_.outputDb / 20.0f);
        const float mix = settings_.mix * 0.01f;
        const float dryMix = 1.0f - mix;
        const float warmW = settings_.warmDrive * 0.01f;
        const float hardW = settings_.hardDrive * 0.01f;
        const float driveSum = warmW + hardW;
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
        const float preDrive = std::pow(10.0f, preDriveDb / 20.0f);
        const float ceilingLin = (settings_.safetyCeiling == 1)
            ? std::pow(10.0f, -0.2f / 20.0f) : 10.0f;

        const CompParams cp = compParams(settings_.compAmount, settings_.thick, settings_.character);
        const float threshLin = std::pow(10.0f, cp.thresholdDb / 20.0f);
        const float compRatio = std::max(1.0f, cp.ratio);
        const float compInvDiff = 1.0f - 1.0f / compRatio;

        // Precompute waveshaper parameters outside the per-sample loop to avoid
        // repeated std::tanh(k) calls at oversampled rates.
        const float warmK = 0.5f + warmW * 4.0f;
        const float warmTanhK = (warmW > 0.0f) ? fastTanh(warmK) : 1.0f;
        const float warmInvT = (warmTanhK > 1e-6f) ? (1.0f / warmTanhK) : 1.0f;
        const float warmAsym = ((settings_.character == 0) ? 0.25f : 0.20f) * warmW;

        const float hardGain = (1.0f + hardW * 2.5f) * ((settings_.character == 3) ? 1.2f : 1.0f);
        const float hardPos = 1.0f - 0.7f * hardW;
        const float hardNeg = hardPos * 0.75f;

        auto fastWarm = [&](float x) noexcept -> float
        {
            const float u = x + warmAsym * x * std::abs(x);
            return fastTanh(warmK * u) * warmInvT;
        };
        auto fastHard = [&](float x) noexcept -> float
        {
            return std::clamp(x * hardGain, -hardNeg, hardPos);
        };

        float agGainLin = settings_.autoGain ? std::pow(10.0f, autoGainDb_ / 20.0f) : 1.0f;
        const float agMaxStep = 12.0f * 16.0f / static_cast<float>(sampleRate_);
        const float agSmooth16 = 1.0f - std::pow(autoGainSmoothCoeff_, 16.0f);
        const bool needDryCopy = (mix < 1.0f);
        const bool needComp = (compRatio > 1.0f);

        float minCompGainThisBlock = 1.0f;
        float peakThisBlock = 0.0f;
        float inPeakThisBlock = 0.0f;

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
            inPeakThisBlock = std::max(inPeakThisBlock, std::max(std::abs(inL), std::abs(inR)));

            float xL = inL * inGain;
            float xR = inR * inGain;

            // Auto-Gain input RMS: the raw (pre-gain) input.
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
                const float wL = (warmW > 0.0f) ? fastWarm(highL * preDrive) : highL;
                const float wR = (warmW > 0.0f) ? fastWarm(highR * preDrive) : highR;
                const float hL = (hardW > 0.0f) ? fastHard(highL * preDrive) : highL;
                const float hR = (hardW > 0.0f) ? fastHard(highR * preDrive) : highR;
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
            if (!charBypass_ && (driveSum > 0.0f || settings_.compAmount > 0.0f))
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

            // Resonant low-pass on the crushed high band.
            if (!lpfBypass_)
            {
                crushedL = lpf_[0].process(crushedL);
                crushedR = lpf_[1].process(crushedR);
            }

            // Linked compressor on the high band.
            if (needComp)
            {
                const float det = std::max(std::abs(crushedL), std::abs(crushedR));
                const float envCoeff = (det > compEnv_) ? compAttackCoeff_ : compReleaseCoeff_;
                compEnv_ += (det - compEnv_) * (1.0f - envCoeff);
                float compTarget = 1.0f;
                if (compEnv_ > threshLin && compEnv_ > 0.0f)
                    compTarget = std::pow(threshLin / compEnv_, compInvDiff);
                const float compCoeff = (compTarget < compGain_) ? compAttackCoeff_ : compReleaseCoeff_;
                compGain_ += (compTarget - compGain_) * (1.0f - compCoeff);
                crushedL *= compGain_;
                crushedR *= compGain_;
                if (compGain_ < minCompGainThisBlock)
                    minCompGainThisBlock = compGain_;
            }
            else
            {
                compEnv_ = 0.0f;
                compGain_ = 1.0f;
            }
            if (settings_.thick)
            {
                // Low-cost polynomial density/warmth boost for Thick mode.
                crushedL = (crushedL * 1.18f) / (1.0f + 0.18f * std::abs(crushedL));
                crushedR = (crushedR * 1.18f) / (1.0f + 0.18f * std::abs(crushedR));
            }

            // Recombine, then the safety limiter.
            float wetL = lowL + crushedL;
            float wetR = lowR + crushedR;

            const float peak = std::max(std::abs(wetL), std::abs(wetR));
            float limTarget = 1.0f;
            if (settings_.safetyCeiling == 1 && peak > ceilingLin && peak > 0.0f)
                limTarget = ceilingLin / peak;
            const float limCoeff = (limTarget < limiterGain_) ? limiterAttackCoeff_ : limiterReleaseCoeff_;
            limiterGain_ += (limTarget - limiterGain_) * (1.0f - limCoeff);
            wetL *= limiterGain_;
            wetR *= limiterGain_;
            wetL = std::clamp(wetL, -ceilingLin, ceilingLin);
            wetR = std::clamp(wetR, -ceilingLin, ceilingLin);

            // Auto-Gain output RMS: post-limiter wet signal, pre-mix.
            // Update gain curve every 16 samples (400 ms RMS window makes 16-sample
            // control rate indistinguishable while reducing log10/pow CPU by 16x).
            updateRms(outSq_, 0.5f * (wetL * wetL + wetR * wetR));
            if (settings_.autoGain)
            {
                if ((n & 15) == 0)
                {
                    float targetDb = 0.0f;
                    if (inSq_ > 1e-12f && outSq_ > 1e-12f)
                        targetDb = std::clamp(10.0f * std::log10(inSq_ / outSq_), -12.0f, 12.0f);
                    autoGainDb_ += (targetDb - autoGainDb_) * agSmooth16;
                    autoGainDb_ = std::clamp(autoGainDb_, lastAutoGainDb_ - agMaxStep, lastAutoGainDb_ + agMaxStep);
                    lastAutoGainDb_ = autoGainDb_;
                    agGainLin = std::pow(10.0f, autoGainDb_ / 20.0f);
                }
                wetL *= agGainLin;
                wetR *= agGainLin;
            }
            else
            {
                autoGainDb_ = 0.0f;
                lastAutoGainDb_ = 0.0f;
            }

            // Final wet ceiling guard after Auto-Gain so 1x and 2x/4x share
            // identical ceiling behaviour even when Auto-Gain boosts heavily.
            if (settings_.safetyCeiling == 1)
            {
                wetL = std::clamp(wetL, -ceilingLin, ceilingLin);
                wetR = std::clamp(wetR, -ceilingLin, ceilingLin);
            }

            float outL = (needDryCopy ? (dryL_[static_cast<size_t>(n)] * dryMix + wetL * mix) : wetL) * outGain;
            float outR = (needDryCopy ? (dryR_[static_cast<size_t>(n)] * dryMix + wetR * mix) : wetR) * outGain;
            if (!std::isfinite(outL)) outL = 0.0f;
            if (!std::isfinite(outR)) outR = 0.0f;

            left[n] = outL;
            right[n] = outR;

            const float pk = std::max(std::abs(outL), std::abs(outR));
            if (pk > peakThisBlock)
                peakThisBlock = pk;
        }

        const float maxGrThisBlock = -20.0f * std::log10(std::max(minCompGainThisBlock, 1e-6f));
        smoothedGrDb_ = (maxGrThisBlock > smoothedGrDb_)
            ? maxGrThisBlock
            : smoothedGrDb_ * 0.9f + maxGrThisBlock * 0.1f;
        const float pkDb = (peakThisBlock > 1e-9f) ? 20.0f * std::log10(peakThisBlock) : -100.0f;
        peakHoldDb_ = std::max(pkDb, peakHoldDb_ - 0.001f);
        const float inPkDb = (inPeakThisBlock > 1e-9f) ? 20.0f * std::log10(inPeakThisBlock) : -100.0f;
        inPeakHoldDb_ = std::max(inPkDb, inPeakHoldDb_ - 0.001f);
    }

    float getGainReductionDb() const noexcept { return smoothedGrDb_; }
    float getPeakDb() const noexcept { return peakHoldDb_; }
    float getInPeakDb() const noexcept { return inPeakHoldDb_; }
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
    // k grows with drive; a small asymmetric term adds even harmonics.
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
    struct Biquad
    {
        float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
        float z1 = 0.0f, z2 = 0.0f;

        void reset() noexcept { z1 = z2 = 0.0f; }

        void setLowpass(float freqHz, float q, double sampleRate) noexcept
        {
            const double w0 = 2.0 * 3.141592653589793 * static_cast<double>(freqHz) / sampleRate;
            const double alpha = std::sin(w0) / (2.0 * static_cast<double>(q));
            const double cosw = std::cos(w0);
            const double a0 = 1.0 + alpha;
            b0 = static_cast<float>((1.0 - cosw) / 2.0 / a0);
            b1 = static_cast<float>((1.0 - cosw) / a0);
            b2 = b0;
            a1 = static_cast<float>(-2.0 * cosw / a0);
            a2 = static_cast<float>((1.0 - alpha) / a0);
        }

        void setHighpass(float freqHz, float q, double sampleRate) noexcept
        {
            const double w0 = 2.0 * 3.141592653589793 * static_cast<double>(freqHz) / sampleRate;
            const double alpha = std::sin(w0) / (2.0 * static_cast<double>(q));
            const double cosw = std::cos(w0);
            const double a0 = 1.0 + alpha;
            b0 = static_cast<float>((1.0 + cosw) / 2.0 / a0);
            b1 = static_cast<float>(-(1.0 + cosw) / a0);
            b2 = b0;
            a1 = static_cast<float>(-2.0 * cosw / a0);
            a2 = static_cast<float>((1.0 - alpha) / a0);
        }

        void setHighShelf(float freqHz, float gainDb, double sampleRate) noexcept
        {
            const double A = std::pow(10.0, static_cast<double>(gainDb) / 40.0);
            const double w0 = 2.0 * 3.141592653589793 * static_cast<double>(freqHz) / sampleRate;
            const double cosw = std::cos(w0);
            const double sinw = std::sin(w0);
            const double alpha = sinw / 1.4142135623730951; // S = 1 (Q = 1/sqrt(2))
            const double twoSqrtAAlpha = 2.0 * std::sqrt(A) * alpha;
            const double a0 = (A + 1.0) - (A - 1.0) * cosw + twoSqrtAAlpha;
            b0 = static_cast<float>(A * ((A + 1.0) + (A - 1.0) * cosw + twoSqrtAAlpha) / a0);
            b1 = static_cast<float>(-2.0 * A * ((A - 1.0) + (A + 1.0) * cosw) / a0);
            b2 = static_cast<float>(A * ((A + 1.0) + (A - 1.0) * cosw - twoSqrtAAlpha) / a0);
            a1 = static_cast<float>(2.0 * ((A - 1.0) - (A + 1.0) * cosw) / a0);
            a2 = static_cast<float>(((A + 1.0) - (A - 1.0) * cosw - twoSqrtAAlpha) / a0);
        }

        float process(float x) noexcept
        {
            const float y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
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

    void updateCoefficients() noexcept
    {
        const double sr = sampleRate_;
        // Linkwitz-Riley 2nd-order crossover: two cascaded Butterworth
        // (Q = 1/sqrt(2)) low-pass sections and two matching high-pass
        // sections. Low + high is flat in magnitude (all-pass sum).
        for (int i = 0; i < 4; ++i)
        {
            subLp_[i].setLowpass(settings_.subBypassHz, 0.70710678f, sr);
            subHp_[i].setHighpass(settings_.subBypassHz, 0.70710678f, sr);
            monoLp_[i].setLowpass(140.0f, 0.70710678f, sr);
            monoHp_[i].setHighpass(140.0f, 0.70710678f, sr);
        }

        // Resonant LPF: Q from 0.707 (Res 0%) to ~8 (Res 100%).
        const float res = settings_.lpfRes * 0.01f;
        const float q = 0.70710678f + res * res * 7.3f;
        for (int i = 0; i < 2; ++i)
            lpf_[i].setLowpass(settings_.lpfCutoffHz, q, sr);
        lpfBypass_ = (settings_.lpfCutoffHz >= 20000.0f && settings_.lpfRes <= 0.0f);

        // Character tone shaping: subtle presence / air shelf per mode.
        float charFreq = 3000.0f;
        float charGainDb = 0.0f;
        if (settings_.character == 1)      { charFreq = 2200.0f; charGainDb = 1.5f; } // Punch
        else if (settings_.character == 2) { charFreq = 3500.0f; charGainDb = 3.0f; } // Bright
        else if (settings_.character == 3) { charFreq = 2500.0f; charGainDb = 2.0f; } // Hard
        charBypass_ = (charGainDb == 0.0f);
        if (!charBypass_)
        {
            for (int i = 0; i < 2; ++i)
                charFilter_[i].setHighShelf(charFreq, charGainDb, sr);
        }

        const CompParams cp = compParams(settings_.compAmount, settings_.thick, settings_.character);
        compAttackCoeff_ = onePoleCoeff(cp.attackMs * 0.001, sr);
        compReleaseCoeff_ = onePoleCoeff(cp.releaseMs * 0.001, sr);
        limiterAttackCoeff_ = onePoleCoeff(0.00005, sr); // 0.05 ms
        limiterReleaseCoeff_ = onePoleCoeff(0.100, sr);  // 100 ms
        rmsCoeff_ = onePoleCoeff(0.400, sr);             // 400 ms window
        autoGainSmoothCoeff_ = onePoleCoeff(0.100, sr);  // 100 ms smoothing
        coeffsValid_ = true;
    }

    BlastSettings settings_;
    double sampleRate_ = 44100.0;
    double maxSampleRate_ = 44100.0;
    int maxBlockSize_ = 512;
    bool coeffsValid_ = false;

    std::array<Biquad, 4> subLp_;  // [L1, L2, R1, R2] cascaded pairs
    std::array<Biquad, 4> subHp_;  // matching high-pass pairs
    std::array<Biquad, 4> monoLp_; // [L1, L2, R1, R2] at 140 Hz
    std::array<Biquad, 4> monoHp_; // matching high-pass pairs at 140 Hz
    std::array<Biquad, 2> lpf_;    // [L, R]
    std::array<Biquad, 2> charFilter_; // [L, R]
    bool lpfBypass_ = true;
    bool charBypass_ = true;

    float compAttackCoeff_ = 0.0f;
    float compReleaseCoeff_ = 0.0f;
    float limiterAttackCoeff_ = 0.0f;
    float limiterReleaseCoeff_ = 0.0f;
    float rmsCoeff_ = 0.0f;
    float autoGainSmoothCoeff_ = 0.0f;

    float compEnv_ = 0.0f;
    float compGain_ = 1.0f;
    float limiterGain_ = 1.0f;
    float inSq_ = 0.0f;
    float outSq_ = 0.0f;
    float autoGainDb_ = 0.0f;
    float lastAutoGainDb_ = 0.0f;
    float smoothedGrDb_ = 0.0f;
    float peakHoldDb_ = -100.0f;
    float inPeakHoldDb_ = -100.0f;

    std::vector<float> dryL_;
    std::vector<float> dryR_;
};

} // namespace sdblast
