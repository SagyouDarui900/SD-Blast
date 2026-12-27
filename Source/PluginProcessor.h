#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>
#include "BlastEngine.h"
#include <array>
#include <atomic>

class SDBlastAudioProcessor : public juce::AudioProcessor,
                              private juce::AudioProcessorValueTreeState::Listener,
                              private juce::AsyncUpdater
{
public:
    SDBlastAudioProcessor();
    ~SDBlastAudioProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;

    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;

    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    juce::AudioProcessorParameter* getBypassParameter() const override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "SD-Blast"; }

    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    // Factory programs (VST3 Program API): the 12 built-in presets
    // are exposed to the host (REAPER preset menu / program change)
    // via getNumPresets() / getPresetName() / applyPresetByIndex().
    // Custom state (savedPresetIndex == -1) has no program number,
    // so getCurrentProgram() reports 0 there; setCurrentProgram()
    // guards the host echo after a Custom state restore (see the
    // .cpp) so restoring Custom does not re-apply Default.
    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    // Factory presets are read-only: renaming is a no-op.
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    juce::AudioProcessorValueTreeState& getAPVTS() noexcept { return apvts; }

    // Meter values for the editor (message thread reads only).
    float getInPeakDb() const noexcept { return inPeakDb.load(std::memory_order_relaxed); }
    float getOutPeakDb() const noexcept { return outPeakDb.load(std::memory_order_relaxed); }
    float getGainReductionDb() const noexcept { return grDb.load(std::memory_order_relaxed); }
    float getAutoGainDb() const noexcept { return autoGainDb.load(std::memory_order_relaxed); }
    float consumeHeldInPeakDb() noexcept { return heldInPeakDb.exchange(-100.0f, std::memory_order_relaxed); }
    float consumeHeldOutPeakDb() noexcept { return heldOutPeakDb.exchange(-100.0f, std::memory_order_relaxed); }

    // Fixed Light / Orange palette: no theme is saved. A themeId or
    // isLightTheme property in an old saved state is ignored on restore.
    int getSavedPresetIndex() const noexcept { return savedPresetIndex.load(std::memory_order_relaxed); }
    void setSavedPresetIndex(int idx) noexcept { savedPresetIndex.store(juce::jlimit(-1, getNumPresets() - 1, idx), std::memory_order_relaxed); }

    // Macro link (spec 5.2). The link state is saved in the state
    // (linkWarm / linkHard / linkComp properties); states saved
    // before that have no properties and load with the link OFF for
    // all three, so the stored values (e.g. Default Comp 25%) are
    // the effective values. Moving Macro or changing Character
    // links all three (targets from spec 5.1); changing an
    // individual Warm/Hard/Comp value unlinks that one. Applying a
    // preset unlinks all three (its values are explicit).
    //
    // The change watch lives here (APVTS listener), not in the
    // editor timer, so host automation links / unlinks the same
    // way whether the editor is open or closed. The listener only
    // stores atomics, so it is safe on the audio thread (automation
    // changes are delivered synchronously from processBlock's
    // thread). Internal writes (preset apply, A/B recall, state
    // restore, linked-knob sync) suppress the watch.
    void noteManualEdit(const juce::String& paramId) noexcept;
    void noteMacroEdit() noexcept;
    void notePresetApplied() noexcept;
    // Applies a factory preset with the link watch suppressed, then
    // unlinks all three (the preset values are explicit).
    void applyPresetByIndex(int presetIndex);
    // Writes a linked Warm/Hard/Comp parameter to its Macro target
    // (Macro-link sync) with the link watch suppressed and a
    // change gesture around the host notification. Called from the
    // message thread only (handleAsyncUpdate); the editor timer
    // only moves the knob display (dontSendNotification).
    void writeLinkedParameterValue(const juce::String& paramId, float plainValue);

    // A/B slots (SD-Verb pattern): full APVTS snapshots plus the
    // Macro link state, held by the processor so they survive the
    // editor being closed and reopened. recallAbSlot on a
    // never-stored slot seeds it with the current state and
    // switches to it (first click is a no-op sound-wise). Slots
    // are part of the saved state (schemaVersion 2, audit fix
    // 2026-12-22): getStateInformation stores both slots and the
    // active slot, setStateInformation restores them. States
    // saved before that (no A/B data) load with slot A seeded
    // from the restored parameters and slot B never-stored.
    void storeAbSlot(int slot);
    void recallAbSlot(int slot);
    int getAbActiveSlot() const noexcept { return abActiveSlot.load(std::memory_order_relaxed); }
    bool hasAbSlot(int slot) const noexcept;
    float getEffectiveWarm() const noexcept { return effectiveWarm.load(std::memory_order_relaxed); }
    float getEffectiveHard() const noexcept { return effectiveHard.load(std::memory_order_relaxed); }
    float getEffectiveComp() const noexcept { return effectiveComp.load(std::memory_order_relaxed); }
    bool isWarmLinked() const noexcept { return linkWarm.load(std::memory_order_relaxed); }
    bool isHardLinked() const noexcept { return linkHard.load(std::memory_order_relaxed); }
    bool isCompLinked() const noexcept { return linkComp.load(std::memory_order_relaxed); }
    uint64_t getStateRestoreCount() const noexcept { return stateRestoreCount.load(std::memory_order_relaxed); }

    // Presets (0..5 original + 6..11 extended).
    static void applyPreset(juce::AudioProcessorValueTreeState& apvts, int presetIndex);
    static int getNumPresets() noexcept { return 14; }
    static juce::String getPresetName(int presetIndex);

    // Parameter IDs (spec 5.3, 18 items, plus bypass like SD-Maxi)
    static const juce::String paramCharacter;
    static const juce::String paramMacro;
    static const juce::String paramInputDrive;
    static const juce::String paramSubProtect;
    static const juce::String paramSubBypass;
    static const juce::String paramSubWarm;
    static const juce::String paramLowMono;
    static const juce::String paramWarmDrive;
    static const juce::String paramHardDrive;
    static const juce::String paramLpfCutoff;
    static const juce::String paramLpfRes;
    static const juce::String paramCompAmount;
    static const juce::String paramThick;
    static const juce::String paramOversampling;
    static const juce::String paramAutoGain;
    static const juce::String paramSafetyCeiling;
    static const juce::String paramMix;
    static const juce::String paramOutput;
    static const juce::String paramBypass;

    // Flushes any pending AsyncUpdater work (used by tests to verify
    // deferred setLatencySamples() updates deterministically).
    void flushPendingAsyncUpdates() { handleUpdateNowIfNeeded(); }

private:
    juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
    void parameterChanged(const juce::String& parameterID, float newValue) override;

    // Macro-link host sync (AsyncUpdater): parameterChanged() runs
    // on any thread (host automation can arrive on the audio
    // thread), so it only records the change and triggers this
    // update. handleAsyncUpdate() runs on the message thread and
    // writes the linked Warm/Hard/Comp parameters to their Macro
    // targets once (AsyncUpdater coalesces repeated triggers
    // during a drag). Link flags are re-read when it fires, so a
    // preset apply / unlink in between is honoured. With the
    // editor closed the host parameters now follow Macro too;
    // before, only the editor timer wrote them.
    void handleAsyncUpdate() override;
    void syncLinkedParametersToMacro();

    // Shared implementation for processBlock / processBlockBypassed.
    // forceBypass is true when the host bypassed the plugin (the
    // wrapper calls processBlockBypassed); the internal bypass
    // parameter is honoured in both entry points. Routing both
    // through one state machine keeps the 10 ms bypass crossfade
    // and the latency-aligned dry path identical for host bypass
    // and the plugin's own Bypass button.
    void processCommon(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi, bool forceBypass);
    void sanitizeSlotStateTree(juce::ValueTree& tree) const;

    // Writes the input into the dry delay ring and replaces the
    // buffer with the latency-delayed dry signal (settled bypass).
    void outputLatencyAlignedDry(juce::AudioBuffer<float>& buffer, int numSamples);

    juce::AudioProcessorValueTreeState apvts;
    sdblast::BlastEngine engine;

    // Raw parameter pointers cached once in the constructor so
    // processBlock does not repeat 19 string-keyed APVTS lookups
    // per block. The pointers stay valid for the processor's
    // lifetime (parameters are created with the APVTS layout).
    std::atomic<float>* pCharacter = nullptr;
    std::atomic<float>* pMacro = nullptr;
    std::atomic<float>* pInputDrive = nullptr;
    std::atomic<float>* pSubProtect = nullptr;
    std::atomic<float>* pSubBypass = nullptr;
    std::atomic<float>* pSubWarm = nullptr;
    std::atomic<float>* pLowMono = nullptr;
    std::atomic<float>* pWarmDrive = nullptr;
    std::atomic<float>* pHardDrive = nullptr;
    std::atomic<float>* pLpfCutoff = nullptr;
    std::atomic<float>* pLpfRes = nullptr;
    std::atomic<float>* pCompAmount = nullptr;
    std::atomic<float>* pThick = nullptr;
    std::atomic<float>* pOversampling = nullptr;
    std::atomic<float>* pAutoGain = nullptr;
    std::atomic<float>* pSafetyCeiling = nullptr;
    std::atomic<float>* pMix = nullptr;
    std::atomic<float>* pOutput = nullptr;
    std::atomic<float>* pBypass = nullptr;

    // Oversamplers are constructed once (factor fixed at construction) and
    // selected at run time, so switching the factor never allocates.
    // The low band (Sub Protect) runs through a second oversampler
    // pair of the same factor (audit fix 2026-12-22): the low band
    // is produced at the crush rate, so it must be downsampled by
    // its own filter pair (re-using the high-band downsampler would
    // filter the low band twice).
    juce::dsp::Oversampling<float> oversampling2x;
    juce::dsp::Oversampling<float> oversampling4x;
    juce::dsp::Oversampling<float> oversampling8x;
    juce::dsp::Oversampling<float> oversampling2xLow;
    juce::dsp::Oversampling<float> oversampling4xLow;
    juce::dsp::Oversampling<float> oversampling8xLow;
    // Safety Ceiling level (-0.2 dBFS) as a linear gain, used by the
    // final clamp after the Output trim (audit fix 2026-12-22).
    // The value lives in PluginProcessor.cpp (kMinus02dBLin).
    std::array<std::vector<float>, 2> dryDelayBuffer;
    int dryDelayWritePos = 0;
    // Low-band scratch at the base rate for the oversampling path:
    // the low oversampler downsamples into it, and the engine's
    // dynamics stage reads it. Sized in prepareToPlay; chunked
    // use only. (The crush-rate low band goes straight into the
    // low oversampler's internal upsampled buffer.)
    juce::AudioBuffer<float> lowBaseBuffer;
    int preparedBlockSize = 512;
    int currentFactor = 1; // 1, 2, 4 or 8
    bool prevOsSubProtect = false;
    std::atomic<int> currentLatencySamples { 0 };
    std::atomic<int> pendingLatencySamples { -1 };
    std::atomic<bool> pendingMacroSync { false };

    // Mix / Output smoothing for the oversampling path, where the
    // wrapper (not the engine) applies them against the delayed
    // dry signal. 10 ms linear ramp, snapped on prepare and on
    // oversampling factor switches.
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> osMixSmoothed;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> osOutputGainSmoothed;
    bool osSmoothersPrimed = false;
    // Output-gain (dB -> linear) cache for the oversampling path:
    // std::pow runs only when outputDb changed, not every block.
    float outputGainCacheDb = 0.0f;
    float outputGainCacheLin = 1.0f;
    bool outputGainCacheValid = false;

    // Bypass crossfade: 1.0 = active (wet), 0.0 = bypassed
    // (latency-aligned dry), 10 ms linear ramp. While the ramp is
    // moving the engine keeps processing so the fade has a live
    // wet signal; once it settles at 0.0 the engine state is
    // reset once (preserving the Auto-Gain correction) and only
    // the dry ring runs. bypassPrimed snaps the ramp to the
    // current bypass state on the first block after prepare, so
    // starting bypassed does not fade in from wet.
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> bypassMixSmoothed;
    bool bypassPrimed = false;
    bool bypassResetDone = false;
    // Dry copy for the 1x crossfade (latency 0: the dry signal is
    // the block input). Sized in prepareToPlay; chunked use only.
    juce::AudioBuffer<float> bypassDryScratch;

    // > 0 while an internal parameter write (preset apply, A/B
    // recall, state restore, linked-knob sync) is in progress; the
    // APVTS listener ignores changes then.
    std::atomic<int> suppressLinkWatch { 0 };

    mutable juce::CriticalSection abLock;
    juce::ValueTree abSlotA;
    juce::ValueTree abSlotB;
    std::atomic<int> abActiveSlot { 0 };

    std::atomic<bool> linkWarm { false };
    std::atomic<bool> linkHard { false };
    std::atomic<bool> linkComp { false };
    std::atomic<float> effectiveWarm { 25.0f };
    std::atomic<float> effectiveHard { 0.0f };
    std::atomic<float> effectiveComp { 25.0f };

    std::atomic<int> savedPresetIndex { 0 };
    std::atomic<uint64_t> stateRestoreCount { 0 };
    // Set by setStateInformation() when a Custom state (preset
    // index -1) was restored: the next setCurrentProgram(0) is
    // the host echoing getCurrentProgram() (which reports 0 for
    // Custom) and must not re-apply Default. Consumed by that
    // one call; cleared by any explicit preset application.
    std::atomic<bool> ignoreNextProgramZeroAfterRestore { false };
    std::atomic<float> inPeakDb { -100.0f };
    std::atomic<float> outPeakDb { -100.0f };
    std::atomic<float> heldInPeakDb { -100.0f };
    std::atomic<float> heldOutPeakDb { -100.0f };
    std::atomic<float> grDb { 0.0f };
    std::atomic<float> autoGainDb { 0.0f };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SDBlastAudioProcessor)
};
