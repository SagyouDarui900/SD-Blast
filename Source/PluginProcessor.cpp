#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <cmath>

const juce::String SDBlastAudioProcessor::paramCharacter     = "character";
const juce::String SDBlastAudioProcessor::paramMacro         = "macro";
const juce::String SDBlastAudioProcessor::paramInputDrive    = "input_drive";
const juce::String SDBlastAudioProcessor::paramSubProtect    = "sub_protect";
const juce::String SDBlastAudioProcessor::paramSubBypass     = "sub_bypass";
const juce::String SDBlastAudioProcessor::paramLowMono       = "low_mono";
const juce::String SDBlastAudioProcessor::paramWarmDrive     = "warm_drive";
const juce::String SDBlastAudioProcessor::paramHardDrive     = "hard_drive";
const juce::String SDBlastAudioProcessor::paramLpfCutoff     = "lpf_cutoff";
const juce::String SDBlastAudioProcessor::paramLpfRes        = "lpf_res";
const juce::String SDBlastAudioProcessor::paramCompAmount    = "comp_amount";
const juce::String SDBlastAudioProcessor::paramThick         = "thick";
const juce::String SDBlastAudioProcessor::paramOversampling  = "oversampling";
const juce::String SDBlastAudioProcessor::paramAutoGain      = "auto_gain";
const juce::String SDBlastAudioProcessor::paramSafetyCeiling = "safety_ceiling";
const juce::String SDBlastAudioProcessor::paramMix           = "mix";
const juce::String SDBlastAudioProcessor::paramOutput        = "output";
const juce::String SDBlastAudioProcessor::paramBypass        = "bypass";

namespace
{
void setPlain(juce::AudioProcessorValueTreeState& apvts, const juce::String& id, float plain)
{
    if (auto* p = apvts.getParameter(id))
    {
        // Change gesture around the host notification so a preset
        // apply records as automation / Undo events. Note: this
        // still produces one gesture per parameter (14 per preset
        // apply), so the host may record them as separate Undo
        // steps; grouping a preset apply into a single Undo unit
        // is not done here.
        p->beginChangeGesture();
        p->setValueNotifyingHost(p->convertTo0to1(plain));
        p->endChangeGesture();
    }
}

// -0.2 dB in linear gain, precomputed: std::pow(10, -0.2/20).
constexpr float kMinus02dBLin = 0.97723722f;

void updateAtomicMax(std::atomic<float>& target, float value) noexcept
{
    float prev = target.load(std::memory_order_relaxed);
    while (prev < value && !target.compare_exchange_weak(prev, value, std::memory_order_relaxed))
    {
    }
}
} // namespace

SDBlastAudioProcessor::SDBlastAudioProcessor()
    : AudioProcessor(BusesProperties()
        .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
        .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts(*this, nullptr, "Parameters", createParameterLayout()),
      oversampling2x(2, 1, juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true, true),
      oversampling4x(2, 2, juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true, true)
{
    // Cache the raw parameter pointers for processBlock.
    pCharacter     = apvts.getRawParameterValue(paramCharacter);
    pMacro         = apvts.getRawParameterValue(paramMacro);
    pInputDrive    = apvts.getRawParameterValue(paramInputDrive);
    pSubProtect    = apvts.getRawParameterValue(paramSubProtect);
    pSubBypass     = apvts.getRawParameterValue(paramSubBypass);
    pLowMono       = apvts.getRawParameterValue(paramLowMono);
    pWarmDrive     = apvts.getRawParameterValue(paramWarmDrive);
    pHardDrive     = apvts.getRawParameterValue(paramHardDrive);
    pLpfCutoff     = apvts.getRawParameterValue(paramLpfCutoff);
    pLpfRes        = apvts.getRawParameterValue(paramLpfRes);
    pCompAmount    = apvts.getRawParameterValue(paramCompAmount);
    pThick         = apvts.getRawParameterValue(paramThick);
    pOversampling  = apvts.getRawParameterValue(paramOversampling);
    pAutoGain      = apvts.getRawParameterValue(paramAutoGain);
    pSafetyCeiling = apvts.getRawParameterValue(paramSafetyCeiling);
    pMix           = apvts.getRawParameterValue(paramMix);
    pOutput        = apvts.getRawParameterValue(paramOutput);
    pBypass        = apvts.getRawParameterValue(paramBypass);

    // Macro link watch (spec 5.2) in the processor, so host
    // automation behaves the same with the editor closed.
    // All tone parameters except bypass are watched: any of them
    // changing marks the state Custom (savedPresetIndex = -1).
    // Bypass is excluded: toggling it does not change the tone,
    // so it must not clear the preset name. The Macro link
    // decisions (noteMacroEdit / noteManualEdit) still only
    // consider macro / character / warm_drive / hard_drive /
    // comp_amount; the other parameters leave the link flags
    // untouched (noteManualEdit is a no-op for them).
    apvts.addParameterListener(paramMacro, this);
    apvts.addParameterListener(paramCharacter, this);
    apvts.addParameterListener(paramInputDrive, this);
    apvts.addParameterListener(paramSubProtect, this);
    apvts.addParameterListener(paramSubBypass, this);
    apvts.addParameterListener(paramLowMono, this);
    apvts.addParameterListener(paramWarmDrive, this);
    apvts.addParameterListener(paramHardDrive, this);
    apvts.addParameterListener(paramLpfCutoff, this);
    apvts.addParameterListener(paramLpfRes, this);
    apvts.addParameterListener(paramCompAmount, this);
    apvts.addParameterListener(paramThick, this);
    apvts.addParameterListener(paramOversampling, this);
    apvts.addParameterListener(paramAutoGain, this);
    apvts.addParameterListener(paramSafetyCeiling, this);
    apvts.addParameterListener(paramMix, this);
    apvts.addParameterListener(paramOutput, this);
}

SDBlastAudioProcessor::~SDBlastAudioProcessor()
{
    cancelPendingUpdate();
    apvts.removeParameterListener(paramMacro, this);
    apvts.removeParameterListener(paramCharacter, this);
    apvts.removeParameterListener(paramInputDrive, this);
    apvts.removeParameterListener(paramSubProtect, this);
    apvts.removeParameterListener(paramSubBypass, this);
    apvts.removeParameterListener(paramLowMono, this);
    apvts.removeParameterListener(paramWarmDrive, this);
    apvts.removeParameterListener(paramHardDrive, this);
    apvts.removeParameterListener(paramLpfCutoff, this);
    apvts.removeParameterListener(paramLpfRes, this);
    apvts.removeParameterListener(paramCompAmount, this);
    apvts.removeParameterListener(paramThick, this);
    apvts.removeParameterListener(paramOversampling, this);
    apvts.removeParameterListener(paramAutoGain, this);
    apvts.removeParameterListener(paramSafetyCeiling, this);
    apvts.removeParameterListener(paramMix, this);
    apvts.removeParameterListener(paramOutput, this);
}

void SDBlastAudioProcessor::parameterChanged(const juce::String& parameterID, float)
{
    // May be called synchronously on the audio thread (host
    // automation): only atomic stores here, plus an AsyncUpdater
    // trigger (lock-free post). The linked-parameter host write
    // itself happens on the message thread in handleAsyncUpdate().
    if (suppressLinkWatch.load(std::memory_order_relaxed) > 0)
        return;
    if (parameterID == paramMacro || parameterID == paramCharacter)
    {
        noteMacroEdit();
        triggerAsyncUpdate();
    }
    else
    {
        noteManualEdit(parameterID);
    }
    setSavedPresetIndex(-1);
}

void SDBlastAudioProcessor::handleAsyncUpdate()
{
    syncLinkedParametersToMacro();
}

void SDBlastAudioProcessor::syncLinkedParametersToMacro()
{
    // Message thread only. Link flags and Macro / Character are
    // re-read here (not at trigger time): a preset apply or an
    // unlink between the trigger and this call is honoured.
    const int character = static_cast<int>(std::round(pCharacter->load(std::memory_order_relaxed)));
    const float macro = pMacro->load(std::memory_order_relaxed);
    const sdblast::MacroTargets targets = sdblast::macroTargets(character);
    const float macroFrac = macro * 0.01f;
    if (linkWarm.load(std::memory_order_relaxed))
        writeLinkedParameterValue(paramWarmDrive, targets.warm * macroFrac);
    if (linkHard.load(std::memory_order_relaxed))
        writeLinkedParameterValue(paramHardDrive, targets.hard * macroFrac);
    if (linkComp.load(std::memory_order_relaxed))
        writeLinkedParameterValue(paramCompAmount, targets.comp * macroFrac);
}

void SDBlastAudioProcessor::applyPresetByIndex(int presetIndex)
{
    if (presetIndex < 0 || presetIndex >= getNumPresets())
        return;
    ignoreNextProgramZeroAfterRestore = false;
    suppressLinkWatch.fetch_add(1, std::memory_order_relaxed);
    applyPreset(apvts, presetIndex);
    suppressLinkWatch.fetch_sub(1, std::memory_order_relaxed);
    notePresetApplied();
    // applyPresetByIndex owns the preset index (the editor combo
    // and setCurrentProgram() used to set it separately and could
    // forget to); setStateInformation() never calls this, so
    // there is no interference with state restore.
    setSavedPresetIndex(presetIndex);
    updateHostDisplay();
}

int SDBlastAudioProcessor::getNumPrograms()
{
    return getNumPresets();
}

int SDBlastAudioProcessor::getCurrentProgram()
{
    const int idx = savedPresetIndex.load(std::memory_order_relaxed);
    // Custom (-1) has no program number; 0 is reported so the
    // host has a valid index. setCurrentProgram() guards the
    // restore echo that would otherwise re-apply Default here.
    return (idx >= 0 && idx < getNumPresets()) ? idx : 0;
}

void SDBlastAudioProcessor::setCurrentProgram(int index)
{
    if (index < 0 || index >= getNumPresets())
        return;
    if (ignoreNextProgramZeroAfterRestore)
    {
        ignoreNextProgramZeroAfterRestore = false;
        if (index == 0)
            return; // host echoing getCurrentProgram() after a Custom restore
    }
    if (index == savedPresetIndex.load(std::memory_order_relaxed))
        return; // already on this preset; avoid a redundant re-apply
    applyPresetByIndex(index);
}

const juce::String SDBlastAudioProcessor::getProgramName(int index)
{
    return getPresetName(index);
}

void SDBlastAudioProcessor::writeLinkedParameterValue(const juce::String& paramId, float plainValue)
{
    if (auto* param = apvts.getParameter(paramId))
    {
        suppressLinkWatch.fetch_add(1, std::memory_order_relaxed);
        param->beginChangeGesture();
        param->setValueNotifyingHost(param->convertTo0to1(plainValue));
        param->endChangeGesture();
        suppressLinkWatch.fetch_sub(1, std::memory_order_relaxed);
    }
}

void SDBlastAudioProcessor::storeAbSlot(int slot)
{
    auto state = apvts.copyState();
    state.setProperty("linkWarm", isWarmLinked(), nullptr);
    state.setProperty("linkHard", isHardLinked(), nullptr);
    state.setProperty("linkComp", isCompLinked(), nullptr);
    if (slot == 0)
        abSlotA = state;
    else
        abSlotB = state;
    abActiveSlot = juce::jlimit(0, 1, slot);
}

bool SDBlastAudioProcessor::hasAbSlot(int slot) const noexcept
{
    const auto& tree = (slot == 0) ? abSlotA : abSlotB;
    return tree.isValid() && tree.hasType(apvts.state.getType());
}

void SDBlastAudioProcessor::recallAbSlot(int slot)
{
    const int s = juce::jlimit(0, 1, slot);
    if (!hasAbSlot(s))
    {
        // First click on a never-stored slot: seed it with the
        // current state and switch to it (SD-Verb behaviour). The
        // first A/B switch is a no-op sound-wise; edits afterwards
        // belong to the newly selected slot.
        storeAbSlot(s);
        return;
    }
    const auto& tree = (s == 0) ? abSlotA : abSlotB;
    const bool linkW = static_cast<bool>(tree.getProperty("linkWarm", false));
    const bool linkH = static_cast<bool>(tree.getProperty("linkHard", false));
    const bool linkC = static_cast<bool>(tree.getProperty("linkComp", false));
    suppressLinkWatch.fetch_add(1, std::memory_order_relaxed);
    apvts.replaceState(tree);
    suppressLinkWatch.fetch_sub(1, std::memory_order_relaxed);
    linkWarm.store(linkW, std::memory_order_relaxed);
    linkHard.store(linkH, std::memory_order_relaxed);
    linkComp.store(linkC, std::memory_order_relaxed);
    abActiveSlot = s;
}

juce::AudioProcessorValueTreeState::ParameterLayout SDBlastAudioProcessor::createParameterLayout()
{
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID(paramCharacter, 1), "Character",
        juce::StringArray { "Warm", "Punch", "Bright", "Hard" }, 0));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID(paramMacro, 1), "Macro",
        juce::NormalisableRange<float>(0.0f, 100.0f, 0.1f), 30.0f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID(paramInputDrive, 1), "Input Drive",
        juce::NormalisableRange<float>(-24.0f, 24.0f, 0.1f), 0.0f));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID(paramSubProtect, 1), "Sub Protect", true));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID(paramSubBypass, 1), "Sub Bypass",
        juce::NormalisableRange<float>(40.0f, 200.0f, 1.0f), 90.0f));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID(paramLowMono, 1), "Low Mono", false));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID(paramWarmDrive, 1), "Warm Drive",
        juce::NormalisableRange<float>(0.0f, 100.0f, 0.1f), 25.0f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID(paramHardDrive, 1), "Hard Drive",
        juce::NormalisableRange<float>(0.0f, 100.0f, 0.1f), 0.0f));

    juce::NormalisableRange<float> cutoffRange(20.0f, 20000.0f, 1.0f);
    cutoffRange.setSkewForCentre(1000.0f);
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID(paramLpfCutoff, 1), "LPF Cutoff", cutoffRange, 20000.0f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID(paramLpfRes, 1), "LPF Res",
        juce::NormalisableRange<float>(0.0f, 100.0f, 0.5f), 0.0f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID(paramCompAmount, 1), "Comp Amount",
        juce::NormalisableRange<float>(0.0f, 100.0f, 0.1f), 25.0f));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID(paramThick, 1), "Thick", false));

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID(paramOversampling, 1), "Oversampling",
        juce::StringArray { "1x", "2x", "4x" }, 1)); // default 2x

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID(paramAutoGain, 1), "Auto-Gain", true));

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID(paramSafetyCeiling, 1), "Safety Ceiling",
        juce::StringArray { "Off", "-0.2 dB" }, 1));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID(paramMix, 1), "Mix",
        juce::NormalisableRange<float>(0.0f, 100.0f, 0.5f), 100.0f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID(paramOutput, 1), "Output",
        juce::NormalisableRange<float>(-24.0f, 12.0f, 0.1f), 0.0f));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID(paramBypass, 1), "Bypass", false));

    return { params.begin(), params.end() };
}

juce::String SDBlastAudioProcessor::getPresetName(int presetIndex)
{
    switch (presetIndex)
    {
        case 0:  return "Default";
        case 1:  return "Warm Glue";
        case 2:  return "Drum Punch";
        case 3:  return "Bass Hard";
        case 4:  return "Pluck Bright";
        case 5:  return "Gabber Kick";
        case 6:  return "Drum Smash";
        case 7:  return "Snare Snap";
        case 8:  return "808 Sub Safe";
        case 9:  return "Acid Reso";
        case 10: return "Vocal Grit";
        case 11: return "Lo-Fi Crush";
        default: return {}; // out of range: no name (was "Default")
    }
}

void SDBlastAudioProcessor::applyPreset(juce::AudioProcessorValueTreeState& apvts, int presetIndex)
{
    auto setAll = [&](int character, float macro, float warm, float hard, float comp,
                      float lpfCutoff, float subBypass, float mix,
                      bool subProtect = true, bool lowMono = false, float lpfRes = 0.0f,
                      bool thick = false, bool autoGain = true, float inputDriveDb = 0.0f)
    {
        setPlain(apvts, paramCharacter, static_cast<float>(character));
        setPlain(apvts, paramMacro, macro);
        setPlain(apvts, paramWarmDrive, warm);
        setPlain(apvts, paramHardDrive, hard);
        setPlain(apvts, paramCompAmount, comp);
        setPlain(apvts, paramLpfCutoff, lpfCutoff);
        setPlain(apvts, paramSubBypass, subBypass);
        setPlain(apvts, paramMix, mix);
        setPlain(apvts, paramInputDrive, inputDriveDb);
        setPlain(apvts, paramSubProtect, subProtect ? 1.0f : 0.0f);
        setPlain(apvts, paramLowMono, lowMono ? 1.0f : 0.0f);
        setPlain(apvts, paramLpfRes, lpfRes);
        setPlain(apvts, paramThick, thick ? 1.0f : 0.0f);
        // Oversampling / safety ceiling / output / bypass are the
        // user's current setup, not part of a preset: a preset
        // switch must not reset OS 1x/4x to 2x, clear an output
        // trim, re-enable the ceiling, or un-bypass the plugin.
        // (autoGain above still follows the preset argument:
        // Gabber Kick / Drum Smash off, the rest on.)
        setPlain(apvts, paramAutoGain, autoGain ? 1.0f : 0.0f);
    };
    switch (presetIndex)
    {
        case 1:  setAll(0, 35.0f, 25.0f,  0.0f, 30.0f, 20000.0f,  90.0f, 100.0f); break; // Warm Glue
        case 2:  setAll(1, 40.0f, 20.0f, 10.0f, 40.0f, 18000.0f,  90.0f, 100.0f); break; // Drum Punch
        case 3:  setAll(3, 35.0f, 20.0f, 30.0f, 35.0f, 12000.0f,  90.0f,  80.0f); break; // Bass Hard
        case 4:  setAll(2, 30.0f, 10.0f, 15.0f, 25.0f, 20000.0f, 120.0f, 100.0f); break; // Pluck Bright
        case 5:  setAll(3, 90.0f, 85.0f, 95.0f, 75.0f,  9500.0f,  90.0f, 100.0f, false, false, 20.0f, true, false, 14.0f); break; // Gabber Kick
        case 6:  setAll(1, 65.0f, 25.0f, 20.0f, 75.0f, 16000.0f,  90.0f,  45.0f, true, false,  0.0f, true,  false); break; // Drum Smash
        case 7:  setAll(1, 50.0f, 15.0f, 25.0f, 55.0f, 18000.0f, 110.0f, 100.0f, true, false,  0.0f, false, true);  break; // Snare Snap
        case 8:  setAll(0, 45.0f, 45.0f, 10.0f, 30.0f, 10000.0f, 100.0f, 100.0f, true, true,   0.0f, false, true);  break; // 808 Sub Safe
        case 9:  setAll(3, 60.0f, 25.0f, 55.0f, 40.0f,  3200.0f,  90.0f, 100.0f, true, false, 55.0f, false, true);  break; // Acid Reso
        case 10: setAll(2, 35.0f, 20.0f, 10.0f, 35.0f, 20000.0f, 120.0f,  75.0f, true, false,  0.0f, false, true);  break; // Vocal Grit
        case 11: setAll(3, 55.0f, 30.0f, 50.0f, 50.0f,  4500.0f,  90.0f, 100.0f, false, false, 25.0f, true, true);  break; // Lo-Fi Crush
        case 0: // Default
        default: setAll(0, 30.0f, 25.0f,  0.0f, 25.0f, 20000.0f,  90.0f, 100.0f); break;
    }
}

void SDBlastAudioProcessor::noteManualEdit(const juce::String& paramId) noexcept
{
    if (paramId == paramWarmDrive) linkWarm.store(false, std::memory_order_relaxed);
    else if (paramId == paramHardDrive) linkHard.store(false, std::memory_order_relaxed);
    else if (paramId == paramCompAmount) linkComp.store(false, std::memory_order_relaxed);
}

void SDBlastAudioProcessor::noteMacroEdit() noexcept
{
    linkWarm.store(true, std::memory_order_relaxed);
    linkHard.store(true, std::memory_order_relaxed);
    linkComp.store(true, std::memory_order_relaxed);
}

void SDBlastAudioProcessor::notePresetApplied() noexcept
{
    linkWarm.store(false, std::memory_order_relaxed);
    linkHard.store(false, std::memory_order_relaxed);
    linkComp.store(false, std::memory_order_relaxed);
}

bool SDBlastAudioProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    if (layouts.getMainOutputChannelSet() != juce::AudioChannelSet::stereo())
        return false;
    if (layouts.getMainInputChannelSet() != juce::AudioChannelSet::stereo())
        return false;
    return true;
}

void SDBlastAudioProcessor::prepareToPlay(double sampleRate, int samplesPerBlock)
{
    const int safeBlockSize = std::max(samplesPerBlock, 1);
    preparedBlockSize = safeBlockSize;

    // Engine is prepared for the highest rate it will ever run at
    // (base rate x 4) so switching the oversampling factor never allocates.
    engine.prepare(sampleRate * 4.0, safeBlockSize * 4);
    engine.setSampleRate(sampleRate);
    currentFactor = 1;
    setLatencySamples(0);

    oversampling2x.initProcessing(static_cast<size_t>(safeBlockSize));
    oversampling2x.reset();
    oversampling4x.initProcessing(static_cast<size_t>(safeBlockSize));
    oversampling4x.reset();

    osMixSmoothed.reset(sampleRate, 0.010);
    osOutputGainSmoothed.reset(sampleRate, 0.010);
    osSmoothersPrimed = false;

    bypassMixSmoothed.reset(sampleRate, 0.010);
    bypassPrimed = false;
    bypassResetDone = false;
    bypassDryScratch.setSize(2, safeBlockSize);

    const size_t delayCap = static_cast<size_t>(safeBlockSize + 256);
    for (auto& chBuf : dryDelayBuffer)
        chBuf.assign(delayCap, 0.0f);
    dryDelayWritePos = 0;

    inPeakDb.store(-100.0f, std::memory_order_relaxed);
    outPeakDb.store(-100.0f, std::memory_order_relaxed);
    heldInPeakDb.store(-100.0f, std::memory_order_relaxed);
    heldOutPeakDb.store(-100.0f, std::memory_order_relaxed);
    grDb.store(0.0f, std::memory_order_relaxed);
    autoGainDb.store(0.0f, std::memory_order_relaxed);
}

void SDBlastAudioProcessor::releaseResources()
{
    engine.reset();
    for (auto& chBuf : dryDelayBuffer)
        std::fill(chBuf.begin(), chBuf.end(), 0.0f);
    dryDelayWritePos = 0;
}

juce::AudioProcessorParameter* SDBlastAudioProcessor::getBypassParameter() const
{
    return apvts.getParameter(paramBypass);
}

void SDBlastAudioProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    processCommon(buffer, midi, false);
}

void SDBlastAudioProcessor::processBlockBypassed(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    // Host bypass: run the same state machine as the internal
    // bypass parameter, so the dry ring keeps being written (the
    // Mix dry component is not stale on return), the output stays
    // latency-aligned with the reported PDC, and the 10 ms
    // crossfade applies in both directions.
    processCommon(buffer, midi, true);
}

void SDBlastAudioProcessor::outputLatencyAlignedDry(juce::AudioBuffer<float>& buffer, int numSamples)
{
    const int latency = getLatencySamples();
    const int bufLen = static_cast<int>(dryDelayBuffer[0].size());
    if (latency <= 0 || bufLen < latency + 1)
        return; // latency 0: the buffer already holds the dry input

    // Keep outputting latency-aligned dry audio while bypassed so
    // DAW PDC timing does not shift when toggling bypass at 2x/4x.
    const int maxChunk = std::max(1, std::min(preparedBlockSize, bufLen - latency - 1));
    for (int offset = 0; offset < numSamples; offset += maxChunk)
    {
        const int chunk = std::min(maxChunk, numSamples - offset);
        const int startWrite = dryDelayWritePos;
        for (int ch = 0; ch < 2; ++ch)
        {
            float* bufPtr = buffer.getWritePointer(ch) + offset;
            float* ring = dryDelayBuffer[static_cast<size_t>(ch)].data();
            int wp = startWrite;
            int rp = (startWrite - latency + bufLen) % bufLen;
            for (int i = 0; i < chunk; ++i)
            {
                const float inSample = bufPtr[i];
                ring[wp] = inSample;
                bufPtr[i] = ring[rp];
                if (++wp >= bufLen) wp = 0;
                if (++rp >= bufLen) rp = 0;
            }
        }
        dryDelayWritePos = (startWrite + chunk) % bufLen;
    }
}

void SDBlastAudioProcessor::processCommon(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&, bool forceBypass)
{
    juce::ScopedNoDenormals noDenormals;

    const int totalNumOutputChannels = getTotalNumOutputChannels();
    const int numSamples = buffer.getNumSamples();

    for (int i = 2; i < totalNumOutputChannels; ++i)
        buffer.clear(i, 0, numSamples);

    if (numSamples == 0 || buffer.getNumChannels() < 2)
        return;

    // Non-finite input guard + input peak (pre-processing) for
    // the meter, in a single pass: the guard zeroes a non-finite
    // sample before the peak reads it, so the order (and the
    // result) is unchanged from the former two-pass version. A
    // NaN would poison the envelope followers and never recover.
    float inPeak = 0.0f;
    for (int ch = 0; ch < 2; ++ch)
    {
        auto* data = buffer.getWritePointer(ch);
        for (int i = 0; i < numSamples; ++i)
        {
            float v = data[i];
            if (!std::isfinite(v))
            {
                v = 0.0f;
                data[i] = 0.0f;
            }
            inPeak = std::max(inPeak, std::abs(v));
        }
    }
    const float inDb = (inPeak > 1e-9f) ? 20.0f * std::log10(inPeak) : -100.0f;
    inPeakDb.store(inDb, std::memory_order_relaxed);
    updateAtomicMax(heldInPeakDb, inDb);

    // Bypass state machine (host bypass and the internal Bypass
    // parameter share it). bypassMixSmoothed ramps 1 (active) <->
    // 0 (bypassed) over 10 ms; the engine keeps running while the
    // ramp moves so the fade blends a live wet signal with the
    // latency-aligned dry signal. Only once the ramp has settled
    // at 0 is the engine reset -- once, preserving the Auto-Gain
    // correction, instead of every block (which restarted the
    // correction from 0 dB on un-bypass).
    const bool bypass = forceBypass || pBypass->load(std::memory_order_relaxed) > 0.5f;
    const float bypassTarget = bypass ? 0.0f : 1.0f;
    if (!bypassPrimed)
    {
        bypassMixSmoothed.setCurrentAndTargetValue(bypassTarget);
        bypassPrimed = true;
    }
    else
    {
        bypassMixSmoothed.setTargetValue(bypassTarget);
    }

    // Oversampling factor / latency handling runs even while
    // bypassed, so changing the factor during bypass updates the
    // reported latency and the dry-ring delay immediately instead
    // of leaving the bypass output misaligned until un-bypass.
    const int osChoice = static_cast<int>(pOversampling->load(std::memory_order_relaxed));
    const int factor = (osChoice == 2) ? 4 : (osChoice == 1) ? 2 : 1;
    if (factor != currentFactor)
    {
        currentFactor = factor;
        engine.setSampleRate(getSampleRate() * static_cast<double>(factor));
        const int latency = (factor == 1) ? 0
            : (factor == 2) ? static_cast<int>(std::lround(oversampling2x.getLatencyInSamples()))
                            : static_cast<int>(std::lround(oversampling4x.getLatencyInSamples()));
        setLatencySamples(latency);
        for (auto& chBuf : dryDelayBuffer)
            std::fill(chBuf.begin(), chBuf.end(), 0.0f);
        dryDelayWritePos = 0;
        // Clear the polyphase IIR state of both oversamplers and the
        // engine state: the engine now runs at a different rate, so
        // its filter / envelope state no longer matches, and stale
        // oversampler state would bleed into the first samples
        // after switching back to a previously used factor. The
        // Auto-Gain correction is preserved (it is rate-independent
        // in dB), and the parameter smoothers snap to the current
        // settings on the next block.
        oversampling2x.reset();
        oversampling4x.reset();
        engine.resetPreservingAutoGain();
        osSmoothersPrimed = false;
        bypassResetDone = false;
    }

    const bool bypassSettled = !bypassMixSmoothed.isSmoothing()
        && bypassMixSmoothed.getCurrentValue() == 0.0f;
    if (bypassSettled)
    {
        if (!bypassResetDone)
        {
            engine.resetPreservingAutoGain();
            oversampling2x.reset();
            oversampling4x.reset();
            osSmoothersPrimed = false;
            bypassResetDone = true;
        }
        outputLatencyAlignedDry(buffer, numSamples);
        outPeakDb.store(inDb, std::memory_order_relaxed);
        updateAtomicMax(heldOutPeakDb, inDb);
        grDb.store(0.0f, std::memory_order_relaxed);
        autoGainDb.store(engine.getAutoGainDb(), std::memory_order_relaxed);
        return;
    }
    bypassResetDone = false;
    const bool crossfading = bypassMixSmoothed.isSmoothing()
        || bypassMixSmoothed.getCurrentValue() < 1.0f;

    const int character = static_cast<int>(pCharacter->load(std::memory_order_relaxed));
    const float macro = pMacro->load(std::memory_order_relaxed);

    // Effective Warm / Hard / Comp: macro targets while linked,
    // the parameter values while unlinked (spec 5.2).
    const sdblast::MacroTargets targets = sdblast::macroTargets(character);
    const float macroFrac = macro * 0.01f;
    const float effWarm = linkWarm.load(std::memory_order_relaxed)
        ? targets.warm * macroFrac
        : pWarmDrive->load(std::memory_order_relaxed);
    const float effHard = linkHard.load(std::memory_order_relaxed)
        ? targets.hard * macroFrac
        : pHardDrive->load(std::memory_order_relaxed);
    const float effComp = linkComp.load(std::memory_order_relaxed)
        ? targets.comp * macroFrac
        : pCompAmount->load(std::memory_order_relaxed);
    effectiveWarm.store(effWarm, std::memory_order_relaxed);
    effectiveHard.store(effHard, std::memory_order_relaxed);
    effectiveComp.store(effComp, std::memory_order_relaxed);

    sdblast::BlastSettings settings;
    settings.character = character;
    settings.macro = macro;
    settings.inputDriveDb = pInputDrive->load(std::memory_order_relaxed);
    settings.subProtect = pSubProtect->load(std::memory_order_relaxed) > 0.5f;
    settings.subBypassHz = pSubBypass->load(std::memory_order_relaxed);
    settings.lowMono = pLowMono->load(std::memory_order_relaxed) > 0.5f;
    settings.warmDrive = effWarm;
    settings.hardDrive = effHard;
    settings.lpfCutoffHz = pLpfCutoff->load(std::memory_order_relaxed);
    settings.lpfRes = pLpfRes->load(std::memory_order_relaxed);
    settings.compAmount = effComp;
    settings.thick = pThick->load(std::memory_order_relaxed) > 0.5f;
    settings.oversampling = factor;
    settings.autoGain = pAutoGain->load(std::memory_order_relaxed) > 0.5f;
    settings.safetyCeiling = static_cast<int>(pSafetyCeiling->load(std::memory_order_relaxed));
    settings.mix = pMix->load(std::memory_order_relaxed);
    settings.outputDb = pOutput->load(std::memory_order_relaxed);
    settings.macroPreDrive = linkWarm.load(std::memory_order_relaxed)
                          || linkHard.load(std::memory_order_relaxed);

    if (factor == 1)
    {
        engine.setSettings(settings);
        for (int offset = 0; offset < numSamples; offset += preparedBlockSize)
        {
            const int chunk = std::min(preparedBlockSize, numSamples - offset);
            if (crossfading)
            {
                // Latency is 0 at 1x, so the bypass dry signal is
                // this chunk's input; save it before the engine
                // overwrites the buffer in place.
                for (int ch = 0; ch < 2; ++ch)
                    std::copy_n(buffer.getReadPointer(ch) + offset, chunk,
                                bypassDryScratch.getWritePointer(ch));
            }
            engine.process(buffer.getWritePointer(0) + offset,
                           buffer.getWritePointer(1) + offset, chunk);
            if (crossfading)
            {
                float* outL = buffer.getWritePointer(0) + offset;
                float* outR = buffer.getWritePointer(1) + offset;
                const float* dryL = bypassDryScratch.getReadPointer(0);
                const float* dryR = bypassDryScratch.getReadPointer(1);
                for (int i = 0; i < chunk; ++i)
                {
                    const float wetGain = bypassMixSmoothed.getNextValue();
                    const float dryGain = 1.0f - wetGain;
                    outL[i] = outL[i] * wetGain + dryL[i] * dryGain;
                    outR[i] = outR[i] * wetGain + dryR[i] * dryGain;
                }
            }
        }
    }
    else
    {
        // Save dry samples into the integer delay line and process
        // the wet signal inside the oversampler; Mix / Output are
        // applied here against the delayed dry signal so Mix 0% is
        // bit-exact with the latency-compensated dry input (spec 4,
        // 9.1). The engine still receives the real Mix / Output
        // values (applyMixAndOutput = false) so its smoothers track
        // them for a later switch back to 1x. Mix / Output here are
        // smoothed per sample (10 ms) against zipper noise.
        const float mixTarget = std::clamp(settings.mix * 0.01f, 0.0f, 1.0f);
        // Output gain (dB -> linear) is cached: std::pow runs
        // only when outputDb changed, not every block. (The 1x
        // path never computes it here; the engine smoother owns
        // the output gain there.)
        if (!outputGainCacheValid || settings.outputDb != outputGainCacheDb)
        {
            outputGainCacheDb = settings.outputDb;
            outputGainCacheLin = std::pow(10.0f, settings.outputDb / 20.0f);
            outputGainCacheValid = true;
        }
        const float outputGainTarget = outputGainCacheLin;
        if (!osSmoothersPrimed)
        {
            osMixSmoothed.setCurrentAndTargetValue(mixTarget);
            osOutputGainSmoothed.setCurrentAndTargetValue(outputGainTarget);
            osSmoothersPrimed = true;
        }
        else
        {
            osMixSmoothed.setTargetValue(mixTarget);
            osOutputGainSmoothed.setTargetValue(outputGainTarget);
        }
        settings.applyMixAndOutput = false;
        engine.setSettings(settings);

        const int bufLen = static_cast<int>(dryDelayBuffer[0].size());
        const int latency = std::clamp(getLatencySamples(), 0, std::max(0, bufLen - 1));
        const int maxChunk = std::max(1, std::min(preparedBlockSize, bufLen - latency - 1));
        auto& os = (factor == 2) ? oversampling2x : oversampling4x;
        juce::dsp::AudioBlock<float> fullBlock = juce::dsp::AudioBlock<float>(buffer).getSubsetChannelBlock(0, 2);

        for (int offset = 0; offset < numSamples; offset += maxChunk)
        {
            const int chunk = std::min(maxChunk, numSamples - offset);
            const int startWrite = dryDelayWritePos;

            for (int ch = 0; ch < 2; ++ch)
            {
                const float* src = buffer.getReadPointer(ch) + offset;
                float* dst = dryDelayBuffer[static_cast<size_t>(ch)].data();
                int wp = startWrite;
                for (int i = 0; i < chunk; ++i)
                {
                    dst[wp] = src[i];
                    if (++wp >= bufLen) wp = 0;
                }
            }
            dryDelayWritePos = (startWrite + chunk) % bufLen;

            auto chunkBlock = fullBlock.getSubBlock(static_cast<size_t>(offset), static_cast<size_t>(chunk));
            auto upBlock = os.processSamplesUp(chunkBlock);
            engine.process(upBlock.getChannelPointer(0), upBlock.getChannelPointer(1),
                           static_cast<int>(upBlock.getNumSamples()));
            os.processSamplesDown(chunkBlock);

            // Final safety clamp on the wet signal before mixing and output trim.
            if (settings.safetyCeiling == 1)
            {
                for (int ch = 0; ch < 2; ++ch)
                {
                    auto* data = buffer.getWritePointer(ch) + offset;
                    for (int i = 0; i < chunk; ++i)
                        data[i] = std::clamp(data[i], -kMinus02dBLin, kMinus02dBLin);
                }
            }

            int rp = (startWrite - latency + bufLen) % bufLen;
            // Pointers hoisted out of the per-sample loop (the other
            // loops in this function already access samples directly;
            // getSample/setSample add bounds checks per call).
            float* outL = buffer.getWritePointer(0) + offset;
            float* outR = buffer.getWritePointer(1) + offset;
            const float* ringL = dryDelayBuffer[0].data();
            const float* ringR = dryDelayBuffer[1].data();
            for (int i = 0; i < chunk; ++i)
            {
                const float mixProportion = osMixSmoothed.getNextValue();
                const float dryProportion = 1.0f - mixProportion;
                const float outputGain = osOutputGainSmoothed.getNextValue();
                float wetL = (ringL[rp] * dryProportion + outL[i] * mixProportion) * outputGain;
                float wetR = (ringR[rp] * dryProportion + outR[i] * mixProportion) * outputGain;
                if (crossfading)
                {
                    // Bypass fade against the raw latency-aligned
                    // dry signal (no Mix / Output applied, matching
                    // the settled-bypass output).
                    const float wetGain = bypassMixSmoothed.getNextValue();
                    const float dryGain = 1.0f - wetGain;
                    wetL = wetL * wetGain + ringL[rp] * dryGain;
                    wetR = wetR * wetGain + ringR[rp] * dryGain;
                }
                outL[i] = wetL;
                outR[i] = wetR;
                if (++rp >= bufLen) rp = 0;
            }
        }
    }

    float outPeak = 0.0f;
    for (int ch = 0; ch < 2; ++ch)
    {
        const auto* data = buffer.getReadPointer(ch);
        for (int i = 0; i < numSamples; ++i)
            outPeak = std::max(outPeak, std::abs(data[i]));
    }
    const float outDb = (outPeak > 1e-9f) ? 20.0f * std::log10(outPeak) : -100.0f;
    outPeakDb.store(outDb, std::memory_order_relaxed);
    updateAtomicMax(heldOutPeakDb, outDb);
    grDb.store(engine.getGainReductionDb(), std::memory_order_relaxed);
    autoGainDb.store(engine.getAutoGainDb(), std::memory_order_relaxed);
}

juce::AudioProcessorEditor* SDBlastAudioProcessor::createEditor()
{
    return new SDBlastAudioProcessorEditor(*this);
}

void SDBlastAudioProcessor::getStateInformation(juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    state.setProperty("presetIndex", savedPresetIndex.load(std::memory_order_relaxed), nullptr);
    state.setProperty("linkWarm", isWarmLinked(), nullptr);
    state.setProperty("linkHard", isHardLinked(), nullptr);
    state.setProperty("linkComp", isCompLinked(), nullptr);
    std::unique_ptr<juce::XmlElement> xml(state.createXml());
    if (xml != nullptr)
        copyXmlToBinary(*xml, destData);
}

void SDBlastAudioProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xmlState(getXmlFromBinary(data, sizeInBytes));
    if (xmlState != nullptr && xmlState->hasTagName(apvts.state.getType()))
    {
        auto tree = juce::ValueTree::fromXml(*xmlState);
        // A themeId / isLightTheme property from an old state is ignored:
        // the palette is fixed Light / Orange.

        if (tree.hasProperty("presetIndex"))
            setSavedPresetIndex(static_cast<int>(tree.getProperty("presetIndex")));
        else
            setSavedPresetIndex(-1);

        // Custom restore: the host may call
        // setCurrentProgram(getCurrentProgram()) right after this
        // (getCurrentProgram() reports 0 for Custom). Guard the
        // first such call so it does not re-apply Default.
        ignoreNextProgramZeroAfterRestore =
            (savedPresetIndex.load(std::memory_order_relaxed) < 0);

        // Macro link state. States saved before the link state was
        // stored have no properties and load with the link OFF.
        const bool linkW = static_cast<bool>(tree.getProperty("linkWarm", false));
        const bool linkH = static_cast<bool>(tree.getProperty("linkHard", false));
        const bool linkC = static_cast<bool>(tree.getProperty("linkComp", false));

        suppressLinkWatch.fetch_add(1, std::memory_order_relaxed);
        apvts.replaceState(tree);
        suppressLinkWatch.fetch_sub(1, std::memory_order_relaxed);
        linkWarm.store(linkW, std::memory_order_relaxed);
        linkHard.store(linkH, std::memory_order_relaxed);
        linkComp.store(linkC, std::memory_order_relaxed);

        // A/B slots belong to the previous state: reset them (same
        // as SD-EQ / SD-Tune / SD-Duck).
        abSlotA = juce::ValueTree();
        abSlotB = juce::ValueTree();
        abActiveSlot = 0;

        stateRestoreCount.fetch_add(1, std::memory_order_relaxed);

        // Message thread only (setStateInformation is called by
        // the JUCE wrapper on the message thread): tell the host
        // to refresh its preset / parameter display. This alone
        // does not publish the preset list; the Program API
        // (1.1) does that.
        updateHostDisplay();
    }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new SDBlastAudioProcessor();
}
