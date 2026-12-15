#include "PluginEditor.h"
#include <cmath>
#include <iomanip>
#include <sstream>

// SD-Verb-style editor: 720x500, fixed aspect ratio, 164 px left
// sidebar with honeycomb decor, rotary knobs (RetroSlider) in three
// sections, waveform + GR visualizer on top. The DSP, parameters,
// Macro link behaviour and presets are unchanged from the bar-slider
// editor. The palette, decoration helpers and knob drawing come
// from the shared SDCommonUI.h (sd::ui); there is no theme switch.

namespace
{
constexpr int kBaseWidth  = 720;
constexpr int kBaseHeight = 500;
constexpr int kVisHeight  = 158;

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
            audioProcessor.applyPresetByIndex(idx);
            audioProcessor.setSavedPresetIndex(idx);
        }
    };
    addAndMakeVisible(comboPreset);

    // A/B slots live in the processor (SD-Verb pattern) and survive
    // the editor being closed. Only the non-active button switches:
    // the current state is stored into the active slot first, then
    // the other slot is recalled. Pressing the active button does
    // nothing (it used to swap, overwriting the other slot).
    btnA.setClickingTogglesState(true);
    btnB.setClickingTogglesState(true);
    lastAbSlot = audioProcessor.getAbActiveSlot();
    btnA.setToggleState(lastAbSlot == 0, juce::dontSendNotification);
    btnB.setToggleState(lastAbSlot == 1, juce::dontSendNotification);
    auto switchAbSlot = [this](int slot)
    {
        if (audioProcessor.getAbActiveSlot() == slot)
        {
            btnA.setToggleState(slot == 0, juce::dontSendNotification);
            btnB.setToggleState(slot == 1, juce::dontSendNotification);
            return;
        }
        audioProcessor.storeAbSlot(audioProcessor.getAbActiveSlot());
        audioProcessor.recallAbSlot(slot);
        lastAbSlot = audioProcessor.getAbActiveSlot();
        btnA.setToggleState(lastAbSlot == 0, juce::dontSendNotification);
        btnB.setToggleState(lastAbSlot == 1, juce::dontSendNotification);
        audioProcessor.setSavedPresetIndex(-1);
        comboPreset.setSelectedId(0, juce::dontSendNotification);
    };
    btnA.onClick = [switchAbSlot]() { switchAbSlot(0); };
    addAndMakeVisible(btnA);
    btnB.onClick = [switchAbSlot]() { switchAbSlot(1); };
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
        if (std::abs(v) < 0.05)
            v = 0.0; // avoid "-0.0 dB"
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

    // Bipolar knobs draw their arc/dots from the 0 dB position:
    // INPUT DRIVE is symmetric (-24..+24 dB, centre 0.5), OUTPUT
    // is asymmetric (-24..+12 dB, 0 dB at 24/36 of the sweep).
    knobInput.slider.getProperties().set("bipolar", true);
    knobOutput.slider.getProperties().set("bipolar", true);
    knobOutput.slider.getProperties().set("bipolarCenter", 24.0 / 36.0);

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

    lastStateRestoreSeen = audioProcessor.getStateRestoreCount();
    lastMacroVal = apvts.getParameter(SDBlastAudioProcessor::paramMacro)->convertFrom0to1(
        apvts.getParameter(SDBlastAudioProcessor::paramMacro)->getValue());
    lastCharacterIdx = static_cast<int>(std::round(
        apvts.getParameter(SDBlastAudioProcessor::paramCharacter)->convertFrom0to1(
            apvts.getParameter(SDBlastAudioProcessor::paramCharacter)->getValue())));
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

void SDBlastAudioProcessorEditor::mouseUp(const juce::MouseEvent& event)
{
    // Right-click on a knob opens the host's parameter context menu
    // (the editor is registered as a mouse listener on every knob
    // slider; the slider itself suppresses the drag on popup clicks).
    // Same pattern as SD-Tune / SD-Duck: clicks on the slider's text
    // box label are skipped so the text box keeps its own
    // right-click behaviour.
    if (!event.mods.isPopupMenu() || event.eventComponent == nullptr)
        return;
    if (dynamic_cast<juce::Label*>(event.eventComponent) != nullptr)
        return;

    juce::String paramId = event.eventComponent->getComponentID();
    if (paramId.isEmpty())
    {
        if (auto* parentSlider = event.eventComponent->findParentComponentOfClass<sdblast::RetroSlider>())
            paramId = parentSlider->getComponentID();
    }

    if (paramId.isEmpty())
        return;

    if (auto* param = audioProcessor.getAPVTS().getParameter(paramId))
    {
        if (auto* hostCtx = getHostContext())
        {
            if (auto menu = hostCtx->getContextMenuForParameter(param))
                menu->getEquivalentPopupMenu().showMenuAsync(
                    juce::PopupMenu::Options().withParentComponent(this));
        }
    }
}

void SDBlastAudioProcessorEditor::setupKnob(LabeledKnob& knob, const juce::String& paramId, const juce::String& name,
                                            std::function<juce::String(double)> textFormatter,
                                            std::function<double(const juce::String&)> textParser)
{
    knob.slider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    // 270-degree sweep, matching sd::ui::drawKnob (was the JUCE
    // default 288 degrees; the drag sensitivity scales with the
    // sweep, 270/288).
    knob.slider.setRotaryParameters(sd::ui::kKnobStartAngle, sd::ui::kKnobEndAngle, true);
    knob.slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 74, 16);
    knob.slider.setComponentID(paramId);
    addAndMakeVisible(knob.slider);
    // Right-click host parameter menu is opened from the editor's
    // mouseUp(), same as SD-Tune / SD-Duck.
    knob.slider.addMouseListener(this, true);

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
    decorDarkFillPath.clear();
    decorLightFillPath.clear();
    decorSubFillPath.clear();
    decorMainStrokePath.clear();
    decorMidStrokePath.clear();
    decorAuxStrokePath.clear();

    // Uniform scale only: mixing scaleX/scaleY distorts 45-degree
    // runs and hexagon proportions. Coordinates below are in
    // base-resolution (720x500) pixels, multiplied by sc.
    const float sc = juce::jmin(static_cast<float>(getWidth()) / static_cast<float>(kBaseWidth),
                                static_cast<float>(getHeight()) / static_cast<float>(kBaseHeight));
    auto S = [sc](float v) { return v * sc; };

    // Stroke widths this path set is drawn with (paint() uses the
    // same values); snap parity is chosen from these actual scaled
    // widths via snapForWidth.
    const float mainW = sd::ui::strokeWidth(sd::ui::kLineMain, sc);
    const float midW  = sd::ui::strokeWidth(sd::ui::kLineMid, sc);
    const float subW  = sd::ui::strokeWidth(sd::ui::kLineSub, sc);

    // --- Zone A: honeycomb accent + two parallel 45-degree lines with
    // a diode symbol (triangle + bar) in series on each vertical run
    // and a terminal pad at the end of the main run. The main line is
    // kLineMain, the auxiliary line kLineSub, spaced 3.5 px apart
    // with kTan22_5 vertex shifts. The spec tag ends at x = 140; the
    // nearest diode edge is at x = 150.5, 10.5 px clear of the tag.
    {
        sd::ui::addHexagon(decorSubFillPath, S(140.0f), S(26.0f), S(10.0f));
        sd::ui::addHexagon(decorAuxStrokePath, S(140.0f), S(26.0f), S(10.0f));
        sd::ui::addHexagon(decorAuxStrokePath, S(140.0f), S(26.0f), S(6.0f));
        sd::ui::addHexagon(decorAuxStrokePath, S(124.0f), S(18.0f), S(5.5f));

        // Main line: horizontal y = 8, 45-degree bend, vertical
        // x = 157. The horizontal run Y and the vertical run X are
        // snapped with snapForWidth; the bend endpoint takes the
        // snapped X and a Y derived from the snapped run, so the
        // diagonal keeps dx == dy (rise 8 px).
        const float mainY = sd::ui::snapForWidth(S(8.0f), mainW);
        const float mainX = sd::ui::snapForWidth(S(157.0f), mainW);
        const float mainBendY = mainY + (mainX - S(149.0f));
        decorMainStrokePath.startNewSubPath(S(118.0f), mainY);
        decorMainStrokePath.lineTo(S(149.0f), mainY);
        decorMainStrokePath.lineTo(mainX, mainBendY);
        decorMainStrokePath.lineTo(mainX, S(124.0f));

        // Auxiliary line, offset 3.5 px inward: horizontal y = 11.5,
        // bend vertices shifted by kTan22_5 * 3.5 = 1.45, vertical
        // x = 153.5. Same snap treatment as the main line.
        const float shift = sd::ui::kTan22_5 * 3.5f;
        const float auxY = sd::ui::snapForWidth(S(11.5f), subW);
        const float auxX = sd::ui::snapForWidth(S(153.5f), subW);
        const float auxBendX0 = S(149.0f - shift);
        const float auxBendY = auxY + (auxX - auxBendX0);
        decorAuxStrokePath.startNewSubPath(S(118.0f), auxY);
        decorAuxStrokePath.lineTo(auxBendX0, auxY);
        decorAuxStrokePath.lineTo(auxX, auxBendY);
        decorAuxStrokePath.lineTo(auxX, S(124.0f));

        // Diode symbols centred on the snapped vertical runs
        // (kLineMid stroke). The horizontal bar Y coordinates are
        // snapped; the triangle apex sits on the lower bar.
        // Main run, half-width 4.5.
        const float mainBarTop = sd::ui::snapForWidth(S(42.0f), midW);
        const float mainBarBot = sd::ui::snapForWidth(S(54.0f), midW);
        decorMidStrokePath.startNewSubPath(mainX - S(4.5f), mainBarTop);
        decorMidStrokePath.lineTo(mainX + S(4.5f), mainBarTop);
        decorMidStrokePath.lineTo(mainX, mainBarBot);
        decorMidStrokePath.closeSubPath();
        decorMidStrokePath.startNewSubPath(mainX - S(4.5f), mainBarBot);
        decorMidStrokePath.lineTo(mainX + S(4.5f), mainBarBot);
        // Auxiliary run, half-width 3.0.
        const float auxBarTop = sd::ui::snapForWidth(S(64.0f), midW);
        const float auxBarBot = sd::ui::snapForWidth(S(73.0f), midW);
        decorMidStrokePath.startNewSubPath(auxX - S(3.0f), auxBarTop);
        decorMidStrokePath.lineTo(auxX + S(3.0f), auxBarTop);
        decorMidStrokePath.lineTo(auxX, auxBarBot);
        decorMidStrokePath.closeSubPath();
        decorMidStrokePath.startNewSubPath(auxX - S(3.0f), auxBarBot);
        decorMidStrokePath.lineTo(auxX + S(3.0f), auxBarBot);

        // Terminal pad at the end of the main run, via at the end of
        // the auxiliary run, both centred on the snapped runs.
        decorAuxStrokePath.addRectangle(mainX - S(4.0f), S(118.0f), S(8.0f), S(10.0f));
        decorLightFillPath.addEllipse(auxX - S(1.8f), S(124.0f - 1.8f), S(3.6f), S(3.6f));
    }

    // --- Zone B: dense 7-cell honeycomb rosette (centre 78,302,
    // R = 13, gap = 2.2, all cells headerBandBg fill with a
    // kLineMid textInverted outline), sandwiched by three parallel
    // 45-degree bracket frames above and below (main kLineMain +
    // two auxiliary kLineSub lines, 3.5 px spacing, kTan22_5
    // vertex shifts). The brackets snap their horizontal runs with
    // snapForWidth using the actual stroke width passed last.
    sd::ui::addRosette7(decorDarkFillPath, decorMidStrokePath,
                        S(78.0f), S(302.0f), S(13.0f), S(2.2f));

    // Top frame: outer run y = 246, inner run y = 260, bends at
    // x = 44..58 and x = 98..112 (run 14 = rise 14).
    sd::ui::addBracket(decorMainStrokePath, S(8.0f), S(148.0f),
                       S(44.0f), S(58.0f), S(98.0f), S(112.0f),
                       S(246.0f), S(260.0f), 0.0f, false, mainW);
    sd::ui::addBracket(decorAuxStrokePath, S(8.0f), S(148.0f),
                       S(44.0f), S(58.0f), S(98.0f), S(112.0f),
                       S(246.0f), S(260.0f), S(3.5f), false, subW);
    sd::ui::addBracket(decorAuxStrokePath, S(8.0f), S(148.0f),
                       S(44.0f), S(58.0f), S(98.0f), S(112.0f),
                       S(246.0f), S(260.0f), S(7.0f), false, subW);

    // Bottom frame: outer run y = 358, inner run y = 344.
    sd::ui::addBracket(decorMainStrokePath, S(8.0f), S(148.0f),
                       S(44.0f), S(58.0f), S(98.0f), S(112.0f),
                       S(358.0f), S(344.0f), 0.0f, true, mainW);
    sd::ui::addBracket(decorAuxStrokePath, S(8.0f), S(148.0f),
                       S(44.0f), S(58.0f), S(98.0f), S(112.0f),
                       S(358.0f), S(344.0f), S(3.5f), true, subW);
    sd::ui::addBracket(decorAuxStrokePath, S(8.0f), S(148.0f),
                       S(44.0f), S(58.0f), S(98.0f), S(112.0f),
                       S(358.0f), S(344.0f), S(7.0f), true, subW);

    // Corner gussets (double triangle frames) in the pockets at the
    // left and right ends of the frame group. The shared gusset
    // takes the inner triangle's perpendicular offset (2.5 * sc
    // matches the former fixed 3.5 px inset, whose perpendicular
    // distance was about 2.47 px, and now scales with the editor).
    sd::ui::addCornerGusset(decorAuxStrokePath, S(10.0f), S(232.0f), 1.0f, -1.0f, S(16.0f), true, 2.5f * sc);
    sd::ui::addCornerGusset(decorAuxStrokePath, S(154.0f), S(392.0f), -1.0f, -1.0f, S(16.0f), true, 2.5f * sc);
}

void SDBlastAudioProcessorEditor::paint(juce::Graphics& g)
{
    const auto& pal = lookAndFeel.getCurrentPalette();
    const float scaleX = static_cast<float>(getWidth()) / static_cast<float>(kBaseWidth);
    const float scaleY = static_cast<float>(getHeight()) / static_cast<float>(kBaseHeight);
    const float scale  = juce::jmin(scaleX, scaleY);

    const float sidebarW = sd::ui::kSidebarW * scaleX;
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
        g.fillPath(decorSubFillPath);

        g.setColour(pal.headerBandBg);
        g.fillPath(decorDarkFillPath);

        g.setColour(pal.textInverted);
        g.fillPath(decorLightFillPath);
        g.strokePath(decorAuxStrokePath, sd::ui::strokeType(sd::ui::kLineSub, scale));
        g.strokePath(decorMidStrokePath, sd::ui::strokeType(sd::ui::kLineMid, scale));
        g.strokePath(decorMainStrokePath, sd::ui::strokeType(sd::ui::kLineMain, scale));

        // Stepped fade via array beside the rosette (right side).
        // Spacing is in base pixels; drawFadeVias scales it.
        sd::ui::drawFadeVias(g, 152.0f * scale, 272.0f * scale,
                             11.0f, scale, pal.textInverted);
    }

    // Sidebar boundary (SD-EQ): a textMain line with a mainAccent via
    // at each end. The line is a kLineMain-wide filled rect ending
    // at the sidebar edge; the vias stay centred on it.
    const float boundaryW = sd::ui::kLineMain * scaleX;
    const float viaX = sidebarW - boundaryW * 0.5f - 1.8f * scale;
    g.setColour(pal.textMain);
    g.fillRect(sidebarW - boundaryW, 0.0f, boundaryW, static_cast<float>(getHeight()));
    g.setColour(pal.mainAccent);
    g.fillEllipse(viaX, 2.2f * scaleY, 3.6f * scale, 3.6f * scale);
    g.fillEllipse(viaX, static_cast<float>(getHeight()) - 5.8f * scaleY, 3.6f * scale, 3.6f * scale);

    // Sidebar text: Title & sub-label. "SD-Blast" at 20 pt Audiowide
    // measures 102 px and fits the 134 px title area.
    g.setColour(pal.textInverted);
    g.setFont(lookAndFeel.displayFont(20.0f));
    g.drawFittedText("SD-Blast", juce::Rectangle<int>(juce::roundToInt(12.0f * scaleX), juce::roundToInt(11.0f * scaleY),
                                                      juce::roundToInt(sidebarW - 30.0f * scaleX), juce::roundToInt(30.0f * scaleY)),
                     juce::Justification::centredLeft, 1, 0.80f);

    g.setFont(lookAndFeel.displayFont(10.5f));
    g.drawFittedText("CRUSH & SATURATE", juce::Rectangle<int>(juce::roundToInt(12.0f * scaleX), juce::roundToInt(41.0f * scaleY),
                                                               juce::roundToInt(sidebarW - 24.0f * scaleX), juce::roundToInt(14.0f * scaleY)),
                     juce::Justification::centredLeft, 1, 0.80f);

    // Micro spec tag below the title. The tag text is shortened so it
    // fits at mono 10.5 pt (124.7 px in the 128 px tag, right edge at
    // x = 140, which keeps the Zone A diode symbols 10.5 px clear).
    g.setColour(pal.headerBandBg);
    g.fillRect(12.0f * scaleX, 57.0f * scaleY, sidebarW - 36.0f * scaleX, 13.0f * scaleY);
    g.setColour(pal.textInverted);
    g.setFont(lookAndFeel.monoFont(10.5f));
    g.drawFittedText("CRUSH // TRACK // VST3",
                     juce::Rectangle<int>(juce::roundToInt(15.0f * scaleX), juce::roundToInt(57.0f * scaleY),
                                          juce::roundToInt(sidebarW - 42.0f * scaleX), juce::roundToInt(13.0f * scaleY)),
                     juce::Justification::centredLeft, 1, 0.80f);

    // Sidebar readouts: MACRO & CHARACTER (label display 10.5 pt,
    // value display 18 pt, same hierarchy as SD-EQ).
    static const char* kCharacterNames[4] = { "Warm", "Punch", "Bright", "Hard" };
    g.setColour(pal.textInverted);
    g.setFont(lookAndFeel.displayFont(10.5f));
    g.drawText("MACRO", juce::Rectangle<float>(12.0f * scaleX, 82.0f * scaleY, sidebarW - 24.0f * scaleX, 15.0f * scaleY),
               juce::Justification::centredLeft, false);

    g.setFont(lookAndFeel.displayFont(18.0f));
    g.drawFittedText(juce::String(lastMacroVal, 1) + " %",
                     juce::Rectangle<int>(juce::roundToInt(12.0f * scaleX), juce::roundToInt(97.0f * scaleY),
                                          juce::roundToInt(sidebarW - 24.0f * scaleX), juce::roundToInt(27.0f * scaleY)),
                     juce::Justification::centredLeft, 1, 0.80f);

    g.setFont(lookAndFeel.displayFont(10.5f));
    g.drawText("CHARACTER", juce::Rectangle<float>(12.0f * scaleX, 136.0f * scaleY, sidebarW - 24.0f * scaleX, 15.0f * scaleY),
               juce::Justification::centredLeft, false);

    g.setFont(lookAndFeel.displayFont(18.0f));
    g.drawFittedText(juce::String(kCharacterNames[juce::jlimit(0, 3, lastCharacterIdx)]),
                     juce::Rectangle<int>(juce::roundToInt(12.0f * scaleX), juce::roundToInt(151.0f * scaleY),
                                          juce::roundToInt(sidebarW - 24.0f * scaleX), juce::roundToInt(27.0f * scaleY)),
                     juce::Justification::centredLeft, 1, 0.80f);

    // Effective Warm / Hard / Comp (after Macro link / unlink).
    g.setColour(pal.textInverted);
    g.setFont(lookAndFeel.monoFont(10.5f));
    std::ostringstream eff;
    eff << "W " << std::fixed << std::setprecision(0) << lastWarmEff
        << " %  H " << std::fixed << std::setprecision(0) << lastHardEff
        << " %  C " << std::fixed << std::setprecision(0) << lastCompEff << " %";
    g.drawFittedText(juce::String(eff.str()),
                     juce::Rectangle<int>(juce::roundToInt(12.0f * scaleX), juce::roundToInt(186.0f * scaleY),
                                          juce::roundToInt(sidebarW - 24.0f * scaleX), juce::roundToInt(15.0f * scaleY)),
                     juce::Justification::centredLeft, 1, 0.80f);

    // 3. Area Divider Lines (solid opaque, kLineMid thick, centred
    // on the boundary; the fillRect dimensions follow the line
    // hierarchy so the dividers match the other SD-Series models).
    const float divH = sd::ui::kLineMid * scaleY;
    const float divW = sd::ui::kLineMid * scaleX;
    g.setColour(pal.textMain);
    g.fillRect(sidebarW, visH - divH * 0.5f, static_cast<float>(getWidth()) - sidebarW, divH);

    const float ctrlX = sidebarW;
    const float ctrlW = static_cast<float>(getWidth()) - sidebarW;
    const float colW  = ctrlW / 3.0f;

    g.fillRect(ctrlX + colW - divW * 0.5f, visH, divW, static_cast<float>(getHeight()) - visH);
    g.fillRect(ctrlX + colW * 2.0f - divW * 0.5f, visH, divW, static_cast<float>(getHeight()) - visH);

    // Zone C: serial-connection trace along the visualizer bottom edge,
    // with a via at each column boundary and a terminal pad at the
    // output end (right, near the meter).
    {
        const float subW = sd::ui::strokeWidth(sd::ui::kLineSub, scale);
        const float traceY = sd::ui::snapForWidth(visH + 2.5f * scale, subW);
        const float viaD = 3.6f * scale;
        g.setColour(pal.borderLine);
        g.drawLine(sidebarW + 8.0f * scaleX, traceY, static_cast<float>(getWidth()) - 24.0f * scaleX, traceY, subW);
        for (const float vx : { sidebarW + 8.0f * scaleX, ctrlX + colW, ctrlX + colW * 2.0f,
                                static_cast<float>(getWidth()) - 24.0f * scaleX })
            g.fillEllipse(vx - viaD * 0.5f, traceY - viaD * 0.5f, viaD, viaD);
        // Terminal pad: signal-limit symbol at the output end,
        // stroked on a snapped rectangle inset by half the stroke
        // width so the outline stays inside its nominal size
        // (the former drawRect semantics).
        auto padRect = juce::Rectangle<float>(static_cast<float>(getWidth()) - 18.0f * scaleX, traceY - 2.5f * scaleY,
                                              10.0f * scaleX, 5.0f * scaleY)
                           .reduced(subW * 0.5f);
        padRect.setX(sd::ui::snapForWidth(padRect.getX(), subW));
        padRect.setY(sd::ui::snapForWidth(padRect.getY(), subW));
        padRect.setRight(sd::ui::snapForWidth(padRect.getRight(), subW));
        padRect.setBottom(sd::ui::snapForWidth(padRect.getBottom(), subW));
        juce::Path pad;
        pad.addRectangle(padRect);
        g.strokePath(pad, sd::ui::decorStroke(subW));
    }

    // 4. Y2K Section Headers, 45-degree chamfered (shared shape).
    // Band height uses the uniform scale (kHeaderBandH * scale),
    // matching resized().
    const float bandH = sd::ui::kHeaderBandH * scale;
    const float bandY = visH + 3.0f * scaleY + 24.0f * scaleY + 6.0f * scaleY;
    const char* colTitles[3] = { "1. CRUSH", "2. DYNAMICS", "3. SUB & TONE" };
    for (int i = 0; i < 3; ++i)
    {
        const auto bandRect = juce::Rectangle<float>(ctrlX + colW * static_cast<float>(i) + 4.0f * scaleX,
                                                     bandY,
                                                     colW - 8.0f * scaleX,
                                                     bandH);
        g.setColour(pal.headerBandBg);
        sd::ui::drawChamferedRect(g, bandRect, sd::ui::kChamfer * scale);

        g.setColour(pal.textInverted);
        g.setFont(lookAndFeel.displayFont(10.5f));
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
        // Full borderLine frame, same as the other SD-Series models
        // (no orange top bar).
        g.setColour(pal.borderLine);
        g.drawRoundedRectangle(card, 4.0f * scale, sd::ui::strokeWidth(sd::ui::kLineSub, scale));

        g.setColour(pal.textDisabled);
        g.setFont(lookAndFeel.displayFontPhysical(juce::jmax(9.5f, 10.0f * scaleY)));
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
    const float scale  = juce::jmin(scaleX, scaleY);
    lookAndFeel.setUiScale(scale);

    const int sidebarW = juce::roundToInt(sd::ui::kSidebarW * scaleX);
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

    // Option row: Character / OS / Ceil / SUB / MONO / THICK / AG (with
    // side margins). Widths are weighted by label length so the Ceil
    // combo shows "Ceil -0.2" in full (equal 74 px cells truncated it
    // to "Ceil -..."). Base widths sum to 520 px at scale 1.
    const int optY   = visH + juce::roundToInt(6.0f * scaleY);
    const int optH   = juce::roundToInt(24.0f * scaleY);
    const int optPad = juce::roundToInt(6.0f * scaleX);
    const int optX   = sidebarW + optPad;
    const int optGap = juce::roundToInt(4.0f * scaleX);
    const float optWeights[7] = { 84.0f, 72.0f, 108.0f, 56.0f, 64.0f, 72.0f, 64.0f };
    juce::Component* optComps[7] = { &comboCharacter, &comboOversampling, &comboSafety,
                                     &btnSubProtect, &btnLowMono, &btnThick, &btnAutoGain };
    int optCursor = optX;
    for (int i = 0; i < 7; ++i)
    {
        const int w = juce::roundToInt(optWeights[i] * scaleX);
        optComps[i]->setBounds(optCursor, optY, w, optH);
        optCursor += w + optGap;
    }

    // Three sections below the option row.
    const int ctrlX   = sidebarW;
    const int ctrlW   = getWidth() - sidebarW;
    const int bandY   = optY + optH + juce::roundToInt(6.0f * scaleY);
    // Band height matches paint(): kHeaderBandH on the uniform
    // scale, so the gap below the band stays 4 px.
    const int knobTop = bandY + juce::roundToInt(sd::ui::kHeaderBandH * scale) + juce::roundToInt(4.0f * scaleY);
    const int knobH   = getHeight() - knobTop - juce::roundToInt(8.0f * scaleY);
    const int colW    = ctrlW / 3;

    auto placeKnob = [this, scaleX, scaleY](LabeledKnob& k, juce::Rectangle<int> cell)
    {
        const int lblH = juce::roundToInt(13.0f * scaleY);
        // Value box 74x16 scaled (was 74x14). The 13 px floor is
        // kept: at the minimum window size (scaleY 0.75) the box
        // would be 12 px tall, below the 12.5 px font floor in
        // getLabelFont, and the value text could clip vertically.
        const int tbH  = juce::jmax(13, juce::roundToInt(16.0f * scaleY));
        const int tbW  = juce::jmax(60, juce::roundToInt(74.0f * scaleX));
        k.label.setFont(lookAndFeel.monoFontPhysical(juce::jmax(10.0f, 11.0f * scaleY)));
        k.label.setBounds(cell.removeFromTop(lblH));
        k.slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, tbW, tbH);
        k.slider.setBounds(cell);
    };

    auto placeLabel = [this, scaleY](juce::Label& lbl, juce::Rectangle<int> cell)
    {
        // lblGr / lblEffective fonts follow the window size like the
        // knob labels (they were fixed at the constructor's 11.5f).
        // Physical getter: the size already includes scaleY.
        lbl.setFont(lookAndFeel.monoFontPhysical(juce::jmax(10.0f, 11.5f * scaleY)));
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
                audioProcessor.writeLinkedParameterValue(id, targetPlain);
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

    // Macro link transitions are handled by the processor's APVTS
    // listener (host automation included, editor open or closed);
    // the timer only syncs the display.
    auto& apvts = audioProcessor.getAPVTS();
    const float macroNow = apvts.getParameter(SDBlastAudioProcessor::paramMacro)->convertFrom0to1(
        apvts.getParameter(SDBlastAudioProcessor::paramMacro)->getValue());
    const float charNow = apvts.getParameter(SDBlastAudioProcessor::paramCharacter)->convertFrom0to1(
        apvts.getParameter(SDBlastAudioProcessor::paramCharacter)->getValue());
    const uint64_t restoreNow = audioProcessor.getStateRestoreCount();
    if (restoreNow != lastStateRestoreSeen)
    {
        lastStateRestoreSeen = restoreNow;
        applyColours();
    }

    // Preset selector follows the processor (automation / manual
    // edits mark it Custom there).
    {
        const int pIdx = audioProcessor.getSavedPresetIndex();
        const int desiredId = pIdx >= 0 ? (pIdx + 1) : 0;
        if (comboPreset.getSelectedId() != desiredId)
            comboPreset.setSelectedId(desiredId, juce::dontSendNotification);
    }

    // A/B button highlight follows the processor's active slot.
    {
        const int curAb = audioProcessor.getAbActiveSlot();
        if (curAb != lastAbSlot)
        {
            lastAbSlot = curAb;
            btnA.setToggleState(curAb == 0, juce::dontSendNotification);
            btnB.setToggleState(curAb == 1, juce::dontSendNotification);
        }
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

    float grDbVal = audioProcessor.getGainReductionDb();
    if (std::abs(grDbVal) < 0.05f)
        grDbVal = 0.0f; // avoid "GR -0.0 dB"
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

    float agDb = audioProcessor.getAutoGainDb();
    if (std::abs(agDb) < 0.05f)
        agDb = 0.0f; // avoid "-0.0 dB"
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
