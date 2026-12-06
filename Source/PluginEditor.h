#pragma once

#include "PluginProcessor.h"
#include "ui/RetroLookAndFeel.h"
#include "ui/BlastVisualizer.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <atomic>
#include <functional>

// SD-Verb と同じパレットを使うテーマ色。メソッド名も SD-Verb / SD-Duck と同じ。
struct ThemeColors
{
    sdblast::ThemeId themeId = sdblast::ThemeId::LightOrange;
    sdblast::ColorPalette palette = sdblast::getPalette(themeId);

    void setThemeId(sdblast::ThemeId id)
    {
        themeId = id;
        palette = sdblast::getPalette(id);
    }

    bool isLight() const noexcept { return (static_cast<int>(themeId) & 1) == 0; }
    bool isCyan() const noexcept  { return (static_cast<int>(themeId) & 2) != 0; }

    juce::Colour bgMain() const       { return palette.baseBg; }
    juce::Colour bgPanel() const      { return palette.baseBg; }
    juce::Colour bgCanvas() const     { return palette.baseBg; }
    juce::Colour bgControl() const    { return palette.baseBg; }
    juce::Colour bgHover() const      { return palette.subDecor; }
    juce::Colour borderDark() const   { return palette.textMain; }
    juce::Colour borderLight() const  { return palette.subDecor; }
    juce::Colour borderFocus() const  { return palette.mainAccent; }
    juce::Colour gridLine() const     { return palette.subDecor; }
    juce::Colour textPrimary() const  { return palette.textMain; }
    juce::Colour textSecondary() const{ return palette.textMain; }
    juce::Colour textDisabled() const { return palette.textDisabled; }
    juce::Colour gridLabel() const    { return palette.textMain; }
    juce::Colour accent() const       { return palette.mainAccent; }
    juce::Colour barFill() const      { return palette.mainAccent; }
    juce::Colour wavePost() const     { return palette.textMain; }
    juce::Colour wavePostFill() const { return palette.postFill; }
    juce::Colour grLow() const        { return palette.mainAccent; }
    juce::Colour grMid() const        { return palette.grMid; }
    juce::Colour grHigh() const       { return palette.grHigh; }
    juce::Colour statusWarn() const   { return isLight() ? juce::Colour(0xFFC03222) : juce::Colour(0xFFC94A38); }
};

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
        juce::Slider::mouseDown(e);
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

    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
    {
        if (onEditStart) onEditStart();
        juce::Slider::mouseWheelMove(e, wheel);
    }

    void mouseUp(const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
            return;

        juce::Slider::mouseUp(e);
    }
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
    void applyTheme();
    void randomizeCrush();
    void syncLinkedKnobsToMacro();
    void setupKnob(LabeledKnob& knob, const juce::String& paramId, const juce::String& name,
                   std::function<juce::String(double)> textFormatter = nullptr,
                   std::function<double(const juce::String&)> textParser = nullptr);
    void rebuildSidebarDecorPath();

    SDBlastAudioProcessor& audioProcessor;
    ThemeColors currentTheme;
    sdblast::RetroLookAndFeel lookAndFeel;
    sdblast::BlastVisualizer visualizer;

    // Top strip (over the visualizer, right side): preset / A / B / RND / BYPASS
    juce::ComboBox comboPreset;
    juce::TextButton btnA { "A" };
    juce::TextButton btnB { "B" };
    juce::TextButton btnRandomize { "RND" };
    juce::TextButton btnBypass { "BYPASS" };

    // Sidebar theme buttons (bottom of the sidebar)
    juce::TextButton btnThemeToggle { "LIGHT" };
    juce::TextButton btnColorTheme { "ORG" };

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

    // Cached Y2K honeycomb clusters & geometric vector decor (SD-Verb).
    juce::Path sidebarDecorStrokePath;
    juce::Path sidebarDecorFillPath;
    juce::Path sidebarDecorSubFillPath;

    // Set at the end of the constructor; resized() returns early until then.
    bool uiReady = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SDBlastAudioProcessorEditor)
};
