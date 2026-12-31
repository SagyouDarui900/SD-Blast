#include "PluginEditor.h"
#include "StrictParse.h"
#include <cmath>

// Y2K flat high-contrast 3-band editor (800x450 base, fixed 16:9 aspect ratio,
// min 640x360, max 1600x900):
//   Band 1: Slim orange header (SD-Blast logo + v0.2.3 badge | Preset / A / B / Copy / PDC / RND / BYPASS)
//   Band 2: Full-width 3-pane visualizer (SHAPER | TONE/LPF + IN/OUT/GR | STATUS CARD)
//   Band 3: Signal-flow 3 columns (1. INPUT / SUB -> 2. CRUSH -> 3. DYNAMICS)
//           connected by dynamic 45-degree PCB traces, diode symbols, vias, and Macro link lines.
// Uses only opaque solid colours from sd::ui::kPalette (SDCommonUI.h untouched).

namespace
{
constexpr int kBaseWidth   = 800;
// Review §4.2: compressed 30 px from 480 (range 24-36 px). The knob
// cells had 48-50 px of spare height in total; after compression
// colH is 196 px and knobRow is 118 px (Col 1/2) / 110 px (Col 3),
// so the slider (104 px / 96 px) still exceeds knob width + textbox
// (70 px + 16 px / 75 px + 16 px). The bottom 20 px wiring lane and
// the 16 px bottomPad are unchanged (§4.1), so the 45-degree PCB
// bend keeps its geometry (topY and railY both move with the height).
constexpr int kBaseHeight  = 450;
constexpr int kHeaderH     = 42;
constexpr int kVisHeight   = 186;
constexpr const char* kVersionText = "v0.2.3";

std::function<double(const juce::String&)> makeStrictStandardParser(juce::Slider& slider, const char* suffix)
{
    const std::string sfx(suffix);
    return [&slider, sfx](const juce::String& text) -> double
    {
        return sdblast::parseStandardValue(text.toStdString(), sfx, slider.getValue());
    };
}

std::function<double(const juce::String&)> makeStrictFreqParser(juce::Slider& slider)
{
    return [&slider](const juce::String& text) -> double
    {
        return sdblast::parseFreqValue(text.toStdString(), slider.getValue());
    };
}
} // namespace

SDBlastAudioProcessorEditor::SDBlastAudioProcessorEditor(SDBlastAudioProcessor& p)
    : AudioProcessorEditor(p), audioProcessor(p), visualizer(p, lookAndFeel)
{
    setLookAndFeel(&lookAndFeel);

    addAndMakeVisible(visualizer);

    // Preset selector in Band 1 header bar.
    for (int i = 0; i < SDBlastAudioProcessor::getNumPresets(); ++i)
        comboPreset.addItem(SDBlastAudioProcessor::getPresetName(i), i + 1);
    comboPreset.setTextWhenNothingSelected("Custom");
    const int savedPreset = audioProcessor.getSavedPresetIndex();
    comboPreset.setSelectedId(savedPreset >= 0 ? (savedPreset + 1) : 0, juce::dontSendNotification);
    comboPreset.onChange = [this]()
    {
        const int idx = comboPreset.getSelectedId() - 1;
        if (idx >= 0)
            audioProcessor.applyPresetByIndex(idx);
    };
    addAndMakeVisible(comboPreset);

    // A / B snapshot radio group (slots live in the processor).
    btnA.setRadioGroupId(1001, juce::dontSendNotification);
    btnB.setRadioGroupId(1001, juce::dontSendNotification);
    btnA.setClickingTogglesState(true);
    btnB.setClickingTogglesState(true);
    lastAbSlot = audioProcessor.getAbActiveSlot();
    btnA.setToggleState(lastAbSlot == 0, juce::dontSendNotification);
    btnB.setToggleState(lastAbSlot == 1, juce::dontSendNotification);
    btnA.setTooltip("Switch to snapshot A");
    btnB.setTooltip("Switch to snapshot B");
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
        btnCopyAb.setButtonText(lastAbSlot == 0 ? "Copy A>B" : "Copy B>A");
        const int pIdx = audioProcessor.getSavedPresetIndex();
        comboPreset.setSelectedId(pIdx >= 0 ? (pIdx + 1) : 0, juce::dontSendNotification);
    };
    btnA.onClick = [switchAbSlot]() { switchAbSlot(0); };
    addAndMakeVisible(btnA);
    btnB.onClick = [switchAbSlot]() { switchAbSlot(1); };
    addAndMakeVisible(btnB);

    // Copy A>B / B>A button (single action)
    btnCopyAb.setButtonText(lastAbSlot == 0 ? "Copy A>B" : "Copy B>A");
    btnCopyAb.getProperties().set("singleAction", true);
    btnCopyAb.setTooltip("Copy the active snapshot to the other slot");
    btnCopyAb.onClick = [this]()
    {
        const int srcSlot = audioProcessor.getAbActiveSlot();
        const int dstSlot = (srcSlot == 0) ? 1 : 0;
        audioProcessor.storeAbSlot(srcSlot);
        audioProcessor.storeAbSlot(dstSlot);
        // Keep active slot unchanged.
        audioProcessor.recallAbSlot(srcSlot);
    };
    addAndMakeVisible(btnCopyAb);

    // PDC latency readout badge
    lblPdc.setJustificationType(juce::Justification::centred);
    lblPdc.setTooltip("Reported plugin latency compensation (samples)");
    lblPdc.setText("PDC " + juce::String(audioProcessor.getLatencySamples()), juce::dontSendNotification);
    addAndMakeVisible(lblPdc);

    btnRandomize.onClick = [this]() { randomizeCrush(); };
    btnRandomize.getProperties().set("singleAction", true);
    btnRandomize.setTooltip("Randomize Warm, Hard, LPF Cutoff, and Comp");
    addAndMakeVisible(btnRandomize);

    btnBypass.setClickingTogglesState(true);
    btnBypass.getProperties().set("darkStyle", true);
    btnBypass.setTooltip("Bypass processing (latency-aligned dry)");
    addAndMakeVisible(btnBypass);

    // Column controls
    comboCharacter.addItem("Warm", 1);
    comboCharacter.addItem("Punch", 2);
    comboCharacter.addItem("Bright", 3);
    comboCharacter.addItem("Hard", 4);
    comboCharacter.addItem("Bitcrush", 5);
    comboCharacter.addItem("Rectify", 6);
    comboCharacter.addItem("Wavefold", 7);
    comboCharacter.setTooltip("Distortion character & Macro targets");
    addAndMakeVisible(comboCharacter);

    comboOversampling.addItem("OS 1x", 1);
    comboOversampling.addItem("OS 2x", 2);
    comboOversampling.addItem("OS 4x", 3);
    comboOversampling.addItem("OS 8x", 4);
    comboOversampling.setTooltip("Oversampling factor (crush & LPF stages)");
    addAndMakeVisible(comboOversampling);

    comboSafety.addItem("Ceil Off", 1);
    comboSafety.addItem("Ceil -0.2", 2);
    comboSafety.setTooltip("Final output ceiling (-0.2 dBFS)");
    addAndMakeVisible(comboSafety);

    comboSubWarm.addItem("SubW Off", 1);
    comboSubWarm.addItem("SubW 50%", 2);
    comboSubWarm.setTooltip("Low-band Warm saturation blend when SUB is active");
    addAndMakeVisible(comboSubWarm);

    btnSubProtect.setClickingTogglesState(true);
    btnSubProtect.setTooltip("Protect frequencies below Sub Bypass from Hard/LPF/Comp");
    addAndMakeVisible(btnSubProtect);

    btnLowMono.setClickingTogglesState(true);
    btnLowMono.setTooltip("Sum frequencies below 140 Hz to mono");
    addAndMakeVisible(btnLowMono);

    btnThick.setClickingTogglesState(true);
    btnThick.setTooltip("Thicker compressor response & extra saturation density");
    addAndMakeVisible(btnThick);

    btnAutoGain.setClickingTogglesState(true);
    btnAutoGain.setTooltip("Auto-Gain RMS compensation (+/-12 dB)");
    addAndMakeVisible(btnAutoGain);

    auto pctFormatter = [](double v) { return juce::String(v, 1) + " %"; };
    auto dbFormatter = [](double v)
    {
        if (std::abs(v) < 0.05)
            v = 0.0;
        return juce::String(v >= 0.0 ? "+" : "") + juce::String(v, 1) + " dB";
    };
    auto hzFormatter = [](double v)
    {
        if (v >= 1000.0)
            return juce::String(v / 1000.0, 1) + " kHz";
        return juce::String(static_cast<int>(std::round(v))) + " Hz";
    };

    setupKnob(knobInput,     SDBlastAudioProcessor::paramInputDrive, "INPUT DRIVE", dbFormatter,  makeStrictStandardParser(knobInput.slider, "dB"));
    setupKnob(knobSubBypass, SDBlastAudioProcessor::paramSubBypass,  "SUB BYPASS",  hzFormatter,  makeStrictFreqParser(knobSubBypass.slider));
    setupKnob(knobMacro,     SDBlastAudioProcessor::paramMacro,      "MACRO",       pctFormatter, makeStrictStandardParser(knobMacro.slider, "%"));

    setupKnob(knobWarm,      SDBlastAudioProcessor::paramWarmDrive,  "WARM",        pctFormatter, makeStrictStandardParser(knobWarm.slider, "%"));
    setupKnob(knobHard,      SDBlastAudioProcessor::paramHardDrive,  "HARD",        pctFormatter, makeStrictStandardParser(knobHard.slider, "%"));
    setupKnob(knobLpfCutoff, SDBlastAudioProcessor::paramLpfCutoff,  "LPF CUTOFF",  hzFormatter,  makeStrictFreqParser(knobLpfCutoff.slider));
    setupKnob(knobLpfRes,    SDBlastAudioProcessor::paramLpfRes,     "LPF RES",     pctFormatter, makeStrictStandardParser(knobLpfRes.slider, "%"));

    setupKnob(knobComp,      SDBlastAudioProcessor::paramCompAmount, "COMP",        pctFormatter, makeStrictStandardParser(knobComp.slider, "%"));
    setupKnob(knobMix,       SDBlastAudioProcessor::paramMix,        "MIX",         pctFormatter, makeStrictStandardParser(knobMix.slider, "%"));
    setupKnob(knobOutput,    SDBlastAudioProcessor::paramOutput,     "OUTPUT",      dbFormatter,  makeStrictStandardParser(knobOutput.slider, "dB"));

    knobMacro.slider.setTooltip("Controls linked Warm [M], Hard [M], Comp [M], and pre-drive");
    knobWarm.slider.setTooltip("Soft tanh saturation ([M] = linked to Macro)");
    knobHard.slider.setTooltip("Asymmetric hard clip / character shaper ([M] = linked to Macro)");
    knobComp.slider.setTooltip("One-knob compressor ([M] = linked to Macro)");

    // Bipolar knobs: INPUT DRIVE (-24..+24 dB, centre 0.5), OUTPUT (-24..+12 dB, 0 dB at 24/36)
    knobInput.slider.getProperties().set("bipolar", true);
    knobOutput.slider.getProperties().set("bipolar", true);
    knobOutput.slider.getProperties().set("bipolarCenter", 24.0 / 36.0);

    // Macro link: do NOT unconditionally re-link or mark Custom on mouseDown
    // for Macro. The processor's APVTS listener handles link transitions
    // only when values actually change.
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
    lblGr.setText("GR 0.0 dB / OUT -inf dB", juce::dontSendNotification);
    addAndMakeVisible(lblGr);

    auto& apvts = audioProcessor.getAPVTS();
    attachCharacter = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
        apvts, SDBlastAudioProcessor::paramCharacter, comboCharacter);
    attachOversampling = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
        apvts, SDBlastAudioProcessor::paramOversampling, comboOversampling);
    attachSafety = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
        apvts, SDBlastAudioProcessor::paramSafetyCeiling, comboSafety);
    attachSubWarm = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
        apvts, SDBlastAudioProcessor::paramSubWarm, comboSubWarm);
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

    macroParam     = apvts.getParameter(SDBlastAudioProcessor::paramMacro);
    characterParam = apvts.getParameter(SDBlastAudioProcessor::paramCharacter);
    bypassRaw      = apvts.getRawParameterValue(SDBlastAudioProcessor::paramBypass);
    subProtectRaw  = apvts.getRawParameterValue(SDBlastAudioProcessor::paramSubProtect);

    applyColours();
    uiReady = true;

    setResizable(true, true);
    if (auto* boundsConstrainer = getConstrainer())
    {
        boundsConstrainer->setFixedAspectRatio(static_cast<double>(kBaseWidth) / static_cast<double>(kBaseHeight));
        boundsConstrainer->setMinimumSize(640, 360);
        boundsConstrainer->setMaximumSize(1600, 900);
    }
    setSize(kBaseWidth, kBaseHeight);
    startTimerHz(30);
}

SDBlastAudioProcessorEditor::~SDBlastAudioProcessorEditor()
{
    stopTimer();
    juce::PopupMenu::dismissAllActiveMenus();
    for (auto* sl : { &knobWarm.slider, &knobHard.slider, &knobLpfCutoff.slider, &knobLpfRes.slider,
                      &knobComp.slider, &knobMix.slider, &knobOutput.slider,
                      &knobSubBypass.slider, &knobInput.slider, &knobMacro.slider })
        sl->removeMouseListener(this);
    setLookAndFeel(nullptr);
}

void SDBlastAudioProcessorEditor::mouseUp(const juce::MouseEvent& event)
{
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
    knob.slider.setRotaryParameters(sd::ui::kKnobStartAngle, sd::ui::kKnobEndAngle, true);
    knob.slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 68, 16);
    knob.slider.setComponentID(paramId);
    addAndMakeVisible(knob.slider);
    knob.slider.addMouseListener(this, true);

    if (auto* param = audioProcessor.getAPVTS().getParameter(paramId))
    {
        const float defNorm = param->getDefaultValue();
        knob.slider.setDoubleClickReturnValue(true, param->convertFrom0to1(defNorm));
    }

    knob.attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        audioProcessor.getAPVTS(), paramId, knob.slider);

    if (textFormatter)
        knob.slider.textFromValueFunction = std::move(textFormatter);
    if (textParser)
        knob.slider.valueFromTextFunction = std::move(textParser);

    knob.slider.updateText();

    knob.label.setText(name, juce::dontSendNotification);
    knob.label.setJustificationType(juce::Justification::centred);
    knob.label.setMinimumHorizontalScale(0.70f);
    knob.label.setFont(lookAndFeel.monoFont(10.5f));
    addAndMakeVisible(knob.label);
}

void SDBlastAudioProcessorEditor::randomizeCrush()
{
    auto& apvts = audioProcessor.getAPVTS();
    auto& rnd = juce::Random::getSystemRandom();

    struct Entry { juce::RangedAudioParameter* param; float plain; };
    std::vector<Entry> entries;
    auto pushRand = [&](const juce::String& id, float plain)
    {
        if (auto* p = apvts.getParameter(id))
            entries.push_back({ p, plain });
    };

    pushRand(SDBlastAudioProcessor::paramWarmDrive, rnd.nextFloat() * 60.0f);
    pushRand(SDBlastAudioProcessor::paramHardDrive, rnd.nextFloat() * 60.0f);
    pushRand(SDBlastAudioProcessor::paramLpfCutoff, 2000.0f * std::pow(10.0f, rnd.nextFloat()));
    pushRand(SDBlastAudioProcessor::paramCompAmount, rnd.nextFloat() * 80.0f);

    audioProcessor.noteManualEdit(SDBlastAudioProcessor::paramWarmDrive);
    audioProcessor.noteManualEdit(SDBlastAudioProcessor::paramHardDrive);
    audioProcessor.noteManualEdit(SDBlastAudioProcessor::paramCompAmount);
    audioProcessor.setSavedPresetIndex(-1);
    comboPreset.setSelectedId(0, juce::dontSendNotification);

    for (const auto& e : entries)
        e.param->beginChangeGesture();
    for (const auto& e : entries)
        e.param->setValueNotifyingHost(e.param->convertTo0to1(e.plain));
    for (const auto& e : entries)
        e.param->endChangeGesture();
}

void SDBlastAudioProcessorEditor::applyColours()
{
    const auto& pal = lookAndFeel.getCurrentPalette();
    for (auto* lbl : { &knobWarm.label, &knobHard.label, &knobLpfCutoff.label, &knobLpfRes.label,
                       &knobComp.label, &knobMix.label, &knobOutput.label,
                       &knobSubBypass.label, &knobInput.label, &knobMacro.label,
                       &lblGr, &lblPdc })
    {
        lbl->setColour(juce::Label::textColourId, pal.textMain);
    }

    lblPdc.setColour(juce::Label::backgroundColourId, pal.baseBg);
    lblPdc.setColour(juce::Label::outlineColourId, pal.textMain);

    for (auto* sl : { &knobWarm.slider, &knobHard.slider, &knobLpfCutoff.slider, &knobLpfRes.slider,
                      &knobComp.slider, &knobMix.slider, &knobOutput.slider,
                      &knobSubBypass.slider, &knobInput.slider, &knobMacro.slider })
    {
        sl->setColour(juce::Slider::textBoxTextColourId, pal.textMain);
        sl->setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    }

    sendLookAndFeelChange();
    for (auto* box : { &comboPreset, &comboCharacter, &comboOversampling, &comboSafety, &comboSubWarm })
    {
        box->setColour(juce::ComboBox::textColourId, pal.textMain);
        box->setColour(juce::ComboBox::backgroundColourId, pal.baseBg);
        box->setColour(juce::ComboBox::outlineColourId, pal.textMain);
    }
    repaint();
}

void SDBlastAudioProcessorEditor::rebuildDecorPaths()
{
    decorHeaderLinePath.clear();
    decorFlow12Path.clear();
    decorFlow23Path.clear();
    decorSubBypassPath.clear();
    decorMacroWarmPath.clear();
    decorMacroHardPath.clear();
    decorMacroCompPath.clear();
    decorDiode12Path.clear();
    decorDiode23Path.clear();
    decorViasPath.clear();

    const float sc = juce::jmin(static_cast<float>(getWidth()) / static_cast<float>(kBaseWidth),
                                static_cast<float>(getHeight()) / static_cast<float>(kBaseHeight));
    const float mainW = sd::ui::strokeWidth(sd::ui::kLineMain, sc);
    const float midW  = sd::ui::strokeWidth(sd::ui::kLineMid, sc);
    const float subW  = sd::ui::strokeWidth(sd::ui::kLineSub, sc);

    // Header bottom divider (kLineMain)
    const float hy = sd::ui::snapForWidth(static_cast<float>(headerRect.getBottom()), mainW);
    decorHeaderLinePath.startNewSubPath(0.0f, hy);
    decorHeaderLinePath.lineTo(static_cast<float>(getWidth()), hy);

    if (colBounds[0].isEmpty() || colBounds[1].isEmpty() || colBounds[2].isEmpty())
        return;

    const float c0r = static_cast<float>(colBounds[0].getRight());
    const float c1l = static_cast<float>(colBounds[1].getX());
    const float c1r = static_cast<float>(colBounds[1].getRight());
    const float c2l = static_cast<float>(colBounds[2].getX());
    const float flowY = sd::ui::snapForWidth(static_cast<float>(colBounds[0].getY()) + 9.0f * sc, mainW);

    auto addRightDiode = [&](juce::Path& p, float cx, float cy)
    {
        const float half = 4.0f * sc;
        p.startNewSubPath(cx - half, cy - half);
        p.lineTo(cx - half, cy + half);
        p.lineTo(cx + half, cy);
        p.closeSubPath();
        p.startNewSubPath(cx + half, cy - half);
        p.lineTo(cx + half, cy + half);
    };

    auto addVia = [&](float cx, float cy)
    {
        const float r = 2.0f * sc;
        decorViasPath.addEllipse(cx - r, cy - r, r * 2.0f, r * 2.0f);
    };

    // Signal flow trace: 1. INPUT / SUB -> 2. CRUSH
    decorFlow12Path.startNewSubPath(c0r, flowY);
    decorFlow12Path.lineTo(c1l, flowY);
    addRightDiode(decorDiode12Path, (c0r + c1l) * 0.5f, flowY);
    addVia(c0r, flowY);
    addVia(c1l, flowY);

    // Signal flow trace: 2. CRUSH -> 3. DYNAMICS
    decorFlow23Path.startNewSubPath(c1r, flowY);
    decorFlow23Path.lineTo(c2l, flowY);
    addRightDiode(decorDiode23Path, (c1r + c2l) * 0.5f, flowY);
    addVia(c1r, flowY);
    addVia(c2l, flowY);

    // Sub-protect bypass PCB trace: exits bottom of Column 1, routes under
    // Column 2 with 45-degree bends, merges into Column 3 bottom edge.
    {
        const float sx0 = sd::ui::snapForWidth(static_cast<float>(colBounds[0].getCentreX()) - 40.0f * sc, midW);
        const float sx1 = sd::ui::snapForWidth(static_cast<float>(colBounds[2].getCentreX()) + 40.0f * sc, midW);
        const float topY = static_cast<float>(colBounds[0].getBottom());
        const float railY = sd::ui::snapForWidth(static_cast<float>(getHeight()) - 9.0f * sc, midW);
        const float bend = juce::jmax(4.0f, railY - topY);

        decorSubBypassPath.startNewSubPath(sx0, topY);
        decorSubBypassPath.lineTo(sx0 + bend, railY);
        decorSubBypassPath.lineTo(sx1 - bend, railY);
        decorSubBypassPath.lineTo(sx1, topY);
        addVia(sx0, topY);
        addVia(sx1, topY);
    }

    // Macro link PCB traces: fine lines running from MACRO knob bottom edge
    // toward WARM, HARD, and COMP knobs along a shared horizontal bus.
    {
        const float mX = sd::ui::snapForWidth(static_cast<float>(knobMacro.slider.getBounds().getCentreX()), subW);
        const float mY = static_cast<float>(knobMacro.slider.getBounds().getBottom());
        const float busY = sd::ui::snapForWidth(static_cast<float>(colBounds[1].getBottom()) - 6.0f * sc, subW);

        auto addLinkBus = [&](juce::Path& p, const juce::Slider& target)
        {
            const float tX = sd::ui::snapForWidth(static_cast<float>(target.getBounds().getCentreX()), subW);
            const float tY = static_cast<float>(target.getBounds().getBottom());
            p.startNewSubPath(mX, mY);
            p.lineTo(mX, busY);
            p.lineTo(tX, busY);
            p.lineTo(tX, tY);
        };

        addLinkBus(decorMacroWarmPath, knobWarm.slider);
        addLinkBus(decorMacroHardPath, knobHard.slider);
        addLinkBus(decorMacroCompPath, knobComp.slider);
    }
}

void SDBlastAudioProcessorEditor::paint(juce::Graphics& g)
{
    const auto& pal = lookAndFeel.getCurrentPalette();
    const float sx = static_cast<float>(getWidth()) / static_cast<float>(kBaseWidth);
    const float sy = static_cast<float>(getHeight()) / static_cast<float>(kBaseHeight);
    const float sc = juce::jmin(sx, sy);

    // 1. Main background (solid opaque baseBg)
    g.fillAll(pal.baseBg);

    // 2. Band 1: Slim orange header bar
    g.setColour(pal.sidebarBg);
    g.fillRect(headerRect);

    g.setColour(pal.textMain);
    g.strokePath(decorHeaderLinePath, sd::ui::strokeType(sd::ui::kLineMain, sc));

    // Title logo (Audiowide, dark textMain on orange)
    g.setColour(pal.textMain);
    g.setFont(lookAndFeel.displayFontPhysical(juce::jmax(14.0f, 22.0f * sc)));
    g.drawFittedText("SD-Blast",
                     juce::Rectangle<int>(juce::roundToInt(14.0f * sx), headerRect.getY(),
                                          juce::roundToInt(132.0f * sx), headerRect.getHeight()),
                     juce::Justification::centredLeft, 1, 0.85f);

    // Version badge (dark headerBandBg fill, white text)
    if (!versionBadgeRect.isEmpty())
    {
        g.setColour(pal.headerBandBg);
        g.fillRoundedRectangle(versionBadgeRect.toFloat(), 3.0f * sc);
        g.setColour(pal.textInverted);
        g.setFont(lookAndFeel.monoFontPhysical(juce::jmax(10.5f, 10.5f * sc)));
        g.drawFittedText(kVersionText, versionBadgeRect, juce::Justification::centred, 1, 0.85f);
    }

    // 3. Dynamic circuit traces & Macro link lines (behind section frames)
    const int linkMask = (audioProcessor.isWarmLinked() ? 1 : 0)
                       | (audioProcessor.isHardLinked() ? 2 : 0)
                       | (audioProcessor.isCompLinked() ? 4 : 0);
    const bool subOn = subProtectRaw != nullptr && subProtectRaw->load(std::memory_order_relaxed) > 0.5f;
    const bool crushActive = (audioProcessor.getEffectiveWarm() > 0.0f)
                          || (audioProcessor.getEffectiveHard() > 0.0f);
    const bool compActive = (audioProcessor.getEffectiveComp() > 0.0f);

    g.setColour(subOn ? pal.mainAccent : pal.borderLine);
    g.strokePath(decorSubBypassPath, sd::ui::strokeType(sd::ui::kLineMid, sc));

    g.setColour((linkMask & 1) ? pal.mainAccent : pal.borderLine);
    g.strokePath(decorMacroWarmPath, sd::ui::strokeType(sd::ui::kLineSub, sc));
    g.setColour((linkMask & 2) ? pal.mainAccent : pal.borderLine);
    g.strokePath(decorMacroHardPath, sd::ui::strokeType(sd::ui::kLineSub, sc));
    g.setColour((linkMask & 4) ? pal.mainAccent : pal.borderLine);
    g.strokePath(decorMacroCompPath, sd::ui::strokeType(sd::ui::kLineSub, sc));

    // 4. Band 3: 3 column frames + chamfered header bands
    static const char* kColTitles[3] = { "1. INPUT / SUB", "2. CRUSH", "3. DYNAMICS" };
    const float bandH = juce::jmax(16.0f, 18.0f * sy);
    const float subW = sd::ui::strokeWidth(sd::ui::kLineSub, sc);

    for (int i = 0; i < 3; ++i)
    {
        if (colBounds[i].isEmpty())
            continue;
        const auto cr = colBounds[i].toFloat();
        g.setColour(pal.borderLine);
        g.drawRect(cr, subW);

        const auto bandRect = juce::Rectangle<float>(cr.getX(), cr.getY(), cr.getWidth(), bandH);
        g.setColour(pal.headerBandBg);
        sd::ui::drawChamferedRect(g, bandRect, sd::ui::kChamfer * sc);

        g.setColour(pal.textInverted);
        g.setFont(lookAndFeel.monoFontPhysical(juce::jmax(10.5f, 10.5f * sc)));
        g.drawFittedText(kColTitles[i], bandRect.reduced(8.0f * sx, 0.0f).toNearestInt(),
                         juce::Justification::centredLeft, 1, 0.85f);
    }

    // Inter-column signal flow traces + diodes + vias
    g.setColour(crushActive ? pal.mainAccent : pal.borderLine);
    g.strokePath(decorFlow12Path, sd::ui::strokeType(sd::ui::kLineMain, sc));
    g.fillPath(decorDiode12Path);
    g.strokePath(decorDiode12Path, sd::ui::strokeType(sd::ui::kLineSub, sc));

    g.setColour(compActive ? pal.mainAccent : pal.borderLine);
    g.strokePath(decorFlow23Path, sd::ui::strokeType(sd::ui::kLineMain, sc));
    g.fillPath(decorDiode23Path);
    g.strokePath(decorDiode23Path, sd::ui::strokeType(sd::ui::kLineSub, sc));

    g.setColour(pal.textMain);
    g.fillPath(decorViasPath);

    // 5. GR / OUT readout card frame in Column 3
    if (!grCardBounds.isEmpty())
    {
        const auto card = grCardBounds.toFloat();
        g.setColour(pal.baseBg);
        g.fillRoundedRectangle(card, 3.0f * sc);
        g.setColour(pal.borderLine);
        g.drawRoundedRectangle(card, 3.0f * sc, subW);
    }
}

void SDBlastAudioProcessorEditor::resized()
{
    if (!uiReady)
        return;

    const float sx = static_cast<float>(getWidth()) / static_cast<float>(kBaseWidth);
    const float sy = static_cast<float>(getHeight()) / static_cast<float>(kBaseHeight);
    const float sc = juce::jmin(sx, sy);
    lookAndFeel.setUiScale(sc);

    // --- Band 1: Slim orange header bar ---
    const int hdrH = juce::jmax(34, juce::roundToInt(static_cast<float>(kHeaderH) * sy));
    headerRect = { 0, 0, getWidth(), hdrH };

    {
        const int vH = juce::jmax(16, juce::roundToInt(20.0f * sy));
        const int vW = juce::jmax(44, juce::roundToInt(50.0f * sx));
        versionBadgeRect = { juce::roundToInt(148.0f * sx), (hdrH - vH) / 2, vW, vH };

        const int stripH = juce::jmax(20, juce::roundToInt(24.0f * sy));
        const int stripY = (hdrH - stripH) / 2;
        const int gap = juce::roundToInt(4.0f * sx);
        int rx = getWidth() - juce::roundToInt(12.0f * sx);

        const int bypassW = juce::jmax(54, juce::roundToInt(64.0f * sx));
        const int rndW    = juce::jmax(40, juce::roundToInt(46.0f * sx));
        const int pdcW    = juce::jmax(46, juce::roundToInt(54.0f * sx));
        const int copyW   = juce::jmax(58, juce::roundToInt(68.0f * sx));
        const int abW     = juce::jmax(22, juce::roundToInt(26.0f * sx));

        rx -= bypassW; btnBypass.setBounds(rx, stripY, bypassW, stripH); rx -= gap;
        rx -= rndW;    btnRandomize.setBounds(rx, stripY, rndW, stripH); rx -= gap;
        rx -= pdcW;    lblPdc.setBounds(rx, stripY, pdcW, stripH); rx -= gap;
        rx -= copyW;   btnCopyAb.setBounds(rx, stripY, copyW, stripH); rx -= gap;
        rx -= abW;     btnB.setBounds(rx, stripY, abW, stripH); rx -= gap;
        rx -= abW;     btnA.setBounds(rx, stripY, abW, stripH); rx -= gap;

        lblPdc.setFont(lookAndFeel.monoFontPhysical(juce::jmax(10.5f, 10.5f * sc)));

        const int presetMinX = versionBadgeRect.getRight() + juce::roundToInt(16.0f * sx);
        const int presetW = juce::jlimit(96, juce::roundToInt(210.0f * sx), rx - presetMinX);
        const int presetX = rx - presetW;
        comboPreset.setBounds(presetX, stripY, presetW, stripH);
    }

    // --- Band 2: Full-width 3-pane visualizer ---
    const int visH = juce::roundToInt(static_cast<float>(kVisHeight) * sy);
    visualizer.setBounds(0, hdrH, getWidth(), visH);

    // --- Band 3: Signal-flow 3 columns ---
    const int padX = juce::roundToInt(12.0f * sx);
    const int colGap = juce::roundToInt(16.0f * sx);
    const int colTop = hdrH + visH + juce::roundToInt(6.0f * sy);
    const int colBot = getHeight() - juce::roundToInt(20.0f * sy);
    const int colH = juce::jmax(120, colBot - colTop);
    const int availW = getWidth() - padX * 2 - colGap * 2;

    const int colW0 = juce::roundToInt(static_cast<float>(availW) * (222.0f / 744.0f));
    const int colW1 = juce::roundToInt(static_cast<float>(availW) * (284.0f / 744.0f));
    const int colW2 = availW - colW0 - colW1;

    colBounds[0] = { padX, colTop, colW0, colH };
    colBounds[1] = { colBounds[0].getRight() + colGap, colTop, colW1, colH };
    colBounds[2] = { colBounds[1].getRight() + colGap, colTop, colW2, colH };

    const int bandH = juce::jmax(16, juce::roundToInt(18.0f * sy));

    auto placeKnob = [this, sx, sy, sc](LabeledKnob& k, juce::Rectangle<int> cell)
    {
        const int lblH = juce::jmax(13, juce::roundToInt(14.0f * sy));
        const int tbH  = juce::jmax(15, juce::roundToInt(16.0f * sy));
        const int tbW  = juce::jmin(cell.getWidth(), juce::jmax(52, juce::roundToInt(68.0f * sx)));
        k.label.setFont(lookAndFeel.monoFontPhysical(juce::jmax(10.5f, 10.5f * sc)));
        k.label.setBounds(cell.removeFromBottom(lblH));
        k.slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, tbW, tbH);
        k.slider.setBounds(cell);
    };

    const int ctrlRowH = juce::jmax(22, juce::roundToInt(24.0f * sy));
    const int bottomPad = juce::roundToInt(16.0f * sy);

    // Column 1: 1. INPUT / SUB
    {
        auto inner = colBounds[0].withTrimmedTop(bandH + juce::roundToInt(6.0f * sy))
                                 .withTrimmedBottom(bottomPad)
                                 .reduced(juce::roundToInt(6.0f * sx), 0);
        auto lower = inner.removeFromBottom(ctrlRowH + juce::roundToInt(8.0f * sy));
        lower = lower.withSizeKeepingCentre(lower.getWidth(), ctrlRowH);

        const int gap = juce::roundToInt(4.0f * sx);
        const int subW  = juce::roundToInt(static_cast<float>(lower.getWidth() - gap * 2) * 0.25f);
        const int monoW = juce::roundToInt(static_cast<float>(lower.getWidth() - gap * 2) * 0.28f);
        btnSubProtect.setBounds(lower.removeFromLeft(subW));
        lower.removeFromLeft(gap);
        btnLowMono.setBounds(lower.removeFromLeft(monoW));
        lower.removeFromLeft(gap);
        comboSubWarm.setBounds(lower);

        auto knobRow = inner.withTrimmedBottom(juce::roundToInt(6.0f * sy));
        const int kw = knobRow.getWidth() / 3;
        placeKnob(knobInput,     knobRow.removeFromLeft(kw));
        placeKnob(knobSubBypass, knobRow.removeFromLeft(kw));
        placeKnob(knobMacro,     knobRow);
    }

    // Column 2: 2. CRUSH
    {
        auto inner = colBounds[1].withTrimmedTop(bandH + juce::roundToInt(6.0f * sy))
                                 .withTrimmedBottom(bottomPad)
                                 .reduced(juce::roundToInt(6.0f * sx), 0);
        auto lower = inner.removeFromBottom(ctrlRowH + juce::roundToInt(8.0f * sy));
        // Review §4.2: widened from 170 px to 220 px (column inner
        // width is 272 px, so 26 px of slack remains on each side).
        // No decor path runs through this area.
        lower = lower.withSizeKeepingCentre(juce::jmin(lower.getWidth(), juce::roundToInt(220.0f * sx)), ctrlRowH);
        comboCharacter.setBounds(lower);

        auto knobRow = inner.withTrimmedBottom(juce::roundToInt(6.0f * sy));
        const int kw = knobRow.getWidth() / 4;
        placeKnob(knobWarm,      knobRow.removeFromLeft(kw));
        placeKnob(knobHard,      knobRow.removeFromLeft(kw));
        placeKnob(knobLpfCutoff, knobRow.removeFromLeft(kw));
        placeKnob(knobLpfRes,    knobRow);
    }

    // Column 3: 3. DYNAMICS
    {
        auto inner = colBounds[2].withTrimmedTop(bandH + juce::roundToInt(6.0f * sy))
                                 .withTrimmedBottom(juce::roundToInt(8.0f * sy))
                                 .reduced(juce::roundToInt(6.0f * sx), 0);
        const int cardH = juce::jmax(20, juce::roundToInt(22.0f * sy));
        const int rowGap = juce::roundToInt(4.0f * sy);
        const int optH = juce::jmax(20, juce::roundToInt(22.0f * sy));

        grCardBounds = inner.removeFromBottom(cardH);
        lblGr.setFont(lookAndFeel.monoFontPhysical(juce::jmax(10.5f, 10.5f * sc)));
        lblGr.setMinimumHorizontalScale(0.75f);
        lblGr.setBounds(grCardBounds.reduced(4, 0));

        inner.removeFromBottom(rowGap);
        auto lower = inner.removeFromBottom(optH);
        const int gap = juce::roundToInt(4.0f * sx);
        const int lw = lower.getWidth() - gap * 3;
        const int thickW = juce::roundToInt(static_cast<float>(lw) * 0.22f);
        const int agW    = juce::roundToInt(static_cast<float>(lw) * 0.14f);
        const int osW    = juce::roundToInt(static_cast<float>(lw) * 0.28f);
        btnThick.setBounds(lower.removeFromLeft(thickW));
        lower.removeFromLeft(gap);
        btnAutoGain.setBounds(lower.removeFromLeft(agW));
        lower.removeFromLeft(gap);
        comboOversampling.setBounds(lower.removeFromLeft(osW));
        lower.removeFromLeft(gap);
        comboSafety.setBounds(lower);

        auto knobRow = inner.withTrimmedBottom(juce::roundToInt(6.0f * sy));
        const int kw = knobRow.getWidth() / 3;
        placeKnob(knobComp,   knobRow.removeFromLeft(kw));
        placeKnob(knobMix,    knobRow.removeFromLeft(kw));
        placeKnob(knobOutput, knobRow);
    }

    rebuildDecorPaths();
}

void SDBlastAudioProcessorEditor::syncLinkedKnobsToMacro()
{
    const int character = static_cast<int>(std::round(
        characterParam->convertFrom0to1(characterParam->getValue())));
    const float macro = macroParam->convertFrom0to1(macroParam->getValue());
    const sdblast::MacroTargets targets = sdblast::macroTargets(character);
    const float macroFrac = macro * 0.01f;

    auto syncParam = [](bool linked, float targetPlain, juce::Slider& sl)
    {
        if (!linked || sl.isMouseButtonDown())
            return;
        sl.setValue(targetPlain, juce::dontSendNotification);
    };

    syncParam(audioProcessor.isWarmLinked(), targets.warm * macroFrac, knobWarm.slider);
    syncParam(audioProcessor.isHardLinked(), targets.hard * macroFrac, knobHard.slider);
    syncParam(audioProcessor.isCompLinked(), targets.comp * macroFrac, knobComp.slider);
}

void SDBlastAudioProcessorEditor::timerCallback()
{
    visualizer.sample();

    // Preset selector sync
    {
        const int pIdx = audioProcessor.getSavedPresetIndex();
        const int desiredId = pIdx >= 0 ? (pIdx + 1) : 0;
        if (comboPreset.getSelectedId() != desiredId)
            comboPreset.setSelectedId(desiredId, juce::dontSendNotification);
    }

    // A/B button & Copy label sync
    {
        const int curAb = audioProcessor.getAbActiveSlot();
        if (curAb != lastAbSlot)
        {
            lastAbSlot = curAb;
            btnA.setToggleState(curAb == 0, juce::dontSendNotification);
            btnB.setToggleState(curAb == 1, juce::dontSendNotification);
            btnCopyAb.setButtonText(curAb == 0 ? "Copy A>B" : "Copy B>A");
        }
    }

    // PDC latency badge sync
    {
        const int pdc = audioProcessor.getLatencySamples();
        if (pdc != lastPdcSamples)
        {
            lastPdcSamples = pdc;
            lblPdc.setText("PDC " + juce::String(pdc), juce::dontSendNotification);
        }
    }

    syncLinkedKnobsToMacro();

    // Bypass visual state
    const bool bypassedNow = bypassRaw->load(std::memory_order_relaxed) > 0.5f;
    if (bypassedNow != lastBypassed)
    {
        lastBypassed = bypassedNow;
        const auto& pal = lookAndFeel.getCurrentPalette();
        const auto textCol = bypassedNow ? pal.textDisabled : pal.textMain;
        for (auto* k : { &knobWarm, &knobHard, &knobLpfCutoff, &knobLpfRes,
                         &knobComp, &knobMix, &knobOutput,
                         &knobSubBypass, &knobInput, &knobMacro })
        {
            k->slider.getProperties().set("bypassDim", bypassedNow);
            k->slider.setColour(juce::Slider::textBoxTextColourId, textCol);
            k->label.setColour(juce::Label::textColourId, textCol);
            k->slider.repaint();
        }
    }

    // Macro link label indicators + dynamic PCB trace repaint trigger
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

    const int traceMask = linkMask
        | ((subProtectRaw != nullptr && subProtectRaw->load(std::memory_order_relaxed) > 0.5f) ? 8 : 0)
        | (((audioProcessor.getEffectiveWarm() > 0.0f) || (audioProcessor.getEffectiveHard() > 0.0f)) ? 16 : 0)
        | ((audioProcessor.getEffectiveComp() > 0.0f) ? 32 : 0);
    if (traceMask != lastTraceMask)
    {
        lastTraceMask = traceMask;
        repaint(0, headerRect.getBottom() + visualizer.getHeight(),
                getWidth(), getHeight() - (headerRect.getBottom() + visualizer.getHeight()));
    }

    // GR / OUT single-line readout
    float grDbVal = audioProcessor.getGainReductionDb();
    if (std::abs(grDbVal) < 0.05f)
        grDbVal = 0.0f;
    const float outDb = audioProcessor.getOutPeakDb();
    const int grTenths = static_cast<int>(std::lround(grDbVal * 10.0f));
    const int outTenths = (outDb <= -99.0f) ? -1000 : static_cast<int>(std::lround(outDb * 10.0f));
    if (grTenths != lastGrTenths || outTenths != lastOutTenths)
    {
        lastGrTenths = grTenths;
        lastOutTenths = outTenths;
        juce::String text = (grDbVal == 0.0f)
            ? juce::String("GR 0.0 dB / OUT ")
            : (juce::String("GR -") + juce::String(grDbVal, 1) + " dB / OUT ");
        if (outTenths <= -1000)
            text += "-inf dB";
        else
            text += juce::String(outDb, 1) + " dB";
        lblGr.setText(text, juce::dontSendNotification);
    }
}
