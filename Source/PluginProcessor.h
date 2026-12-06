#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>
#include "BlastEngine.h"
#include <array>
#include <atomic>

class SDBlastAudioProcessor : public juce::AudioProcessor
{
public:
    SDBlastAudioProcessor();
    ~SDBlastAudioProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;

    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;

    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "SD-Blast"; }

    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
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

    // Theme ID: 0=LightOrange, 1=DarkOrange, 2=LightCyan, 3=DarkCyan
    // (default LightOrange, like SD-Verb; a restored state overrides it)
    int getSavedThemeId() const noexcept { return savedThemeId.load(std::memory_order_relaxed); }
    void setSavedThemeId(int themeId) noexcept { savedThemeId.store(juce::jlimit(0, 3, themeId), std::memory_order_relaxed); }
    int getSavedPresetIndex() const noexcept { return savedPresetIndex.load(std::memory_order_relaxed); }
    void setSavedPresetIndex(int idx) noexcept { savedPresetIndex.store(juce::jlimit(-1, getNumPresets() - 1, idx), std::memory_order_relaxed); }

    // Macro link (spec 5.2). At load the link is OFF for all three, so
    // the preset values (e.g. Default Comp 25%) are the effective
    // values. Moving Macro links them (targets from spec 5.1);
    // dragging an individual Warm/Hard/Comp slider unlinks that one.
    // Applying a preset unlinks all three (its values are explicit).
    void noteManualEdit(const juce::String& paramId) noexcept;
    void noteMacroEdit() noexcept;
    void notePresetApplied() noexcept;
    float getEffectiveWarm() const noexcept { return effectiveWarm.load(std::memory_order_relaxed); }
    float getEffectiveHard() const noexcept { return effectiveHard.load(std::memory_order_relaxed); }
    float getEffectiveComp() const noexcept { return effectiveComp.load(std::memory_order_relaxed); }
    bool isWarmLinked() const noexcept { return linkWarm.load(std::memory_order_relaxed); }
    bool isHardLinked() const noexcept { return linkHard.load(std::memory_order_relaxed); }
    bool isCompLinked() const noexcept { return linkComp.load(std::memory_order_relaxed); }
    uint64_t getStateRestoreCount() const noexcept { return stateRestoreCount.load(std::memory_order_relaxed); }

    // Presets (0..5 original + 6..11 extended).
    static void applyPreset(juce::AudioProcessorValueTreeState& apvts, int presetIndex);
    static int getNumPresets() noexcept { return 12; }
    static juce::String getPresetName(int presetIndex);

    // Parameter IDs (spec 5.3, 17 items, plus bypass like SD-Maxi)
    static const juce::String paramCharacter;
    static const juce::String paramMacro;
    static const juce::String paramInputDrive;
    static const juce::String paramSubProtect;
    static const juce::String paramSubBypass;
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

private:
    juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    juce::AudioProcessorValueTreeState apvts;
    sdblast::BlastEngine engine;

    // Oversamplers are constructed once (factor fixed at construction) and
    // selected at run time, so switching the factor never allocates.
    juce::dsp::Oversampling<float> oversampling2x;
    juce::dsp::Oversampling<float> oversampling4x;
    std::array<std::vector<float>, 2> dryDelayBuffer;
    int dryDelayWritePos = 0;
    int preparedBlockSize = 512;
    int currentFactor = 1; // 1, 2 or 4

    std::atomic<bool> linkWarm { false };
    std::atomic<bool> linkHard { false };
    std::atomic<bool> linkComp { false };
    std::atomic<float> effectiveWarm { 15.0f };
    std::atomic<float> effectiveHard { 0.0f };
    std::atomic<float> effectiveComp { 25.0f };

    std::atomic<int> savedThemeId { 0 };
    std::atomic<int> savedPresetIndex { 0 };
    std::atomic<uint64_t> stateRestoreCount { 0 };
    std::atomic<float> inPeakDb { -100.0f };
    std::atomic<float> outPeakDb { -100.0f };
    std::atomic<float> heldInPeakDb { -100.0f };
    std::atomic<float> heldOutPeakDb { -100.0f };
    std::atomic<float> grDb { 0.0f };
    std::atomic<float> autoGainDb { 0.0f };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SDBlastAudioProcessor)
};
