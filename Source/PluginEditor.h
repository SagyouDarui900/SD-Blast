#pragma once

#include "PluginProcessor.h"
#include "ui/RetroLookAndFeel.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <atomic>
#include <functional>
#include <vector>

// SD-Duck と同じパレットを使うテーマ色。メソッド名も SD-Duck と同じ。
struct ThemeColors
{
    sdblast::ThemeId themeId = sdblast::ThemeId::DarkOrange;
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

// 水平バーゲージスライダー (SD-Duck と同じ操作: ドラッグ、ダブルクリックで
// 既定値、ホイール、右クリックで数値の直接入力)
class HorizontalBarSlider : public juce::Component,
                            private juce::AudioProcessorParameter::Listener
{
public:
    HorizontalBarSlider(juce::RangedAudioParameter* parameter,
                        const juce::String& labelText,
                        const juce::String& unitSuffix = "",
                        const sdblast::RetroLookAndFeel* lookAndFeel = nullptr);
    ~HorizontalBarSlider() override;

    void paint(juce::Graphics& g) override;
    void resized() override;

    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseDoubleClick(const juce::MouseEvent&) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;

    void setEnabledState(bool shouldBeEnabled);
    void setTheme(const ThemeColors& newTheme) { theme = newTheme; repaint(); }
    bool takeRepaintRequest() noexcept { return repaintRequested.exchange(false, std::memory_order_acq_rel); }

    // Called on the message thread when the user starts editing this
    // slider (drag, double-click, wheel). The editor uses it to tell
    // the processor about Macro link / unlink (spec 5.2).
    std::function<void()> onEditStart;

private:
    void parameterValueChanged(int parameterIndex, float newValue) override;
    void parameterGestureChanged(int, bool) override {}

    juce::String getFormattedValue() const;
    juce::FontOptions getHeavyFontOptions(float height) const;
    juce::FontOptions getNumericFontOptions(float height) const;

    juce::RangedAudioParameter* param = nullptr;
    juce::String label;
    juce::String suffix;
    bool isEnabled = true;
    bool isDragging = false;
    float dragStartValue = 0.0f;
    juce::Point<int> dragStartPos;

    ThemeColors theme;
    const sdblast::RetroLookAndFeel* lookAndFeel = nullptr;
    std::unique_ptr<juce::TextEditor> inlineEditor;
    std::atomic<bool> repaintRequested { false };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(HorizontalBarSlider)
};

// 入力/出力メーター + GR 表示 (スペクトラムなし)
class MeterComponent : public juce::Component
{
public:
    MeterComponent(SDBlastAudioProcessor& processor, const sdblast::RetroLookAndFeel& laf);
    ~MeterComponent() override = default;

    void paint(juce::Graphics& g) override;
    void setTheme(const ThemeColors& newTheme) { theme = newTheme; repaint(); }

private:
    SDBlastAudioProcessor& processor;
    const sdblast::RetroLookAndFeel* lookAndFeel = nullptr;
    ThemeColors theme;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MeterComponent)
};

class SDBlastAudioProcessorEditor : public juce::AudioProcessorEditor,
                                    private juce::Timer
{
public:
    explicit SDBlastAudioProcessorEditor(SDBlastAudioProcessor&);
    ~SDBlastAudioProcessorEditor() override;

    void paint(juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void applyTheme();
    void randomizeCrush();

    SDBlastAudioProcessor& audioProcessor;
    ThemeColors currentTheme;
    sdblast::RetroLookAndFeel lookAndFeel;

    // Header
    juce::Label lblTitle { "SD-Blast" };
    juce::ComboBox comboPreset;
    juce::TextButton btnA { "A" };
    juce::TextButton btnB { "B" };
    juce::TextButton btnRandomize { "RND" };
    juce::TextButton btnBypass { "BYPASS" };
    juce::TextButton btnThemeToggle { "DARK" };
    juce::TextButton btnColorTheme { "ORG" };

    MeterComponent meter;

    // Option row
    juce::ComboBox comboCharacter;
    juce::ComboBox comboOversampling;
    juce::ComboBox comboSafety;
    juce::TextButton btnSubProtect { "SUB" };
    juce::TextButton btnLowMono { "MONO" };
    juce::TextButton btnThick { "THICK" };
    juce::TextButton btnAutoGain { "AG" };

    // Bar sliders
    std::unique_ptr<HorizontalBarSlider> sliderMacro;
    std::unique_ptr<HorizontalBarSlider> sliderInput;
    std::unique_ptr<HorizontalBarSlider> sliderSubBypass;
    std::unique_ptr<HorizontalBarSlider> sliderWarm;
    std::unique_ptr<HorizontalBarSlider> sliderHard;
    std::unique_ptr<HorizontalBarSlider> sliderLpfCutoff;
    std::unique_ptr<HorizontalBarSlider> sliderLpfRes;
    std::unique_ptr<HorizontalBarSlider> sliderComp;
    std::unique_ptr<HorizontalBarSlider> sliderMix;
    std::unique_ptr<HorizontalBarSlider> sliderOutput;
    juce::Label lblGr;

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

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SDBlastAudioProcessorEditor)
};
