#pragma once

#include "PluginProcessor.h"
#include "ui/RetroLookAndFeel.h"
#include "ui/BlastVisualizer.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <atomic>
#include <functional>

// Fixed Light / Orange palette (SD-EQ). There is no theme switch.
namespace sdblast
{

// Rotary knob (SD-Verb's RetroSlider) with an edit-start hook.
// The editor uses onEditStart to tell the processor about Macro link /
// unlink (spec 5.2): dragging Macro re-links, dragging an individual
// Warm / Hard / Comp knob unlinks that one. Double-click resets to
// the parameter default (handled by Slider); Alt+Click / Shift+
// Double-click opens the text box; right-click is left for the host
// context menu (mouseDown returns early on popup clicks).
class RetroSlider : public juce::Slider
{
public:
    std::function<void()> onEditStart;

    void mouseDown(const juce::MouseEvent& e) override
    {
        if (e.mods.isAltDown())
        {
            if (onEditStart) onEditStart();
            showTextBox();
            return;
        }
        if (e.mods.isPopupMenu())
            return;

        if (onEditStart) onEditStart();
        setVelocityModeParameters(e.mods.isShiftDown() ? 0.15 : 1.0, 1, 0.0);
        fineDrag = e.mods.isShiftDown();
        juce::Slider::mouseDown(e);
    }

    // Shift + drag is a fine adjustment: JUCE has no Shift fine mode for
    // rotary sliders, so the velocity sensitivity is lowered while Shift
    // is held and restored when it is released or the drag ends.
    void mouseDrag(const juce::MouseEvent& e) override
    {
        const bool fine = e.mods.isShiftDown();
        if (fine != fineDrag)
        {
            fineDrag = fine;
            setVelocityModeParameters(fine ? 0.15 : 1.0, 1, 0.0);
        }
        juce::Slider::mouseDrag(e);
    }

    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
    {
        if (onEditStart) onEditStart();
        if (e.mods.isShiftDown())
        {
            juce::MouseWheelDetails fineWheel = wheel;
            fineWheel.deltaX *= 0.2f;
            fineWheel.deltaY *= 0.2f;
            juce::Slider::mouseWheelMove(e, fineWheel);
            return;
        }
        juce::Slider::mouseWheelMove(e, wheel);
    }

    void mouseDoubleClick(const juce::MouseEvent& e) override
    {
        if (e.mods.isShiftDown())
        {
            if (onEditStart) onEditStart();
            showTextBox();
            return;
        }
        if (onEditStart) onEditStart();
        juce::Slider::mouseDoubleClick(e);
    }

    void mouseUp(const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
            return;

        setVelocityModeParameters(1.0, 1, 0.0);
        fineDrag = false;
        juce::Slider::mouseUp(e);
    }

private:
    bool fineDrag = false;
};

} // namespace sdblast

class SDBlastAudioProcessorEditor : public juce::AudioProcessorEditor,
                                    private juce::Timer
{
public:
    explicit SDBlastAudioProcessorEditor(SDBlastAudioProcessor&);
    ~SDBlastAudioProcessorEditor() override;

    void paint(juce::Graphics&) override;
    void resized() override;

private:
    struct LabeledKnob
    {
        sdblast::RetroSlider slider;
        juce::Label label;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
    };

    void timerCallback() override;
    void applyColours();
    void randomizeCrush();
    void syncLinkedKnobsToMacro();
    void setupKnob(LabeledKnob& knob, const juce::String& paramId, const juce::String& name,
                   std::function<juce::String(double)> textFormatter = nullptr,
                   std::function<double(const juce::String&)> textParser = nullptr);
    void rebuildSidebarDecorPath();

    SDBlastAudioProcessor& audioProcessor;
    sdblast::RetroLookAndFeel lookAndFeel;
    sdblast::BlastVisualizer visualizer;

    // Top strip (over the visualizer, right side): preset / A / B / RND / BYPASS
    juce::ComboBox comboPreset;
    juce::TextButton btnA { "A" };
    juce::TextButton btnB { "B" };
    juce::TextButton btnRandomize { "RND" };
    juce::TextButton btnBypass { "BYPASS" };

    // Option row (Character / OS / Ceil / SUB / MONO / THICK / AG)
    juce::ComboBox comboCharacter;
    juce::ComboBox comboOversampling;
    juce::ComboBox comboSafety;
    juce::TextButton btnSubProtect { "SUB" };
    juce::TextButton btnLowMono { "MONO" };
    juce::TextButton btnThick { "THICK" };
    juce::TextButton btnAutoGain { "AG" };

    // Knobs, in three sections:
    // 1. CRUSH: Warm / Hard / LPF Cutoff / LPF Res
    // 2. DYNAMICS: Comp Amount / Mix / Output (+ GR readout cell)
    // 3. SUB & TONE: Sub Bypass / Input Drive / Macro (+ effective readout cell)
    LabeledKnob knobWarm, knobHard, knobLpfCutoff, knobLpfRes;
    LabeledKnob knobComp, knobMix, knobOutput;
    LabeledKnob knobSubBypass, knobInput, knobMacro;
    juce::Label lblGr;
    juce::Label lblEffective;

    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> attachCharacter;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> attachOversampling;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> attachSafety;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attachSubProtect;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attachLowMono;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attachThick;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attachAutoGain;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attachBypass;

    // A/B snapshots (ValueTree states taken at editor open).
    juce::ValueTree stateA;
    juce::ValueTree stateB;

    // Macro / Character values last seen by the timer. A change seen
    // here (e.g. host automation) re-links the Macro (spec 5.2).
    float lastMacroSeen = 30.0f;
    float lastCharacterSeen = 0.0f;
    uint64_t lastStateRestoreSeen = 0;

    // Sidebar readout cache (updated by the timer, drawn by paint()).
    float lastMacroVal = 30.0f;
    int lastCharacterIdx = 0;
    float lastWarmEff = 15.0f;
    float lastHardEff = 0.0f;
    float lastCompEff = 25.0f;
    bool lastBypassed = false;
    int lastLinkMask = -1;
    int lastGrTenths = -9999;
    int lastOutTenths = -9999;
    int lastAgTenths = -9999;
    int lastEffLinkMask = -1;

    // Cached sidebar decoration, split by fill colour and stroke
    // width so the line hierarchy (main 2.0 px / mid 1.5 px / aux
    // 1.0 px) is kept. Rebuilt in resized() only.
    juce::Path decorDarkFillPath;   // headerBandBg (rosette cells)
    juce::Path decorLightFillPath;  // textInverted
    juce::Path decorSubFillPath;    // subDecor
    juce::Path decorMainStrokePath; // textInverted, 2.0 px
    juce::Path decorMidStrokePath;  // textInverted, 1.5 px
    juce::Path decorAuxStrokePath;  // textInverted, 1.0 px

    // Set at the end of the constructor; resized() returns early until then.
    bool uiReady = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SDBlastAudioProcessorEditor)
};
