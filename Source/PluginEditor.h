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

// Rotary knob (SD-Tune / SD-Duck RetroSlider) with an edit-start hook.
// The editor uses onEditStart to tell the processor about Macro link /
// unlink (spec 5.2): dragging Macro re-links, dragging an individual
// Warm / Hard / Comp knob unlinks that one. Double-click resets to
// the parameter default (handled by Slider); Alt+Click / Shift+
// Double-click opens the text box; Ctrl+Click (Cmd+Click on macOS)
// also resets to the default; right-click is handled by the editor's
// mouseUp, which opens the host parameter context menu.
//
// Dragging uses accumulated normalised increments (SD-Tune pattern):
// each mouseDrag adds the per-event movement divided by
// pixelsPerFullSweep (240 normally, 1800 with Shift) to the value
// captured at drag start, so Shift fine adjustment works and
// pressing / releasing Shift mid-drag does not jump the value. The
// previous implementation only changed setVelocityModeParameters
// without enabling velocity mode, so Shift fine drag never worked.
class RetroSlider : public juce::Slider
{
public:
    std::function<void()> onEditStart;

    void mouseDown(const juce::MouseEvent& e) override
    {
        if (e.mods.isAltDown())
        {
            showTextBox();
            return;
        }
        if (e.mods.isPopupMenu())
            return;

        if (onEditStart) onEditStart();

        if ((e.mods.isCtrlDown() || e.mods.isCommandDown()) && isDoubleClickReturnEnabled())
        {
            startedDragging();
            setValue(getDoubleClickReturnValue(), juce::sendNotificationSync);
            stoppedDragging();
            wasCtrlReset = true;
            return;
        }

        wasCtrlReset = false;
        accumulatedNorm = valueToProportionOfLength(getValue());
        lastDragPos = e.position;
        juce::Slider::mouseDown(e);
    }

    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (!isEnabled() || wasCtrlReset || e.mods.isPopupMenu() || e.mods.isAltDown())
            return;

        // While Ctrl/Cmd is held mid-drag the value does not move,
        // but the reference position still tracks the mouse so
        // releasing the modifier does not jump the value.
        if (e.mods.isCtrlDown() || e.mods.isCommandDown())
        {
            lastDragPos = e.position;
            return;
        }

        const float dx = e.position.x - lastDragPos.x;
        const float dy = lastDragPos.y - e.position.y;
        lastDragPos = e.position;

        const double pixelsPerFullSweep = e.mods.isShiftDown() ? 1800.0 : 240.0;
        const double deltaNorm = static_cast<double>(dx + dy) / pixelsPerFullSweep;
        accumulatedNorm = juce::jlimit(0.0, 1.0, accumulatedNorm + deltaNorm);
        setValue(snapValue(proportionOfLengthToValue(accumulatedNorm), notDragging),
                 juce::sendNotificationSync);
    }

    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
    {
        if (wheel.deltaX != 0.0f || wheel.deltaY != 0.0f)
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
            showTextBox();
            return;
        }
        if (onEditStart) onEditStart();
        juce::Slider::mouseDoubleClick(e);
        accumulatedNorm = valueToProportionOfLength(getValue());
    }

    void mouseUp(const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
        {
            // Ensure JUCE closes any active drag/change gesture even if a
            // popup button is released during a left drag.
            juce::Slider::mouseUp(e);
            return;
        }

        if (wasCtrlReset)
        {
            wasCtrlReset = false;
            return;
        }

        juce::Slider::mouseUp(e);
    }

private:
    juce::Point<float> lastDragPos {};
    double accumulatedNorm = 0.0;
    bool wasCtrlReset = false;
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
    void mouseUp(const juce::MouseEvent& event) override;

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
    juce::TooltipWindow tooltipWindow { this, 500 };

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
    juce::ComboBox comboSubWarm;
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
    // Full readout-card cells (the labels sit in the lower part
    // of these, below the caption reserve; paint() draws the
    // card frame and caption from these rects).
    juce::Rectangle<int> grCardBounds;
    juce::Rectangle<int> effCardBounds;

    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> attachCharacter;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> attachOversampling;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> attachSafety;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> attachSubWarm;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attachSubProtect;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attachLowMono;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attachThick;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attachAutoGain;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attachBypass;

    // A/B active slot last shown (slots live in the processor).
    int lastAbSlot = -1;
    uint64_t lastStateRestoreSeen = 0;

    // Sidebar readout cache (updated by the timer, drawn by paint()).
    float lastMacroVal = 30.0f;
    int lastCharacterIdx = 0;
    float lastWarmEff = 25.0f;
    float lastHardEff = 0.0f;
    float lastCompEff = 25.0f;
    // "W25% H0% C25%" text for paint(), rebuilt by the timer
    // only when an effective value changes (not per paint()).
    juce::String cachedEffText { "W25% H0% C25%" };
    // Sidebar width in pixels, set by resized() (paint() derives
    // it locally); the timer repaints only this region.
    int sidebarW_ = 164;
    bool lastBypassed = false;
    int lastLinkMask = -1;
    int lastGrTenths = -9999;
    int lastOutTenths = -9999;
    int lastAgTenths = -9999;
    int lastEffLinkMask = -1;

    // Cached sidebar decoration, split by fill colour and stroke
    // width so the line hierarchy (kLineMain / kLineMid / kLineSub)
    // is kept. Rebuilt in resized() only. The honeycomb rosette
    // cells use their own fill / outline / inner-frame paths
    // (review D3): accent cells subDecor, the rest white, outline
    // and inner frame mainAccent. They are kept separate from
    // decorMidStrokePath, which now carries only the diode
    // symbols and circuit traces in white.
    juce::Path decorRosetteAccentFillPath; // subDecor (accent cells)
    juce::Path decorRosetteWhiteFillPath;  // textInverted (other cells)
    juce::Path decorRosetteOutlinePath;    // mainAccent, kLineMid
    juce::Path decorRosetteInnerPath;      // mainAccent, kLineSub
    juce::Path decorLightFillPath;  // textInverted
    juce::Path decorSubFillPath;    // subDecor
    juce::Path decorMainStrokePath; // textInverted, kLineMain
    juce::Path decorMidStrokePath;  // textInverted, kLineMid
    juce::Path decorAuxStrokePath;  // textInverted, kLineSub

    // Parameter pointers cached once in the constructor so the
    // 30 Hz timer does not repeat APVTS ID lookups every frame
    // (review B2). The APVTS owns the parameters for the whole
    // processor lifetime, so the pointers stay valid.
    juce::RangedAudioParameter* macroParam = nullptr;
    juce::RangedAudioParameter* characterParam = nullptr;
    std::atomic<float>* bypassRaw = nullptr;

    // Set at the end of the constructor; resized() returns early until then.
    bool uiReady = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SDBlastAudioProcessorEditor)
};
