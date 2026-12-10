#include "PluginEditor.h"
#include <cmath>
#include <iomanip>
#include <sstream>

// SD-Verb-style editor: 720x500, fixed aspect ratio, 164 px left
// sidebar with honeycomb decor, rotary knobs (RetroSlider) in three
// sections, waveform + GR visualizer on top. The DSP, parameters,
// Macro link behaviour and presets are unchanged from the bar-slider
// editor. The palette is the fixed Light / Orange palette shared
// with SD-EQ; there is no theme switch.

namespace
{
constexpr int kBaseWidth  = 720;
constexpr int kBaseHeight = 500;
constexpr int kVisHeight  = 158;

// Chamfered rectangle: top-right corner cut at 45 degrees (Y2K header
// shape, same as SD-EQ).
void drawChamferedRect(juce::Graphics& g, float x, float y, float w, float h, float ch)
{
    juce::Path p;
    p.startNewSubPath(x, y);
    p.lineTo(x + w - ch, y);
    p.lineTo(x + w, y + ch);
    p.lineTo(x + w, y + h);
    p.lineTo(x, y + h);
    p.closeSubPath();
    g.fillPath(p);
}

void addHexagonToPath(juce::Path& path, float cx, float cy, float radius)
{
    constexpr float kDeg60 = 1.0471975511965977f; // pi / 3 (flat-top hexagon)
    for (int i = 0; i < 6; ++i)
    {
        const float angle = static_cast<float>(i) * kDeg60;
        const float px = cx + radius * std::cos(angle);
        const float py = cy + radius * std::sin(angle);
        if (i == 0)
            path.startNewSubPath(px, py);
        else
            path.lineTo(px, py);
    }
    path.closeSubPath();
}

double parseStandardUnitValue(const juce::String& text)
{
    return text.trim().getDoubleValue();
}

double parseFreqUnitValue(const juce::String& text)
{
    const auto trimmed = text.trim();
    const double val = trimmed.getDoubleValue();
    if (trimmed.containsIgnoreCase("k"))
        return val * 1000.0;
    return val;
}
} // namespace

SDBlastAudioProcessorEditor::SDBlastAudioProcessorEditor(SDBlastAudioProcessor& p)
    : AudioProcessorEditor(p), audioProcessor(p), visualizer(p, lookAndFeel)
{
    setLookAndFeel(&lookAndFeel);

    addAndMakeVisible(visualizer);

    // Preset selector in the visualizer top strip (SD-Verb layout).
    for (int i = 0; i < SDBlastAudioProcessor::getNumPresets(); ++i)
        comboPreset.addItem(SDBlastAudioProcessor::getPresetName(i), i + 1);
    comboPreset.setTextWhenNothingSelected("Custom");
    const int savedPreset = audioProcessor.getSavedPresetIndex();
    comboPreset.setSelectedId(savedPreset >= 0 ? (savedPreset + 1) : 0, juce::dontSendNotification);
    comboPreset.onChange = [this]()
    {
        const int idx = comboPreset.getSelectedId() - 1;
        if (idx >= 0)
        {
            SDBlastAudioProcessor::applyPreset(audioProcessor.getAPVTS(), idx);
            audioProcessor.notePresetApplied();
            audioProcessor.setSavedPresetIndex(idx);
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
        audioProcessor.setSavedPresetIndex(-1);
        comboPreset.setSelectedId(0, juce::dontSendNotification);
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
        audioProcessor.setSavedPresetIndex(-1);
        comboPreset.setSelectedId(0, juce::dontSendNotification);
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

    auto pctFormatter = [](double v) { return juce::String(v, 1) + " %"; };
    auto dbFormatter = [](double v)
    {
        return juce::String(v >= 0.0 ? "+" : "") + juce::String(v, 1) + " dB";
    };
    auto hzFormatter = [](double v)
    {
        if (v >= 1000.0)
            return juce::String(v / 1000.0, 1) + " kHz";
        return juce::String(static_cast<int>(std::round(v))) + " Hz";
    };

    setupKnob(knobWarm,      SDBlastAudioProcessor::paramWarmDrive,  "WARM",      pctFormatter, parseStandardUnitValue);
    setupKnob(knobHard,      SDBlastAudioProcessor::paramHardDrive,  "HARD",      pctFormatter, parseStandardUnitValue);
    setupKnob(knobLpfCutoff, SDBlastAudioProcessor::paramLpfCutoff,  "LPF CUTOFF", hzFormatter, parseFreqUnitValue);
    setupKnob(knobLpfRes,    SDBlastAudioProcessor::paramLpfRes,     "LPF RES",   pctFormatter, parseStandardUnitValue);
    setupKnob(knobComp,      SDBlastAudioProcessor::paramCompAmount, "COMP",      pctFormatter, parseStandardUnitValue);
    setupKnob(knobMix,       SDBlastAudioProcessor::paramMix,        "MIX",       pctFormatter, parseStandardUnitValue);
    setupKnob(knobOutput,    SDBlastAudioProcessor::paramOutput,     "OUTPUT",    dbFormatter,  parseStandardUnitValue);
    setupKnob(knobSubBypass, SDBlastAudioProcessor::paramSubBypass,  "SUB BYPASS", hzFormatter, parseFreqUnitValue);
    setupKnob(knobInput,     SDBlastAudioProcessor::paramInputDrive, "INPUT DRIVE", dbFormatter, parseStandardUnitValue);
    setupKnob(knobMacro,     SDBlastAudioProcessor::paramMacro,      "MACRO",     pctFormatter, parseStandardUnitValue);

    // Macro link: dragging Macro re-links; dragging an individual
    // Warm / Hard / Comp knob unlinks that one (spec 5.2).
    knobMacro.slider.onEditStart = [this]()
    {
        audioProcessor.noteMacroEdit();
        syncLinkedKnobsToMacro();
        audioProcessor.setSavedPresetIndex(-1);
        comboPreset.setSelectedId(0, juce::dontSendNotification);
    };
    knobWarm.slider.onEditStart = [this]()
    {
        audioProcessor.noteManualEdit(SDBlastAudioProcessor::paramWarmDrive);
        audioProcessor.setSavedPresetIndex(-1);
        comboPreset.setSelectedId(0, juce::dontSendNotification);
    };
    knobHard.slider.onEditStart = [this]()
    {
        audioProcessor.noteManualEdit(SDBlastAudioProcessor::paramHardDrive);
        audioProcessor.setSavedPresetIndex(-1);
        comboPreset.setSelectedId(0, juce::dontSendNotification);
    };
    knobComp.slider.onEditStart = [this]()
    {
        audioProcessor.noteManualEdit(SDBlastAudioProcessor::paramCompAmount);
        audioProcessor.setSavedPresetIndex(-1);
        comboPreset.setSelectedId(0, juce::dontSendNotification);
    };
    auto markCustom = [this]()
    {
        audioProcessor.setSavedPresetIndex(-1);
        comboPreset.setSelectedId(0, juce::dontSendNotification);
    };
    for (auto* s : { &knobLpfCutoff.slider, &knobLpfRes.slider, &knobMix.slider,
                     &knobOutput.slider, &knobSubBypass.slider, &knobInput.slider })
        s->onEditStart = markCustom;

    lblGr.setJustificationType(juce::Justification::centred);
    lblGr.setFont(lookAndFeel.monoFont(11.5f));
    addAndMakeVisible(lblGr);

    lblEffective.setJustificationType(juce::Justification::centred);
    lblEffective.setFont(lookAndFeel.monoFont(11.5f));
    addAndMakeVisible(lblEffective);

    auto& apvts = audioProcessor.getAPVTS();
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
    lastMacroVal = lastMacroSeen;
    lastCharacterIdx = static_cast<int>(std::round(lastCharacterSeen));
    lastWarmEff = audioProcessor.getEffectiveWarm();
    lastHardEff = audioProcessor.getEffectiveHard();
    lastCompEff = audioProcessor.getEffectiveComp();

    applyColours();
    uiReady = true;
    // Aspect-ratio locked resizing (540x375 .. 1440x1000), SD-Verb style.
    // setSize / setResizable / setResizeLimits are called after applyColours
    // (editor crash fix, 2026-12-05).
    setResizable(true, true);
    if (auto* boundsConstrainer = getConstrainer())
    {
        boundsConstrainer->setFixedAspectRatio(static_cast<double>(kBaseWidth) / static_cast<double>(kBaseHeight));
        boundsConstrainer->setMinimumSize(540, 375);
        boundsConstrainer->setMaximumSize(1440, 1000);
    }
    setSize(kBaseWidth, kBaseHeight);
    startTimerHz(30);
}

SDBlastAudioProcessorEditor::~SDBlastAudioProcessorEditor()
{
    stopTimer();
    setLookAndFeel(nullptr);
}

void SDBlastAudioProcessorEditor::setupKnob(LabeledKnob& knob, const juce::String& paramId, const juce::String& name,
                                            std::function<juce::String(double)> textFormatter,
                                            std::function<double(const juce::String&)> textParser)
{
    knob.slider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    knob.slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 78, 17);
    knob.slider.setComponentID(paramId);
    addAndMakeVisible(knob.slider);

    if (auto* param = audioProcessor.getAPVTS().getParameter(paramId))
    {
        const float defNorm = param->getDefaultValue();
        knob.slider.setDoubleClickReturnValue(true, param->convertFrom0to1(defNorm));
    }

    // Create SliderAttachment first, then apply custom text formatters so
    // the attachment doesn't overwrite them (SD-Verb order).
    knob.attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        audioProcessor.getAPVTS(), paramId, knob.slider);

    if (textFormatter)
        knob.slider.textFromValueFunction = std::move(textFormatter);
    if (textParser)
        knob.slider.valueFromTextFunction = std::move(textParser);

    knob.slider.updateText();

    knob.label.setText(name, juce::dontSendNotification);
    knob.label.setJustificationType(juce::Justification::centred);
    knob.label.setFont(lookAndFeel.monoFont(11.5f));
    addAndMakeVisible(knob.label);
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
    audioProcessor.setSavedPresetIndex(-1);
    comboPreset.setSelectedId(0, juce::dontSendNotification);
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

// Fixed Light / Orange colours for the labels, slider text boxes and
// combo boxes. There is no theme to apply.
void SDBlastAudioProcessorEditor::applyColours()
{
    const auto& pal = lookAndFeel.getCurrentPalette();
    for (auto* lbl : { &knobWarm.label, &knobHard.label, &knobLpfCutoff.label, &knobLpfRes.label,
                       &knobComp.label, &knobMix.label, &knobOutput.label,
                       &knobSubBypass.label, &knobInput.label, &knobMacro.label,
                       &lblGr, &lblEffective })
    {
        lbl->setColour(juce::Label::textColourId, pal.textMain);
    }

    for (auto* sl : { &knobWarm.slider, &knobHard.slider, &knobLpfCutoff.slider, &knobLpfRes.slider,
                      &knobComp.slider, &knobMix.slider, &knobOutput.slider,
                      &knobSubBypass.slider, &knobInput.slider, &knobMacro.slider })
    {
        sl->setColour(juce::Slider::textBoxTextColourId, pal.textMain);
        sl->setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    }

    sendLookAndFeelChange();
    for (auto* box : { &comboPreset, &comboCharacter, &comboOversampling, &comboSafety })
    {
        box->setColour(juce::ComboBox::textColourId, pal.textMain);
        box->setColour(juce::ComboBox::backgroundColourId, pal.baseBg);
        box->setColour(juce::ComboBox::outlineColourId, pal.mainAccent);
    }
    repaint();
}

void SDBlastAudioProcessorEditor::rebuildSidebarDecorPath()
{
    sidebarDecorStrokePath.clear();
    sidebarDecorFillPath.clear();
    sidebarDecorSubFillPath.clear();

    const float scaleX = static_cast<float>(getWidth()) / static_cast<float>(kBaseWidth);
    const float scaleY = static_cast<float>(getHeight()) / static_cast<float>(kBaseHeight);
    const float scale  = juce::jmin(scaleX, scaleY);

    const float sbW = static_cast<float>(getWidth()) * (164.0f / static_cast<float>(kBaseWidth));

    // --- 1. Zone A: upper-right honeycomb + 45-deg parallel lines, with a
    // diode symbol (triangle + bar) in series on each vertical run and a
    // rectangular terminal pad at the end of the outer run. The title
    // text (x = 12..134) stays clear of this zone.
    {
        const float rTop = 13.5f * scale;
        const float cx1 = sbW - 14.0f * scaleX;
        const float cy1 = 22.0f * scaleY;
        addHexagonToPath(sidebarDecorSubFillPath, cx1, cy1, rTop * 0.72f);
        addHexagonToPath(sidebarDecorStrokePath, cx1, cy1, rTop);
        addHexagonToPath(sidebarDecorStrokePath, cx1 - rTop * 1.55f, cy1 + rTop * 0.88f, rTop * 0.56f);

        for (int k = 0; k < 2; ++k)
        {
            const float off = static_cast<float>(k) * 4.0f * scale;
            sidebarDecorStrokePath.startNewSubPath(cx1 - 36.0f * scaleX, 6.0f * scaleY + off);
            sidebarDecorStrokePath.lineTo(sbW - 22.0f * scaleX - off, 6.0f * scaleY + off);
            sidebarDecorStrokePath.lineTo(sbW - 8.0f * scaleX - off, 20.0f * scaleY + off * 1.6f);
            sidebarDecorStrokePath.lineTo(sbW - 8.0f * scaleX - off, 125.0f * scaleY);

            // Diode symbol on the vertical run: triangle pointing down,
            // then a bar across the wire.
            const float vx = sbW - 8.0f * scaleX - off;
            const float tw = 6.0f * scale;
            sidebarDecorStrokePath.startNewSubPath(vx - tw, 38.0f * scaleY);
            sidebarDecorStrokePath.lineTo(vx + tw, 38.0f * scaleY);
            sidebarDecorStrokePath.lineTo(vx, 50.0f * scaleY);
            sidebarDecorStrokePath.closeSubPath();
            sidebarDecorStrokePath.startNewSubPath(vx - tw, 50.0f * scaleY);
            sidebarDecorStrokePath.lineTo(vx + tw, 50.0f * scaleY);
        }
        // Terminal pad at the end of the outer run.
        const float px = sbW - 8.0f * scaleX;
        sidebarDecorStrokePath.addRectangle(px - 6.0f * scale, 118.0f * scaleY, 12.0f * scale, 10.0f * scale);
    }

    // --- 2. Zone B: dense honeycomb cluster (7 hexagons, y = 278..352,
    // below the readouts). The centre hexagon is double-lined; the
    // surrounding hexagons are mostly filled, for the high signal
    // density of a clipping stage.
    struct HexSpec { float x; float y; float r; int style; }; // 0: double-stroke, 1: solid white, 2: solid subDecor + stroke
    const HexSpec cluster[] = {
        {  72.0f, 300.0f, 22.0f, 0 },
        { 106.0f, 281.0f, 15.0f, 1 },
        {  38.0f, 281.0f, 15.0f, 2 },
        { 106.0f, 319.0f, 15.0f, 1 },
        {  38.0f, 319.0f, 14.0f, 2 },
        {  72.0f, 339.0f, 13.0f, 0 },
        { 130.0f, 300.0f, 12.0f, 1 }
    };

    for (const auto& h : cluster)
    {
        const float cx = h.x * scaleX;
        const float cy = h.y * scaleY;
        const float r  = h.r * scale;

        if (h.style == 1)
        {
            addHexagonToPath(sidebarDecorFillPath, cx, cy, r * 0.82f);
        }
        else if (h.style == 2)
        {
            addHexagonToPath(sidebarDecorSubFillPath, cx, cy, r * 0.78f);
            addHexagonToPath(sidebarDecorStrokePath, cx, cy, r);
        }
        else
        {
            addHexagonToPath(sidebarDecorStrokePath, cx, cy, r);
            addHexagonToPath(sidebarDecorStrokePath, cx, cy, r * 0.68f);
        }
    }

    // --- 3. Three parallel 45-degree bent vector lines (4.0 px offset)
    // around the lower cluster.
    for (int k = 0; k < 3; ++k)
    {
        const float off = static_cast<float>(k) * 4.0f * scale;
        sidebarDecorStrokePath.startNewSubPath(0.0f, 246.0f * scaleY + off);
        sidebarDecorStrokePath.lineTo(28.0f * scaleX - off * 0.5f, 246.0f * scaleY + off);
        sidebarDecorStrokePath.lineTo(48.0f * scaleX - off * 0.5f, 266.0f * scaleY + off);
        sidebarDecorStrokePath.lineTo(118.0f * scaleX, 266.0f * scaleY + off);
        sidebarDecorStrokePath.lineTo(138.0f * scaleX + off * 0.5f, 246.0f * scaleY + off);
        sidebarDecorStrokePath.lineTo(sbW - 6.0f * scaleX, 246.0f * scaleY + off);

        sidebarDecorStrokePath.startNewSubPath(0.0f, 355.0f * scaleY - off);
        sidebarDecorStrokePath.lineTo(86.0f * scaleX, 355.0f * scaleY - off);
        sidebarDecorStrokePath.lineTo(106.0f * scaleX + off * 0.5f, 335.0f * scaleY - off);
        sidebarDecorStrokePath.lineTo(sbW - 6.0f * scaleX, 335.0f * scaleY - off);
    }
}

void SDBlastAudioProcessorEditor::paint(juce::Graphics& g)
{
    const auto& pal = lookAndFeel.getCurrentPalette();
    const float scaleX = static_cast<float>(getWidth()) / static_cast<float>(kBaseWidth);
    const float scaleY = static_cast<float>(getHeight()) / static_cast<float>(kBaseHeight);
    const float scale  = juce::jmin(scaleX, scaleY);

    const float sidebarW = 164.0f * scaleX;
    const float visH     = static_cast<float>(kVisHeight) * scaleY;

    // 1. Main background (solid opaque baseBg)
    g.fillAll(pal.baseBg);

    // 2. Left Sidebar (solid opaque sidebarBg)
    const juce::Rectangle<float> sidebarRect(0.0f, 0.0f, sidebarW, static_cast<float>(getHeight()));
    g.setColour(pal.sidebarBg);
    g.fillRect(sidebarRect);

    // Cached Y2K honeycomb clusters & parallel lines inside sidebar
    {
        juce::Graphics::ScopedSaveState state(g);
        g.reduceClipRegion(sidebarRect.toNearestInt());

        g.setColour(pal.subDecor);
        g.fillPath(sidebarDecorSubFillPath);

        g.setColour(pal.textInverted);
        g.fillPath(sidebarDecorFillPath);
        g.strokePath(sidebarDecorStrokePath, juce::PathStrokeType(juce::jmax(1.1f, 1.35f * scale)));

        // 4 vertical circular dot rings at right side of lower cluster
        const float dotCx = sidebarW - 14.0f * scaleX;
        const float dotStartY = 264.0f * scaleY;
        const float dotDia = 6.0f * scale;
        const float dotStep = 10.5f * scaleY;
        for (int i = 0; i < 4; ++i)
        {
            const float cy = dotStartY + static_cast<float>(i) * dotStep;
            if (i == 0)
                g.fillEllipse(dotCx - dotDia * 0.5f, cy - dotDia * 0.5f, dotDia, dotDia);
            else
                g.drawEllipse(dotCx - dotDia * 0.5f, cy - dotDia * 0.5f, dotDia, dotDia, 1.4f * scale);
        }
    }

    // Sidebar boundary (SD-EQ): a textMain line with a mainAccent via
    // at each end.
    g.setColour(pal.textMain);
    g.fillRect(sidebarW - 2.0f * scaleX, 0.0f, 2.0f * scaleX, static_cast<float>(getHeight()));
    g.setColour(pal.mainAccent);
    g.fillEllipse(sidebarW - 2.8f * scaleX, 2.2f * scaleY, 3.6f * scale, 3.6f * scale);
    g.fillEllipse(sidebarW - 2.8f * scaleX, static_cast<float>(getHeight()) - 5.8f * scaleY, 3.6f * scale, 3.6f * scale);

    // Sidebar text: Title & sub-label. "SD-Blast" at 20 pt Audiowide
    // measures 102 px and fits the 134 px title area.
    g.setColour(pal.textInverted);
    g.setFont(lookAndFeel.displayFont(20.0f * scaleY));
    g.drawFittedText("SD-Blast", juce::Rectangle<int>(juce::roundToInt(12.0f * scaleX), juce::roundToInt(11.0f * scaleY),
                                                      juce::roundToInt(sidebarW - 30.0f * scaleX), juce::roundToInt(30.0f * scaleY)),
                     juce::Justification::centredLeft, 1, 0.80f);

    g.setFont(lookAndFeel.displayFont(10.5f * scaleY));
    g.drawFittedText("CRUSH & SATURATE", juce::Rectangle<int>(juce::roundToInt(12.0f * scaleX), juce::roundToInt(41.0f * scaleY),
                                                               juce::roundToInt(sidebarW - 24.0f * scaleX), juce::roundToInt(14.0f * scaleY)),
                     juce::Justification::centredLeft, 1, 0.80f);

    // Micro spec tag below the title. The tag text is shortened so it
    // fits at mono 10.5 pt (124.7 px in the 138 px tag).
    g.setColour(pal.headerBandBg);
    g.fillRect(12.0f * scaleX, 57.0f * scaleY, sidebarW - 26.0f * scaleX, 13.0f * scaleY);
    g.setColour(pal.textInverted);
    g.setFont(lookAndFeel.monoFont(10.5f * scaleY));
    g.drawFittedText("CRUSH // TRACK // VST3",
                     juce::Rectangle<int>(juce::roundToInt(15.0f * scaleX), juce::roundToInt(57.0f * scaleY),
                                          juce::roundToInt(sidebarW - 32.0f * scaleX), juce::roundToInt(13.0f * scaleY)),
                     juce::Justification::centredLeft, 1, 0.80f);

    // Sidebar readouts: MACRO & CHARACTER (label display 10.5 pt,
    // value display 18 pt, same hierarchy as SD-EQ).
    static const char* kCharacterNames[4] = { "Warm", "Punch", "Bright", "Hard" };
    g.setColour(pal.textInverted);
    g.setFont(lookAndFeel.displayFont(10.5f * scaleY));
    g.drawText("MACRO", juce::Rectangle<float>(12.0f * scaleX, 82.0f * scaleY, sidebarW - 24.0f * scaleX, 15.0f * scaleY),
               juce::Justification::centredLeft, false);

    g.setFont(lookAndFeel.displayFont(18.0f * scaleY));
    g.drawFittedText(juce::String(lastMacroVal, 1) + " %",
                     juce::Rectangle<int>(juce::roundToInt(12.0f * scaleX), juce::roundToInt(97.0f * scaleY),
                                          juce::roundToInt(sidebarW - 24.0f * scaleX), juce::roundToInt(27.0f * scaleY)),
                     juce::Justification::centredLeft, 1, 0.80f);

    g.setFont(lookAndFeel.displayFont(10.5f * scaleY));
    g.drawText("CHARACTER", juce::Rectangle<float>(12.0f * scaleX, 136.0f * scaleY, sidebarW - 24.0f * scaleX, 15.0f * scaleY),
               juce::Justification::centredLeft, false);

    g.setFont(lookAndFeel.displayFont(18.0f * scaleY));
    g.drawFittedText(juce::String(kCharacterNames[juce::jlimit(0, 3, lastCharacterIdx)]),
                     juce::Rectangle<int>(juce::roundToInt(12.0f * scaleX), juce::roundToInt(151.0f * scaleY),
                                          juce::roundToInt(sidebarW - 24.0f * scaleX), juce::roundToInt(27.0f * scaleY)),
                     juce::Justification::centredLeft, 1, 0.80f);

    // Effective Warm / Hard / Comp (after Macro link / unlink).
    g.setColour(pal.textInverted);
    g.setFont(lookAndFeel.monoFont(10.5f * scaleY));
    std::ostringstream eff;
    eff << "W " << std::fixed << std::setprecision(0) << lastWarmEff
        << " %  H " << std::fixed << std::setprecision(0) << lastHardEff
        << " %  C " << std::fixed << std::setprecision(0) << lastCompEff << " %";
    g.drawFittedText(juce::String(eff.str()),
                     juce::Rectangle<int>(juce::roundToInt(12.0f * scaleX), juce::roundToInt(186.0f * scaleY),
                                          juce::roundToInt(sidebarW - 24.0f * scaleX), juce::roundToInt(15.0f * scaleY)),
                     juce::Justification::centredLeft, 1, 0.80f);

    // 3. Area Divider Lines (solid opaque 1.5px)
    g.setColour(pal.textMain);
    g.fillRect(sidebarW, visH - 1.0f, static_cast<float>(getWidth()) - sidebarW, 1.5f);

    const float ctrlX = sidebarW;
    const float ctrlW = static_cast<float>(getWidth()) - sidebarW;
    const float colW  = ctrlW / 3.0f;

    g.fillRect(ctrlX + colW - 0.75f, visH, 1.5f, static_cast<float>(getHeight()) - visH);
    g.fillRect(ctrlX + colW * 2.0f - 0.75f, visH, 1.5f, static_cast<float>(getHeight()) - visH);

    // Zone C: serial-connection trace along the visualizer bottom edge,
    // with a via at each column boundary and a terminal pad at the
    // output end (right, near the meter).
    {
        const float traceY = visH + 2.5f * scaleY;
        const float viaD = 3.6f * scale;
        g.setColour(pal.borderLine);
        g.drawLine(sidebarW + 8.0f * scaleX, traceY, static_cast<float>(getWidth()) - 24.0f * scaleX, traceY, 1.2f * scale);
        for (const float vx : { sidebarW + 8.0f * scaleX, ctrlX + colW, ctrlX + colW * 2.0f,
                                static_cast<float>(getWidth()) - 24.0f * scaleX })
            g.fillEllipse(vx - viaD * 0.5f, traceY - viaD * 0.5f, viaD, viaD);
        // Terminal pad: signal-limit symbol at the output end.
        g.drawRect(juce::Rectangle<float>(static_cast<float>(getWidth()) - 18.0f * scaleX, traceY - 2.5f * scaleY,
                                          10.0f * scaleX, 5.0f * scaleY), 1.2f * scale);
    }

    // 4. Y2K Section Headers, 45-degree chamfered (same shape as SD-EQ).
    const float bandH = 18.0f * scaleY;
    const float bandY = visH + 3.0f * scaleY + 24.0f * scaleY + 6.0f * scaleY;
    const char* colTitles[3] = { "1. CRUSH", "2. DYNAMICS", "3. SUB & TONE" };
    for (int i = 0; i < 3; ++i)
    {
        const auto bandRect = juce::Rectangle<float>(ctrlX + colW * static_cast<float>(i) + 4.0f * scaleX,
                                                     bandY,
                                                     colW - 8.0f * scaleX,
                                                     bandH);
        g.setColour(pal.headerBandBg);
        drawChamferedRect(g, bandRect.getX(), bandRect.getY(), bandRect.getWidth(), bandRect.getHeight(), 6.0f * scale);

        g.setColour(pal.textInverted);
        g.setFont(lookAndFeel.displayFont(10.5f * scaleY));
        g.drawFittedText(colTitles[i], bandRect.reduced(6.0f * scaleX, 0.0f).toNearestInt(),
                         juce::Justification::centredLeft, 1, 0.80f);
    }

    // 5. Status Readout Cards (Dynamics GR/OUT & Sub/Tone AG/LINK)
    auto drawReadoutCard = [&](const juce::Rectangle<int>& b, const char* caption)
    {
        if (b.isEmpty())
            return;
        const auto card = b.toFloat().reduced(4.0f * scaleX, 12.0f * scaleY);
        g.setColour(pal.baseBg);
        g.fillRoundedRectangle(card, 4.0f * scale);
        g.setColour(pal.subDecor);
        g.drawRoundedRectangle(card, 4.0f * scale, 1.0f);
        g.setColour(pal.mainAccent);
        g.fillRect(card.getX(), card.getY(), card.getWidth(), 3.0f * scaleY);

        g.setColour(pal.textDisabled);
        g.setFont(lookAndFeel.displayFont(8.5f * scaleY));
        g.drawText(caption, card.reduced(6.0f * scaleX, 5.0f * scaleY), juce::Justification::topLeft, false);
    };
    drawReadoutCard(lblGr.getBounds(), "LEVELS");
    drawReadoutCard(lblEffective.getBounds(), "GAIN / MACRO");
}

void SDBlastAudioProcessorEditor::resized()
{
    if (!uiReady)
        return;

    rebuildSidebarDecorPath();

    const float scaleX = static_cast<float>(getWidth()) / static_cast<float>(kBaseWidth);
    const float scaleY = static_cast<float>(getHeight()) / static_cast<float>(kBaseHeight);

    const int sidebarW = juce::roundToInt(164.0f * scaleX);
    const int visH     = juce::roundToInt(static_cast<float>(kVisHeight) * scaleY);

    // Top-right Visualizer.
    visualizer.setBounds(sidebarW, 0, getWidth() - sidebarW, visH);

    // Top strip over the visualizer: preset / A / B / RND / BYPASS.
    {
        const int stripH = juce::roundToInt(18.0f * scaleY);
        const int stripY = juce::roundToInt(5.0f * scaleY);
        int rx = getWidth() - juce::roundToInt(8.0f * scaleX);
        const int bypassW = juce::roundToInt(62.0f * scaleX);
        const int rndW    = juce::roundToInt(50.0f * scaleX);
        const int abW     = juce::roundToInt(28.0f * scaleX);
        const int gap     = juce::roundToInt(4.0f * scaleX);
        rx -= bypassW; btnBypass.setBounds(rx, stripY, bypassW, stripH); rx -= gap;
        rx -= rndW;    btnRandomize.setBounds(rx, stripY, rndW, stripH); rx -= gap;
        rx -= abW;     btnB.setBounds(rx, stripY, abW, stripH); rx -= gap;
        rx -= abW;     btnA.setBounds(rx, stripY, abW, stripH); rx -= gap;
        const int presetX = sidebarW + juce::roundToInt(138.0f * scaleX);
        const int presetW = juce::jmax(110, rx - presetX);
        comboPreset.setBounds(presetX, stripY, presetW, stripH);
    }

    // Option row: Character / OS / Ceil / SUB / MONO / THICK / AG (with side margins).
    const int optY   = visH + juce::roundToInt(6.0f * scaleY);
    const int optH   = juce::roundToInt(24.0f * scaleY);
    const int optPad = juce::roundToInt(6.0f * scaleX);
    const int optX   = sidebarW + optPad;
    const int optRowW = getWidth() - sidebarW - 2 * optPad;
    const int optGap = juce::roundToInt(4.0f * scaleX);
    const int optW   = (optRowW - 6 * optGap) / 7;
    comboCharacter.setBounds(optX, optY, optW, optH);
    comboOversampling.setBounds(optX + (optW + optGap), optY, optW, optH);
    comboSafety.setBounds(optX + 2 * (optW + optGap), optY, optW, optH);
    btnSubProtect.setBounds(optX + 3 * (optW + optGap), optY, optW, optH);
    btnLowMono.setBounds(optX + 4 * (optW + optGap), optY, optW, optH);
    btnThick.setBounds(optX + 5 * (optW + optGap), optY, optW, optH);
    btnAutoGain.setBounds(optX + 6 * (optW + optGap), optY, optW, optH);

    // Three sections below the option row.
    const int ctrlX   = sidebarW;
    const int ctrlW   = getWidth() - sidebarW;
    const int bandY   = optY + optH + juce::roundToInt(6.0f * scaleY);
    const int knobTop = bandY + juce::roundToInt(18.0f * scaleY) + juce::roundToInt(4.0f * scaleY);
    const int knobH   = getHeight() - knobTop - juce::roundToInt(8.0f * scaleY);
    const int colW    = ctrlW / 3;

    auto placeKnob = [this, scaleX, scaleY](LabeledKnob& k, juce::Rectangle<int> cell)
    {
        const int lblH = juce::roundToInt(13.0f * scaleY);
        const int tbH  = juce::jmax(13, juce::roundToInt(14.0f * scaleY));
        const int tbW  = juce::jmax(60, juce::roundToInt(74.0f * scaleX));
        k.label.setFont(lookAndFeel.monoFont(juce::jmax(10.0f, 11.0f * scaleY)));
        k.label.setBounds(cell.removeFromTop(lblH));
        k.slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, tbW, tbH);
        k.slider.setBounds(cell);
    };

    auto placeLabel = [](juce::Label& lbl, juce::Rectangle<int> cell)
    {
        lbl.setBounds(cell);
    };

    const int rowGap = juce::roundToInt(4.0f * scaleY);
    const int rowH   = (knobH - rowGap) / 2;

    // Column 1: 1. CRUSH (2x2 knobs)
    {
        auto col = juce::Rectangle<int>(ctrlX, knobTop, colW, knobH).reduced(juce::roundToInt(4.0f * scaleX), 0);
        auto row1 = col.removeFromTop(rowH);
        placeKnob(knobWarm,      row1.removeFromLeft(row1.getWidth() / 2));
        placeKnob(knobHard,      row1);
        col.removeFromTop(rowGap);
        auto row2 = col;
        placeKnob(knobLpfCutoff, row2.removeFromLeft(row2.getWidth() / 2));
        placeKnob(knobLpfRes,    row2);
    }

    // Column 2: 2. DYNAMICS (Comp / Mix / Output + GR readout cell)
    {
        auto col = juce::Rectangle<int>(ctrlX + colW, knobTop, colW, knobH).reduced(juce::roundToInt(4.0f * scaleX), 0);
        auto row1 = col.removeFromTop(rowH);
        placeKnob(knobComp,   row1.removeFromLeft(row1.getWidth() / 2));
        placeKnob(knobMix,    row1);
        col.removeFromTop(rowGap);
        auto row2 = col;
        placeKnob(knobOutput, row2.removeFromLeft(row2.getWidth() / 2));
        placeLabel(lblGr,     row2);
    }

    // Column 3: 3. SUB & TONE (Sub Bypass / Input Drive / Macro + AG/Link readout)
    {
        auto col = juce::Rectangle<int>(ctrlX + colW * 2, knobTop, colW, knobH).reduced(juce::roundToInt(4.0f * scaleX), 0);
        auto row1 = col.removeFromTop(rowH);
        placeKnob(knobSubBypass, row1.removeFromLeft(row1.getWidth() / 2));
        placeKnob(knobInput,     row1);
        col.removeFromTop(rowGap);
        auto row2 = col;
        placeKnob(knobMacro,     row2.removeFromLeft(row2.getWidth() / 2));
        placeLabel(lblEffective, row2);
    }
}

void SDBlastAudioProcessorEditor::syncLinkedKnobsToMacro()
{
    auto& apvts = audioProcessor.getAPVTS();
    const int character = static_cast<int>(std::round(
        apvts.getParameter(SDBlastAudioProcessor::paramCharacter)->convertFrom0to1(
            apvts.getParameter(SDBlastAudioProcessor::paramCharacter)->getValue())));
    const float macro = apvts.getParameter(SDBlastAudioProcessor::paramMacro)->convertFrom0to1(
        apvts.getParameter(SDBlastAudioProcessor::paramMacro)->getValue());
    const sdblast::MacroTargets targets = sdblast::macroTargets(character);
    const float macroFrac = macro * 0.01f;

    auto syncParam = [&](bool linked, const juce::String& id, float targetPlain, const juce::Slider& sl)
    {
        if (!linked || sl.isMouseButtonDown())
            return;
        if (auto* p = apvts.getParameter(id))
        {
            const float current = p->convertFrom0to1(p->getValue());
            if (std::abs(current - targetPlain) > 0.05f)
                p->setValueNotifyingHost(p->convertTo0to1(targetPlain));
        }
    };

    syncParam(audioProcessor.isWarmLinked(), SDBlastAudioProcessor::paramWarmDrive,
              targets.warm * macroFrac, knobWarm.slider);
    syncParam(audioProcessor.isHardLinked(), SDBlastAudioProcessor::paramHardDrive,
              targets.hard * macroFrac, knobHard.slider);
    syncParam(audioProcessor.isCompLinked(), SDBlastAudioProcessor::paramCompAmount,
              targets.comp * macroFrac, knobComp.slider);
}

void SDBlastAudioProcessorEditor::timerCallback()
{
    visualizer.sample();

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
        const int pIdx = audioProcessor.getSavedPresetIndex();
        comboPreset.setSelectedId(pIdx >= 0 ? (pIdx + 1) : 0, juce::dontSendNotification);
        applyColours();
    }
    else if (macroNow != lastMacroSeen || charNow != lastCharacterSeen)
    {
        lastMacroSeen = macroNow;
        lastCharacterSeen = charNow;
        audioProcessor.noteMacroEdit();
        audioProcessor.setSavedPresetIndex(-1);
        comboPreset.setSelectedId(0, juce::dontSendNotification);
    }

    // Keep linked Warm / Hard / Comp knobs visually synchronized with Macro
    // so dragging an individual knob afterwards starts smoothly from the
    // current effective value without jumping.
    syncLinkedKnobsToMacro();

    // Update bypass dimming and Macro link indicators only when state changes.
    const bool bypassedNow = apvts.getRawParameterValue(SDBlastAudioProcessor::paramBypass)->load(std::memory_order_relaxed) > 0.5f;
    if (bypassedNow != lastBypassed)
    {
        lastBypassed = bypassedNow;
        const float dim = bypassedNow ? 0.50f : 1.0f;
        for (auto* k : { &knobWarm, &knobHard, &knobLpfCutoff, &knobLpfRes,
                         &knobComp, &knobMix, &knobOutput,
                         &knobSubBypass, &knobInput, &knobMacro })
        {
            k->slider.setAlpha(dim);
            k->label.setAlpha(dim);
        }
    }

    const int linkMask = (audioProcessor.isWarmLinked() ? 1 : 0)
                       | (audioProcessor.isHardLinked() ? 2 : 0)
                       | (audioProcessor.isCompLinked() ? 4 : 0);
    if (linkMask != lastLinkMask)
    {
        lastLinkMask = linkMask;
        knobWarm.label.setText((linkMask & 1) ? "WARM [M]" : "WARM", juce::dontSendNotification);
        knobHard.label.setText((linkMask & 2) ? "HARD [M]" : "HARD", juce::dontSendNotification);
        knobComp.label.setText((linkMask & 4) ? "COMP [M]" : "COMP", juce::dontSendNotification);
    }

    // Sidebar readout cache.
    const int charIdx = static_cast<int>(std::round(charNow));
    const float warmEff = audioProcessor.getEffectiveWarm();
    const float hardEff = audioProcessor.getEffectiveHard();
    const float compEff = audioProcessor.getEffectiveComp();
    if (macroNow != lastMacroVal || charIdx != lastCharacterIdx
        || warmEff != lastWarmEff || hardEff != lastHardEff || compEff != lastCompEff)
    {
        lastMacroVal = macroNow;
        lastCharacterIdx = charIdx;
        lastWarmEff = warmEff;
        lastHardEff = hardEff;
        lastCompEff = compEff;
        repaint();
    }

    const float grDbVal = audioProcessor.getGainReductionDb();
    const float outDb = audioProcessor.getOutPeakDb();
    const int grTenths = static_cast<int>(std::lround(grDbVal * 10.0f));
    const int outTenths = (outDb <= -99.0f) ? -1000 : static_cast<int>(std::lround(outDb * 10.0f));
    if (grTenths != lastGrTenths || outTenths != lastOutTenths)
    {
        lastGrTenths = grTenths;
        lastOutTenths = outTenths;
        std::ostringstream ss;
        ss << "GR -" << std::fixed << std::setprecision(1) << grDbVal << " dB\nOUT ";
        if (outTenths <= -1000)
            ss << "-inf dB";
        else
            ss << std::fixed << std::setprecision(1) << outDb << " dB";
        lblGr.setText(juce::String(ss.str()), juce::dontSendNotification);
    }

    const float agDb = audioProcessor.getAutoGainDb();
    const int agTenths = static_cast<int>(std::lround(agDb * 10.0f));
    if (agTenths != lastAgTenths || linkMask != lastEffLinkMask)
    {
        lastAgTenths = agTenths;
        lastEffLinkMask = linkMask;
        juce::String linkTag;
        if (linkMask & 1) linkTag << "W ";
        if (linkMask & 2) linkTag << "H ";
        if (linkMask & 4) linkTag << "C";
        linkTag = linkTag.trimEnd();
        if (linkTag.isEmpty()) linkTag = "MANUAL";

        std::ostringstream eff;
        eff << "AG " << (agDb >= 0.0f ? "+" : "") << std::fixed << std::setprecision(1) << agDb
            << " dB\n" << (linkMask != 0 ? "LINK: " : "") << linkTag.toStdString();
        lblEffective.setText(juce::String(eff.str()), juce::dontSendNotification);
    }
}
