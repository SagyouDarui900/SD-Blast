#include "PluginEditor.h"
#include <cmath>
#include <iomanip>
#include <sstream>

// ==============================================================================
// HorizontalBarSlider implementation (same behaviour as SD-Duck / SD-Maxi)
// ==============================================================================
HorizontalBarSlider::HorizontalBarSlider(juce::RangedAudioParameter* parameter,
                                         const juce::String& labelText,
                                         const juce::String& unitSuffix,
                                         const sdblast::RetroLookAndFeel* laf)
    : param(parameter), label(labelText), suffix(unitSuffix), lookAndFeel(laf)
{
    if (param != nullptr)
        param->addListener(this);
}

juce::FontOptions HorizontalBarSlider::getHeavyFontOptions(float height) const
{
    if (lookAndFeel != nullptr)
        return lookAndFeel->getHeavyFontOptions(height);
    return juce::FontOptions(height, juce::Font::bold);
}

juce::FontOptions HorizontalBarSlider::getNumericFontOptions(float height) const
{
    if (lookAndFeel != nullptr)
        return lookAndFeel->getNumericFontOptions(height);
    return juce::FontOptions(height, juce::Font::bold);
}

HorizontalBarSlider::~HorizontalBarSlider()
{
    if (param != nullptr)
        param->removeListener(this);
}

void HorizontalBarSlider::setEnabledState(bool shouldBeEnabled)
{
    if (isEnabled != shouldBeEnabled)
    {
        isEnabled = shouldBeEnabled;
        repaint();
    }
}

void HorizontalBarSlider::parameterValueChanged(int, float)
{
    // May run on the audio thread: only set an atomic flag; the editor's
    // timer (message thread) does the actual repaint.
    repaintRequested.store(true, std::memory_order_release);
}

juce::String HorizontalBarSlider::getFormattedValue() const
{
    if (param == nullptr)
        return {};

    const float val = param->convertFrom0to1(param->getValue());

    if (suffix == "dB")
    {
        std::ostringstream ss;
        ss << std::fixed << std::setprecision(1) << (val >= 0.0f ? "+" : "") << val << " dB";
        return juce::String(ss.str());
    }
    else if (suffix == "Hz")
    {
        std::ostringstream ss;
        if (val >= 1000.0f)
            ss << std::fixed << std::setprecision(1) << (val / 1000.0f) << " kHz";
        else
            ss << static_cast<int>(std::round(val)) << " Hz";
        return juce::String(ss.str());
    }
    else if (suffix == "%")
    {
        std::ostringstream ss;
        ss << std::fixed << std::setprecision(1) << val << " %";
        return juce::String(ss.str());
    }
    return param->getCurrentValueAsText() + " " + suffix;
}

void HorizontalBarSlider::paint(juce::Graphics& g)
{
    const auto bounds = getLocalBounds();

    g.setColour(theme.bgControl());
    g.fillRect(bounds);

    if (isEnabled && param != nullptr)
    {
        const float normVal = param->getValue();
        const int fillWidth = static_cast<int>(std::round(bounds.getWidth() * normVal));
        if (fillWidth > 0)
        {
            g.setColour(theme.barFill());
            g.fillRect(bounds.withWidth(fillWidth));
        }
    }

    if (isDragging)
    {
        g.setColour(theme.borderFocus());
        g.drawRect(bounds.toFloat(), 1.5f);
    }
    else
    {
        g.setColour(theme.borderDark());
        g.drawRect(bounds, 1);
    }

    const int pad = 8;
    auto textArea = bounds.reduced(pad, 0);

    g.setFont(getHeavyFontOptions(12.5f));
    g.setColour(isEnabled ? theme.textSecondary() : theme.textDisabled());
    g.drawText(label, textArea, juce::Justification::centredLeft, true);

    if (param != nullptr)
    {
        g.setFont(getNumericFontOptions(12.5f));
        g.setColour(isEnabled ? theme.textPrimary() : theme.textDisabled());
        g.drawText(getFormattedValue(), textArea, juce::Justification::centredRight, true);
    }
}

void HorizontalBarSlider::resized()
{
    if (inlineEditor != nullptr)
        inlineEditor->setBounds(getLocalBounds().reduced(2));
}

void HorizontalBarSlider::mouseDown(const juce::MouseEvent& e)
{
    if (!isEnabled || param == nullptr)
        return;

    if (e.mods.isRightButtonDown())
    {
        inlineEditor = std::make_unique<juce::TextEditor>();
        inlineEditor->setBounds(getLocalBounds().reduced(2));
        inlineEditor->setFont(getNumericFontOptions(12.0f));
        inlineEditor->setColour(juce::TextEditor::backgroundColourId, theme.bgCanvas());
        inlineEditor->setColour(juce::TextEditor::textColourId, theme.textPrimary());
        inlineEditor->setColour(juce::TextEditor::outlineColourId, theme.borderFocus());

        const float val = param->convertFrom0to1(param->getValue());
        inlineEditor->setText(juce::String(val, 2), false);
        inlineEditor->selectAll();

        juce::Component::SafePointer<HorizontalBarSlider> safeThis(this);
        auto safeDestroy = [safeThis]()
        {
            juce::MessageManager::callAsync([safeThis]()
            {
                if (safeThis != nullptr)
                {
                    safeThis->inlineEditor.reset();
                    safeThis->repaint();
                }
            });
        };

        inlineEditor->onReturnKey = [this, safeDestroy]()
        {
            if (inlineEditor != nullptr)
            {
                const auto text = inlineEditor->getText().trim();
                if (text.containsAnyOf("0123456789"))
                {
                    if (onEditStart) onEditStart();
                    const float parsed = text.getFloatValue();
                    param->beginChangeGesture();
                    param->setValueNotifyingHost(param->convertTo0to1(parsed));
                    param->endChangeGesture();
                }
            }
            safeDestroy();
        };

        inlineEditor->onEscapeKey = safeDestroy;
        inlineEditor->onFocusLost = safeDestroy;

        addAndMakeVisible(inlineEditor.get());
        inlineEditor->grabKeyboardFocus();
        return;
    }

    if (e.mods.isCtrlDown())
    {
        if (onEditStart) onEditStart();
        param->beginChangeGesture();
        param->setValueNotifyingHost(param->getDefaultValue());
        param->endChangeGesture();
        repaint();
        return;
    }

    if (onEditStart) onEditStart();
    isDragging = true;
    dragStartValue = param->getValue();
    dragStartPos = e.getPosition();
    param->beginChangeGesture();
    repaint();
}

void HorizontalBarSlider::mouseDrag(const juce::MouseEvent& e)
{
    if (!isDragging || param == nullptr)
        return;

    const int deltaX = e.getPosition().x - dragStartPos.x;
    const int deltaY = dragStartPos.y - e.getPosition().y;
    const int effectiveDelta = (std::abs(deltaX) >= std::abs(deltaY)) ? deltaX : deltaY;

    const float delta = static_cast<float>(effectiveDelta) / (e.mods.isShiftDown() ? 1500.0f : 200.0f);
    const float newVal = juce::jlimit(0.0f, 1.0f, dragStartValue + delta);

    param->setValueNotifyingHost(newVal);
    repaint();
}

void HorizontalBarSlider::mouseUp(const juce::MouseEvent&)
{
    if (isDragging && param != nullptr)
    {
        isDragging = false;
        param->endChangeGesture();
        repaint();
    }
}

void HorizontalBarSlider::mouseDoubleClick(const juce::MouseEvent&)
{
    if (!isEnabled || param == nullptr)
        return;

    if (onEditStart) onEditStart();
    param->beginChangeGesture();
    param->setValueNotifyingHost(param->getDefaultValue());
    param->endChangeGesture();
    repaint();
}

void HorizontalBarSlider::mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& wheel)
{
    if (!isEnabled || param == nullptr)
        return;

    if (onEditStart) onEditStart();
    const float step = (wheel.isReversed ? -1.0f : 1.0f) * (wheel.deltaY > 0 ? 0.02f : -0.02f);
    const float current = param->getValue();
    param->beginChangeGesture();
    param->setValueNotifyingHost(juce::jlimit(0.0f, 1.0f, current + step));
    param->endChangeGesture();
    repaint();
}

// ==============================================================================
// MeterComponent: IN / OUT vertical meters (-40 .. 0 dB) + GR readout
// ==============================================================================
MeterComponent::MeterComponent(SDBlastAudioProcessor& p, const sdblast::RetroLookAndFeel& laf)
    : processor(p), lookAndFeel(&laf)
{
}

void MeterComponent::paint(juce::Graphics& g)
{
    const auto bounds = getLocalBounds();
    g.setColour(theme.bgCanvas());
    g.fillRect(bounds);
    g.setColour(theme.borderDark());
    g.drawRect(bounds, 1);

    const float inDb = processor.getInPeakDb();
    const float outDb = processor.getOutPeakDb();
    const float grDb = processor.getGainReductionDb();

    // Two vertical meters on the left, effective values + GR text on the right.
    const int meterW = 22;
    const int gap = 6;
    const int top = bounds.getY() + 6;
    const int bot = bounds.getBottom() - 20;
    auto drawMeter = [&](int x, float db)
    {
        g.setColour(theme.bgControl());
        g.fillRect(x, top, meterW, bot - top);
        const float t = juce::jlimit(0.0f, 1.0f, (db + 40.0f) / 40.0f);
        const int h = static_cast<int>(t * (bot - top));
        g.setColour(db > -1.0f ? theme.grHigh() : theme.accent());
        g.fillRect(x, bot - h, meterW, h);
        g.setColour(theme.borderDark());
        g.drawRect(x, top, meterW, bot - top, 1);
    };
    const int inX = bounds.getX() + 8;
    const int outX = inX + meterW + gap;
    drawMeter(inX, inDb);
    drawMeter(outX, outDb);

    g.setFont(lookAndFeel != nullptr ? lookAndFeel->getNumericFontOptions(10.0f)
                                     : juce::FontOptions(10.0f));
    g.setColour(theme.gridLabel());
    g.drawText("IN", inX, bot + 2, meterW, 12, juce::Justification::centred, false);
    g.drawText("OUT", outX, bot + 2, meterW, 12, juce::Justification::centred, false);

    // Readouts: IN / OUT dB, effective Warm / Hard / Comp, GR.
    const int textX = outX + meterW + 14;
    const int textW = bounds.getRight() - textX - 6;
    std::ostringstream ss;
    ss << "IN " << std::fixed << std::setprecision(1) << inDb << " dB   OUT "
       << std::fixed << std::setprecision(1) << outDb << " dB";
    g.setFont(lookAndFeel != nullptr ? lookAndFeel->getNumericFontOptions(12.0f)
                                     : juce::FontOptions(12.0f));
    g.setColour(theme.textPrimary());
    g.drawText(juce::String(ss.str()), textX, top, textW, 16, juce::Justification::centredLeft, false);

    std::ostringstream ss2;
    ss2 << "Warm " << std::fixed << std::setprecision(1) << processor.getEffectiveWarm()
        << "%   Hard " << std::fixed << std::setprecision(1) << processor.getEffectiveHard()
        << "%   Comp " << std::fixed << std::setprecision(1) << processor.getEffectiveComp() << "%";
    g.setFont(lookAndFeel != nullptr ? lookAndFeel->getNumericFontOptions(12.0f)
                                     : juce::FontOptions(12.0f));
    g.setColour(theme.textPrimary());
    g.drawText(juce::String(ss2.str()), textX, top + 20, textW, 16, juce::Justification::centredLeft, false);

    std::ostringstream ss3;
    ss3 << "GR -" << std::fixed << std::setprecision(1) << grDb << " dB";
    g.setFont(lookAndFeel != nullptr ? lookAndFeel->getNumericFontOptions(12.0f)
                                     : juce::FontOptions(12.0f));
    g.setColour(grDb > 12.0f ? theme.grHigh() : (grDb > 6.0f ? theme.grMid() : theme.textPrimary()));
    g.drawText(juce::String(ss3.str()), textX, top + 40, textW, 16, juce::Justification::centredLeft, false);
}

// ==============================================================================
// Editor
// ==============================================================================
SDBlastAudioProcessorEditor::SDBlastAudioProcessorEditor(SDBlastAudioProcessor& p)
    : AudioProcessorEditor(p), audioProcessor(p), meter(p, lookAndFeel)
{
    setLookAndFeel(&lookAndFeel);

    currentTheme.setThemeId(static_cast<sdblast::ThemeId>(audioProcessor.getSavedThemeId()));

    lblTitle.setFont(lookAndFeel.getHeavyFontOptions(18.0f));
    addAndMakeVisible(lblTitle);

    for (int i = 0; i < SDBlastAudioProcessor::getNumPresets(); ++i)
        comboPreset.addItem(SDBlastAudioProcessor::getPresetName(i), i + 1);
    comboPreset.setSelectedId(1, juce::dontSendNotification);
    comboPreset.onChange = [this]()
    {
        const int idx = comboPreset.getSelectedId() - 1;
        if (idx >= 0)
        {
            SDBlastAudioProcessor::applyPreset(audioProcessor.getAPVTS(), idx);
            audioProcessor.notePresetApplied();
            auto& apvts = audioProcessor.getAPVTS();
            lastMacroSeen = apvts.getParameter(SDBlastAudioProcessor::paramMacro)->convertFrom0to1(
                apvts.getParameter(SDBlastAudioProcessor::paramMacro)->getValue());
            lastCharacterSeen = apvts.getParameter(SDBlastAudioProcessor::paramCharacter)->convertFrom0to1(
                apvts.getParameter(SDBlastAudioProcessor::paramCharacter)->getValue());
        }
    };
    addAndMakeVisible(comboPreset);

    stateA = audioProcessor.getAPVTS().copyState();
    stateB = audioProcessor.getAPVTS().copyState();
    btnA.onClick = [this]()
    {
        stateB = audioProcessor.getAPVTS().copyState();
        audioProcessor.getAPVTS().replaceState(stateA);
        audioProcessor.notePresetApplied();
        auto& apvts = audioProcessor.getAPVTS();
        lastMacroSeen = apvts.getParameter(SDBlastAudioProcessor::paramMacro)->convertFrom0to1(
            apvts.getParameter(SDBlastAudioProcessor::paramMacro)->getValue());
        lastCharacterSeen = apvts.getParameter(SDBlastAudioProcessor::paramCharacter)->convertFrom0to1(
            apvts.getParameter(SDBlastAudioProcessor::paramCharacter)->getValue());
    };
    addAndMakeVisible(btnA);
    btnB.onClick = [this]()
    {
        stateA = audioProcessor.getAPVTS().copyState();
        audioProcessor.getAPVTS().replaceState(stateB);
        audioProcessor.notePresetApplied();
        auto& apvts = audioProcessor.getAPVTS();
        lastMacroSeen = apvts.getParameter(SDBlastAudioProcessor::paramMacro)->convertFrom0to1(
            apvts.getParameter(SDBlastAudioProcessor::paramMacro)->getValue());
        lastCharacterSeen = apvts.getParameter(SDBlastAudioProcessor::paramCharacter)->convertFrom0to1(
            apvts.getParameter(SDBlastAudioProcessor::paramCharacter)->getValue());
    };
    addAndMakeVisible(btnB);

    btnRandomize.onClick = [this]() { randomizeCrush(); };
    addAndMakeVisible(btnRandomize);

    btnBypass.setClickingTogglesState(true);
    addAndMakeVisible(btnBypass);
    btnThemeToggle.onClick = [this]()
    {
        const auto id = static_cast<sdblast::ThemeId>(
            (static_cast<int>(currentTheme.themeId) & 2) | (currentTheme.isLight() ? 1 : 0));
        currentTheme.setThemeId(id);
        applyTheme();
    };
    addAndMakeVisible(btnThemeToggle);
    btnColorTheme.onClick = [this]()
    {
        const auto id = static_cast<sdblast::ThemeId>(
            (currentTheme.isCyan() ? 0 : 2) | (static_cast<int>(currentTheme.themeId) & 1));
        currentTheme.setThemeId(id);
        applyTheme();
    };
    addAndMakeVisible(btnColorTheme);

    addAndMakeVisible(meter);

    comboCharacter.addItem("Warm", 1);
    comboCharacter.addItem("Punch", 2);
    comboCharacter.addItem("Bright", 3);
    comboCharacter.addItem("Hard", 4);
    addAndMakeVisible(comboCharacter);
    comboOversampling.addItem("OS 1x", 1);
    comboOversampling.addItem("OS 2x", 2);
    comboOversampling.addItem("OS 4x", 3);
    addAndMakeVisible(comboOversampling);
    comboSafety.addItem("Ceil Off", 1);
    comboSafety.addItem("Ceil -0.2", 2);
    addAndMakeVisible(comboSafety);
    btnSubProtect.setClickingTogglesState(true);
    addAndMakeVisible(btnSubProtect);
    btnLowMono.setClickingTogglesState(true);
    addAndMakeVisible(btnLowMono);
    btnThick.setClickingTogglesState(true);
    addAndMakeVisible(btnThick);
    btnAutoGain.setClickingTogglesState(true);
    addAndMakeVisible(btnAutoGain);

    auto& apvts = audioProcessor.getAPVTS();
    auto makeSlider = [&](const juce::String& id, const juce::String& label, const juce::String& suffix)
    {
        auto s = std::make_unique<HorizontalBarSlider>(apvts.getParameter(id), label, suffix, &lookAndFeel);
        s->setTheme(currentTheme);
        addAndMakeVisible(s.get());
        return s;
    };
    sliderMacro     = makeSlider(SDBlastAudioProcessor::paramMacro,      "Macro",       "%");
    sliderInput     = makeSlider(SDBlastAudioProcessor::paramInputDrive, "Input Drive", "dB");
    sliderSubBypass = makeSlider(SDBlastAudioProcessor::paramSubBypass,  "Sub Bypass",  "Hz");
    sliderWarm      = makeSlider(SDBlastAudioProcessor::paramWarmDrive,  "Warm Drive",  "%");
    sliderHard      = makeSlider(SDBlastAudioProcessor::paramHardDrive,  "Hard Drive",  "%");
    sliderLpfCutoff = makeSlider(SDBlastAudioProcessor::paramLpfCutoff,  "LPF Cutoff",  "Hz");
    sliderLpfRes    = makeSlider(SDBlastAudioProcessor::paramLpfRes,     "LPF Res",     "%");
    sliderComp      = makeSlider(SDBlastAudioProcessor::paramCompAmount, "Comp Amount", "%");
    sliderMix       = makeSlider(SDBlastAudioProcessor::paramMix,        "Mix",         "%");
    sliderOutput    = makeSlider(SDBlastAudioProcessor::paramOutput,     "Output",      "dB");

    // Macro link: dragging Macro re-links; dragging an individual
    // Warm / Hard / Comp slider unlinks that one (spec 5.2).
    sliderMacro->onEditStart = [this]() { audioProcessor.noteMacroEdit(); };
    sliderWarm->onEditStart = [this]() { audioProcessor.noteManualEdit(SDBlastAudioProcessor::paramWarmDrive); };
    sliderHard->onEditStart = [this]() { audioProcessor.noteManualEdit(SDBlastAudioProcessor::paramHardDrive); };
    sliderComp->onEditStart = [this]() { audioProcessor.noteManualEdit(SDBlastAudioProcessor::paramCompAmount); };

    lblGr.setFont(lookAndFeel.getNumericFontOptions(12.0f));
    addAndMakeVisible(lblGr);

    attachCharacter = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
        apvts, SDBlastAudioProcessor::paramCharacter, comboCharacter);
    attachOversampling = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
        apvts, SDBlastAudioProcessor::paramOversampling, comboOversampling);
    attachSafety = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
        apvts, SDBlastAudioProcessor::paramSafetyCeiling, comboSafety);
    attachSubProtect = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        apvts, SDBlastAudioProcessor::paramSubProtect, btnSubProtect);
    attachLowMono = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        apvts, SDBlastAudioProcessor::paramLowMono, btnLowMono);
    attachThick = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        apvts, SDBlastAudioProcessor::paramThick, btnThick);
    attachAutoGain = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        apvts, SDBlastAudioProcessor::paramAutoGain, btnAutoGain);
    attachBypass = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        apvts, SDBlastAudioProcessor::paramBypass, btnBypass);

    // Last-seen values for the timer's Macro / Character change watch.
    lastMacroSeen = apvts.getParameter(SDBlastAudioProcessor::paramMacro)->convertFrom0to1(
        apvts.getParameter(SDBlastAudioProcessor::paramMacro)->getValue());
    lastCharacterSeen = apvts.getParameter(SDBlastAudioProcessor::paramCharacter)->convertFrom0to1(
        apvts.getParameter(SDBlastAudioProcessor::paramCharacter)->getValue());
    lastStateRestoreSeen = audioProcessor.getStateRestoreCount();

    applyTheme();
    setResizable(true, true);
    setResizeLimits(680, 390, 1360, 780);
    setSize(680, 390);
    startTimerHz(30);
}

SDBlastAudioProcessorEditor::~SDBlastAudioProcessorEditor()
{
    stopTimer();
    setLookAndFeel(nullptr);
}

void SDBlastAudioProcessorEditor::randomizeCrush()
{
    // Spec 6: only Warm / Hard / LPF / Comp are randomized. Character,
    // Macro, Input, Sub, Mix, Output, Auto-Gain, Oversampling and the
    // safety ceiling are left unchanged.
    auto& apvts = audioProcessor.getAPVTS();
    auto& rnd = juce::Random::getSystemRandom();
    auto setRandom = [&](const juce::String& id, float lo, float hi)
    {
        if (auto* p = apvts.getParameter(id))
        {
            p->beginChangeGesture();
            p->setValueNotifyingHost(p->convertTo0to1(lo + rnd.nextFloat() * (hi - lo)));
            p->endChangeGesture();
        }
    };
    audioProcessor.noteManualEdit(SDBlastAudioProcessor::paramWarmDrive);
    audioProcessor.noteManualEdit(SDBlastAudioProcessor::paramHardDrive);
    audioProcessor.noteManualEdit(SDBlastAudioProcessor::paramCompAmount);
    setRandom(SDBlastAudioProcessor::paramWarmDrive, 0.0f, 60.0f);
    setRandom(SDBlastAudioProcessor::paramHardDrive, 0.0f, 60.0f);
    // LPF cutoff: log-uniform between 2 kHz and 20 kHz.
    if (auto* p = apvts.getParameter(SDBlastAudioProcessor::paramLpfCutoff))
    {
        const float cutoff = 2000.0f * std::pow(10.0f, rnd.nextFloat());
        p->beginChangeGesture();
        p->setValueNotifyingHost(p->convertTo0to1(cutoff));
        p->endChangeGesture();
    }
    setRandom(SDBlastAudioProcessor::paramCompAmount, 0.0f, 80.0f);
}

void SDBlastAudioProcessorEditor::applyTheme()
{
    lookAndFeel.setTheme(currentTheme.themeId);
    audioProcessor.setSavedThemeId(static_cast<int>(currentTheme.themeId));
    btnThemeToggle.setButtonText(currentTheme.isLight() ? "LIGHT" : "DARK");
    btnColorTheme.setButtonText(currentTheme.isCyan() ? "CYN" : "ORG");
    meter.setTheme(currentTheme);
    for (auto* s : { sliderMacro.get(), sliderInput.get(), sliderSubBypass.get(),
                     sliderWarm.get(), sliderHard.get(), sliderLpfCutoff.get(),
                     sliderLpfRes.get(), sliderComp.get(), sliderMix.get(),
                     sliderOutput.get() })
        if (s != nullptr)
            s->setTheme(currentTheme);
    repaint();
}

void SDBlastAudioProcessorEditor::paint(juce::Graphics& g)
{
    g.fillAll(currentTheme.bgMain());
}

void SDBlastAudioProcessorEditor::resized()
{
    if (sliderMacro == nullptr)
        return;

    const int w = getWidth();
    const int h = getHeight();
    const int pad = 8;
    const int gap = 6;

    // Header row.
    const int btnH = 26, hdrY = 5;
    lblTitle.setBounds(pad, 2, 86, 30);
    comboPreset.setBounds(100, hdrY, 132, btnH);
    int x = 100 + 132 + gap;
    btnA.setBounds(x, hdrY, 28, btnH); x += 28 + 4;
    btnB.setBounds(x, hdrY, 28, btnH); x += 28 + 4;
    btnRandomize.setBounds(x, hdrY, 52, btnH); x += 52 + gap;
    btnBypass.setBounds(x, hdrY, 64, btnH); x += 64 + gap;
    btnThemeToggle.setBounds(x, hdrY, 56, btnH); x += 56 + gap;
    btnColorTheme.setBounds(x, hdrY, 56, btnH);

    // Meter strip.
    const int meterY = 38, meterH = 62;
    meter.setBounds(pad, meterY, w - 2 * pad, meterH);

    // Option row: 7 cells, equal width.
    const int optY = meterY + meterH + gap, optH = 26;
    const int optW = (w - 2 * pad - 6 * gap) / 7;
    comboCharacter.setBounds(pad, optY, optW, optH);
    comboOversampling.setBounds(pad + (optW + gap), optY, optW, optH);
    comboSafety.setBounds(pad + 2 * (optW + gap), optY, optW, optH);
    btnSubProtect.setBounds(pad + 3 * (optW + gap), optY, optW, optH);
    btnLowMono.setBounds(pad + 4 * (optW + gap), optY, optW, optH);
    btnThick.setBounds(pad + 5 * (optW + gap), optY, optW, optH);
    btnAutoGain.setBounds(pad + 6 * (optW + gap), optY, optW, optH);

    // Sliders: Macro full width, then 2 columns x 5 rows.
    const int slY = optY + optH + gap;
    const int slW = (w - 2 * pad - gap) / 2;
    const int rowsH = h - slY - pad;
    const int macroH = 38;
    const int rowH = (rowsH - macroH - gap - 4 * gap) / 5;
    sliderMacro->setBounds(pad, slY, w - 2 * pad, macroH);
    auto place = [&](juce::Component* c, int col, int row)
    {
        c->setBounds(pad + col * (slW + gap), slY + macroH + gap + row * (rowH + gap), slW, rowH);
    };
    place(sliderInput.get(), 0, 0);
    place(sliderSubBypass.get(), 1, 0);
    place(sliderWarm.get(), 0, 1);
    place(sliderHard.get(), 1, 1);
    place(sliderLpfCutoff.get(), 0, 2);
    place(sliderLpfRes.get(), 1, 2);
    place(sliderComp.get(), 0, 3);
    place(sliderMix.get(), 1, 3);
    place(sliderOutput.get(), 0, 4);
    lblGr.setBounds(pad + (slW + gap), slY + macroH + gap + 4 * (rowH + gap), slW, rowH);
}

void SDBlastAudioProcessorEditor::timerCallback()
{
    meter.repaint();

    for (auto* s : { sliderMacro.get(), sliderInput.get(), sliderSubBypass.get(),
                     sliderWarm.get(), sliderHard.get(), sliderLpfCutoff.get(),
                     sliderLpfRes.get(), sliderComp.get(), sliderMix.get(),
                     sliderOutput.get() })
        if (s != nullptr && s->takeRepaintRequest())
            s->repaint();

    // Macro / Character changed (e.g. host automation): re-link Macro.
    auto& apvts = audioProcessor.getAPVTS();
    const float macroNow = apvts.getParameter(SDBlastAudioProcessor::paramMacro)->convertFrom0to1(
        apvts.getParameter(SDBlastAudioProcessor::paramMacro)->getValue());
    const float charNow = apvts.getParameter(SDBlastAudioProcessor::paramCharacter)->convertFrom0to1(
        apvts.getParameter(SDBlastAudioProcessor::paramCharacter)->getValue());
    const uint64_t restoreNow = audioProcessor.getStateRestoreCount();
    if (restoreNow != lastStateRestoreSeen)
    {
        // State was restored from host/preset while the editor is open;
        // sync the watched values without re-linking Macro.
        lastStateRestoreSeen = restoreNow;
        lastMacroSeen = macroNow;
        lastCharacterSeen = charNow;
        applyTheme();
    }
    else if (macroNow != lastMacroSeen || charNow != lastCharacterSeen)
    {
        lastMacroSeen = macroNow;
        lastCharacterSeen = charNow;
        audioProcessor.noteMacroEdit();
    }

    std::ostringstream ss;
    ss << "GR -" << std::fixed << std::setprecision(1)
       << audioProcessor.getGainReductionDb() << " dB   OUT "
       << std::fixed << std::setprecision(1) << audioProcessor.getOutPeakDb() << " dB";
    lblGr.setText(juce::String(ss.str()), juce::dontSendNotification);
}
