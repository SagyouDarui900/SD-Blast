#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <array>
#include <cmath>
#include "../BlastEngine.h"
#include "../PluginProcessor.h"
#include "RetroLookAndFeel.h"

namespace sdblast
{

// Low-overhead Crush Transfer Curve + Tone/Filter Response + GR/Peak monitor.
// Paths are cached and only recomputed when parameters or component size change;
// repaint() is skipped completely while idle so resting UI CPU stays near zero.
class BlastVisualizer : public juce::Component
{
public:
    BlastVisualizer(SDBlastAudioProcessor& proc, RetroLookAndFeel& laf)
        : processor(proc), lookAndFeel(laf)
    {
        setName("visualizer");
        setOpaque(false);
        // Cache the raw parameter pointers once (review B2):
        // sample() runs at 30 Hz and used to repeat APVTS ID
        // lookups for every value. The APVTS owns the atomics
        // for the whole processor lifetime.
        auto& apvts = processor.getAPVTS();
        rawMacro      = apvts.getRawParameterValue(SDBlastAudioProcessor::paramMacro);
        rawInputDrive = apvts.getRawParameterValue(SDBlastAudioProcessor::paramInputDrive);
        rawLpfCut     = apvts.getRawParameterValue(SDBlastAudioProcessor::paramLpfCutoff);
        rawLpfRes     = apvts.getRawParameterValue(SDBlastAudioProcessor::paramLpfRes);
        rawSubBypass  = apvts.getRawParameterValue(SDBlastAudioProcessor::paramSubBypass);
        rawSubProtect = apvts.getRawParameterValue(SDBlastAudioProcessor::paramSubProtect);
        rawCharacter  = apvts.getRawParameterValue(SDBlastAudioProcessor::paramCharacter);
        rawBypass     = apvts.getRawParameterValue(SDBlastAudioProcessor::paramBypass);
        rawThick      = apvts.getRawParameterValue(SDBlastAudioProcessor::paramThick);
    }

    void sample()
    {
        const float heldIn  = processor.consumeHeldInPeakDb();
        const float heldOut = processor.consumeHeldOutPeakDb();
        const float rawIn   = (heldIn > -99.9f) ? heldIn : processor.getInPeakDb();
        const float rawOut  = (heldOut > -99.9f) ? heldOut : processor.getOutPeakDb();
        const float rawGr   = processor.getGainReductionDb();

        const float warm       = processor.getEffectiveWarm();
        const float hard       = processor.getEffectiveHard();
        const float comp       = processor.getEffectiveComp();
        const float macro      = rawMacro->load(std::memory_order_relaxed);
        const float inputDrive = rawInputDrive->load(std::memory_order_relaxed);
        const float lpfCut     = rawLpfCut->load(std::memory_order_relaxed);
        const float lpfRes     = rawLpfRes->load(std::memory_order_relaxed);
        const float subBypass  = rawSubBypass->load(std::memory_order_relaxed);
        const bool  subProt    = rawSubProtect->load(std::memory_order_relaxed) > 0.5f;
        const int   character  = static_cast<int>(std::lround(rawCharacter->load(std::memory_order_relaxed)));
        const bool bypassed   = rawBypass->load(std::memory_order_relaxed) > 0.5f;
        const bool thick      = rawThick->load(std::memory_order_relaxed) > 0.5f;
        const bool preDriveOn = processor.isWarmLinked() || processor.isHardLinked();
        const double curSr    = (processor.getSampleRate() > 0.0) ? processor.getSampleRate() : 48000.0;

        float nextIn  = (rawIn > smoothInDb)   ? rawIn  : (smoothInDb * 0.72f + rawIn * 0.28f);
        float nextOut = (rawOut > smoothOutDb) ? rawOut : (smoothOutDb * 0.72f + rawOut * 0.28f);
        float nextGr  = (rawGr > smoothGrDb)   ? rawGr  : (smoothGrDb * 0.75f + rawGr * 0.25f);
        if (nextIn < -99.0f)  nextIn = -100.0f;
        if (nextOut < -99.0f) nextOut = -100.0f;
        if (nextGr < 0.02f)   nextGr = 0.0f;

        const bool curveDirty = !cacheValid
            || warm != cachedWarm || hard != cachedHard || macro != cachedMacro
            || inputDrive != cachedInputDrive || character != cachedChar
            || thick != cachedThick || preDriveOn != cachedPreDriveOn;
        // The Character shelf is only in the audio path while
        // Warm/Hard or Comp is above zero (BlastEngine gate), so
        // those values also dirty the tone path.
        const bool toneDirty = !cacheValid
            || lpfCut != cachedLpfCut || lpfRes != cachedLpfRes
            || subBypass != cachedSubBypass || subProt != cachedSubProt
            || character != cachedChar
            || warm != cachedWarm || hard != cachedHard || comp != cachedComp
            || std::abs(curSr - cachedSr) > 0.5;
        const bool metersChanged = bypassed != cachedBypassed
            || (nextIn != smoothInDb && (nextIn <= -100.0f || std::abs(nextIn - smoothInDb) > 0.15f))
            || (nextOut != smoothOutDb && (nextOut <= -100.0f || std::abs(nextOut - smoothOutDb) > 0.15f))
            || (nextGr != smoothGrDb && (nextGr <= 0.0f || std::abs(nextGr - smoothGrDb) > 0.05f));

        smoothInDb  = nextIn;
        smoothOutDb = nextOut;
        smoothGrDb  = nextGr;

        if (!curveDirty && !toneDirty && !metersChanged)
            return;

        cachedWarm       = warm;
        cachedHard       = hard;
        cachedComp       = comp;
        cachedMacro      = macro;
        cachedInputDrive = inputDrive;
        cachedLpfCut     = lpfCut;
        cachedLpfRes     = lpfRes;
        cachedSubBypass  = subBypass;
        cachedSubProt    = subProt;
        cachedChar       = character;
        cachedBypassed   = bypassed;
        cachedThick      = thick;
        cachedPreDriveOn = preDriveOn;
        cachedSr         = curSr;

        if (curveDirty)
            curvePathDirty = true;
        if (toneDirty)
            tonePathDirty = true;
        cacheValid = true;
        repaint();
    }

    void resized() override
    {
        curvePathDirty = true;
        tonePathDirty = true;
    }

    void paint(juce::Graphics& g) override
    {
        const auto& pal = lookAndFeel.getCurrentPalette();
        const auto bounds = getLocalBounds().toFloat();

        // Base size: 800x186 (full-width band 2 below the 42 px header).
        const float sx = bounds.getWidth() / 800.0f;
        const float sy = bounds.getHeight() / 186.0f;
        const float sc = juce::jmin(sx, sy);

        const auto content = juce::Rectangle<float>(bounds.getX() + 12.0f * sx,
                                                    bounds.getY() + 8.0f * sy,
                                                    bounds.getWidth() - 24.0f * sx,
                                                    bounds.getHeight() - 16.0f * sy);
        if (content.getWidth() <= 40.0f || content.getHeight() <= 30.0f)
            return;

        const float subW = sd::ui::strokeWidth(sd::ui::kLineSub, sc);
        auto snapRectEdges = [subW](juce::Rectangle<float> r)
        {
            r.setX(sd::ui::snapForWidth(r.getX(), subW));
            r.setY(sd::ui::snapForWidth(r.getY(), subW));
            r.setRight(sd::ui::snapForWidth(r.getRight(), subW));
            r.setBottom(sd::ui::snapForWidth(r.getBottom(), subW));
            return r;
        };
        auto strokeFrame = [&g, subW](juce::Rectangle<float> r)
        {
            r = r.reduced(subW * 0.5f);
            r.setX(sd::ui::snapForWidth(r.getX(), subW));
            r.setY(sd::ui::snapForWidth(r.getY(), subW));
            r.setRight(sd::ui::snapForWidth(r.getRight(), subW));
            r.setBottom(sd::ui::snapForWidth(r.getBottom(), subW));
            juce::Path frame;
            frame.addRectangle(r);
            g.strokePath(frame, sd::ui::decorStroke(subW));
        };

        const float renderScale = juce::Component::getApproximateScaleFactorForComponent(this);
        const float hairW = 1.0f / juce::jmax(0.1f, renderScale);
        auto snapHairline = [hairW, renderScale](float v)
        {
            return sd::ui::snapForWidthScaled(v, hairW, renderScale);
        };

        // Three-pane split: SHAPER (~37%) | TONE / LPF (~49%) | STATUS CARD (~14%).
        const float gap = 8.0f * sx;
        const float statusW = std::floor(content.getWidth() * 0.13f);
        const float curveW  = std::floor(content.getWidth() * 0.37f);
        auto curveRect  = snapRectEdges(juce::Rectangle<float>(content.getX(), content.getY(),
                                                               curveW, content.getHeight()));
        auto toneRect   = snapRectEdges(juce::Rectangle<float>(curveRect.getRight() + gap, content.getY(),
                                                               content.getRight() - statusW - gap - (curveRect.getRight() + gap),
                                                               content.getHeight()));
        auto statusRect = snapRectEdges(juce::Rectangle<float>(toneRect.getRight() + gap, content.getY(),
                                                               content.getRight() - (toneRect.getRight() + gap),
                                                               content.getHeight()));

        if (curvePathDirty)
            rebuildCurvePath(curveRect);
        if (tonePathDirty)
            rebuildTonePath(toneRect);

        // Zone D: 45-degree chamfer lines across the outer band corners + vias.
        {
            const float cx0 = sd::ui::snapForWidth(content.getX(), subW);
            const float cy0 = sd::ui::snapForWidth(content.getY(), subW);
            const float cx1 = sd::ui::snapForWidth(content.getRight(), subW);
            const float cy1 = sd::ui::snapForWidth(content.getBottom(), subW);
            g.setColour(pal.borderLine);
            auto chamfer = [&](float x0, float y0, float x1, float y1, float vx, float vy)
            {
                g.drawLine(x0, y0, x1, y1, subW);
                g.fillEllipse(vx - 1.5f * sc, vy - 1.5f * sc, 3.0f * sc, 3.0f * sc);
            };
            chamfer(cx0 + 7.0f * sc, cy0, cx0, cy0 + 7.0f * sc, cx0 - 3.0f * sc, cy0 - 3.0f * sc);
            chamfer(cx1 - 7.0f * sc, cy0, cx1, cy0 + 7.0f * sc, cx1 + 3.0f * sc, cy0 - 3.0f * sc);
            chamfer(cx0 + 7.0f * sc, cy1, cx0, cy1 - 7.0f * sc, cx0 - 3.0f * sc, cy1 + 3.0f * sc);
            chamfer(cx1 - 7.0f * sc, cy1, cx1, cy1 - 7.0f * sc, cx1 + 3.0f * sc, cy1 + 3.0f * sc);
        }

        auto drawTextChip = [&](const juce::String& text, juce::Rectangle<float> rect,
                                juce::Justification just, juce::Colour textCol)
        {
            const auto f = lookAndFeel.monoFontPhysical(juce::jmax(10.5f, 10.5f * sc));
            const float tw = juce::GlyphArrangement::getStringWidth(f, text) + 4.0f * sx;
            const float th = juce::jmax(12.0f, 12.0f * sc);
            float x = rect.getX();
            if (just.testFlags(juce::Justification::right))
                x = rect.getRight() - tw;
            const float y = just.testFlags(juce::Justification::bottom)
                ? (rect.getBottom() - th)
                : just.testFlags(juce::Justification::verticallyCentred)
                    ? (rect.getCentreY() - th * 0.5f)
                    : rect.getY();
            const juce::Rectangle<float> chip(x, y, tw, th);
            g.setColour(pal.baseBg);
            g.fillRect(chip);
            g.setColour(textCol);
            g.setFont(f);
            g.drawText(text, chip, juce::Justification::centred, false);
        };

        // --- Left Pane: Waveshaper Transfer Curve ---
        {
            g.setColour(pal.subDecor);
            strokeFrame(curveRect);
            const float centreY = snapHairline(curveRect.getCentreY());
            g.drawLine(curveRect.getX(), centreY, curveRect.getRight(), centreY, hairW);
            const float centreX = snapHairline(curveRect.getCentreX());
            g.drawLine(centreX, curveRect.getY(), centreX, curveRect.getBottom(), hairW);
            g.drawLine(curveRect.getX(), curveRect.getBottom(), curveRect.getRight(), curveRect.getY(), hairW);

            g.setColour(cachedBypassed ? pal.textDisabled : pal.mainAccent);
            g.strokePath(cachedCurvePath, sd::ui::strokeType(sd::ui::kLineMain, sc));

            // Active input amplitude ball along transfer curve using cached coeffs.
            if (!cachedBypassed && smoothInDb > -60.0f)
            {
                const float inAmp = juce::jlimit(0.0f, 1.0f, std::pow(10.0f, smoothInDb / 20.0f));
                const float outAmp = juce::jlimit(-1.0f, 1.0f, evalTransfer(inAmp, cachedTransferCoeffs));
                const float bx = curveRect.getCentreX() + inAmp * (curveRect.getWidth() * 0.48f);
                const float by = curveRect.getCentreY() - outAmp * (curveRect.getHeight() * 0.46f);
                g.setColour(pal.textMain);
                g.fillEllipse(bx - 3.5f * sc, by - 3.5f * sc, 7.0f * sc, 7.0f * sc);
            }

            const auto innerCurve = curveRect.reduced(3.0f * sx, 2.0f * sy);
            drawTextChip("SHAPER", innerCurve, juce::Justification::topLeft, pal.textDisabled);
            if (std::abs(cachedInputDrive) >= 0.5f)
            {
                juce::String driveText = juce::String(cachedInputDrive > 0.0f ? "+" : "")
                    + juce::String(cachedInputDrive, 1) + " dB";
                drawTextChip(driveText, innerCurve, juce::Justification::topRight, pal.textDisabled);
            }
        }

        // --- Right Pane: Tone / Filter Response + Meters ---
        {
            const float meterBarH = meterBarHeight(sy);
            const auto plotRect = snapRectEdges(toneRect.withTrimmedBottom(meterBarH + 4.0f * sy));
            const auto meterRect = juce::Rectangle<float>(toneRect.getX(), plotRect.getBottom() + 4.0f * sy,
                                                          toneRect.getWidth(), meterBarH);

            // Horizontal 0 dB & -12 dB lines
            g.setColour(pal.subDecor);
            strokeFrame(plotRect);
            const float y0 = snapHairline(plotRect.getY() + plotRect.getHeight() * 0.25f);
            const float y12 = snapHairline(plotRect.getY() + plotRect.getHeight() * 0.625f);
            g.drawLine(plotRect.getX(), y0, plotRect.getRight(), y0, hairW);
            g.drawLine(plotRect.getX(), y12, plotRect.getRight(), y12, hairW);

            // Sub-protect vertical marker
            float subX = 0.0f;
            if (cachedSubProt)
            {
                subX = snapHairline(freqToX(cachedSubBypass, plotRect));
                g.setColour(pal.textDisabled);
                g.drawLine(subX, plotRect.getY(), subX, plotRect.getBottom(), hairW);
            }

            // Solid opaque frequency response fill & stroke (Y2K flat style)
            g.setColour(cachedBypassed ? pal.borderLine : pal.subDecor);
            g.fillPath(cachedToneFillPath);
            g.setColour(cachedBypassed ? pal.textDisabled : pal.mainAccent);
            g.strokePath(cachedToneStrokePath, sd::ui::strokeType(sd::ui::kLineMain, sc));

            // Re-stroke frame/grid ticks lightly so labels sit cleanly on top
            g.setColour(pal.subDecor);
            strokeFrame(plotRect);

            const auto innerPlot = plotRect.reduced(3.0f * sx, 2.0f * sy);
            drawTextChip("TONE / LPF", innerPlot, juce::Justification::topLeft, pal.textDisabled);
            drawTextChip("0dB", juce::Rectangle<float>(plotRect.getX(), y0 - 6.0f * sc, plotRect.getWidth() - 3.0f * sx, 12.0f * sc),
                         juce::Justification::centredRight, pal.textDisabled);
            drawTextChip("-12", juce::Rectangle<float>(plotRect.getX(), y12 - 6.0f * sc, plotRect.getWidth() - 3.0f * sx, 12.0f * sc),
                         juce::Justification::centredRight, pal.textDisabled);
            if (cachedSubProt)
            {
                const float subLabelX = juce::jlimit(innerPlot.getX(), innerPlot.getRight() - 28.0f * sx, subX + 2.0f * sx);
                drawTextChip("SUB", juce::Rectangle<float>(subLabelX, innerPlot.getY(), innerPlot.getRight() - subLabelX, innerPlot.getHeight()),
                             juce::Justification::bottomLeft, pal.textDisabled);
            }

            // Bottom strip inside center pane: IN / OUT / GR stacked horizontal bars
            const float barGap = 2.0f * sy;
            const float barH = juce::jmax(8.0f, (meterRect.getHeight() - barGap * 2.0f) / 3.0f);
            const float tagW = juce::jmax(28.0f, 30.0f * sx);
            auto drawMiniBar = [&](float by, const char* tag, float norm, juce::Colour col)
            {
                const juce::Rectangle<float> tagRect(meterRect.getX(), by, tagW, barH);
                g.setColour(cachedBypassed ? pal.textDisabled : pal.textMain);
                g.setFont(lookAndFeel.monoFontPhysical(juce::jmax(10.5f, 10.5f * sc)));
                g.drawText(tag, tagRect, juce::Justification::centredLeft, false);

                auto r = snapRectEdges(juce::Rectangle<float>(meterRect.getX() + tagW, by,
                                                              meterRect.getWidth() - tagW, barH));
                g.setColour(pal.borderLine);
                strokeFrame(r);
                const float fillW = juce::jlimit(0.0f, 1.0f, norm) * (r.getWidth() - 2.0f * subW);
                if (fillW > 0.5f)
                {
                    g.setColour(cachedBypassed ? pal.borderLine : col);
                    g.fillRect(r.getX() + subW, r.getY() + subW, fillW, r.getHeight() - 2.0f * subW);
                }
            };

            const float inNorm  = juce::jlimit(0.0f, 1.0f, (smoothInDb + 60.0f) / 60.0f);
            const float outNorm = juce::jlimit(0.0f, 1.0f, (smoothOutDb + 60.0f) / 60.0f);
            const float grNorm  = juce::jlimit(0.0f, 1.0f, smoothGrDb / 24.0f);
            drawMiniBar(meterRect.getY(), "IN", inNorm, pal.subDecor.darker(0.2f));
            drawMiniBar(meterRect.getY() + barH + barGap, "OUT", outNorm, pal.mainAccent);
            drawMiniBar(meterRect.getY() + (barH + barGap) * 2.0f, "GR", grNorm,
                        smoothGrDb > 12.0f ? pal.grHigh : pal.grMid);
        }

        // --- Right Pane: Stacked Status Card (MACRO / CHARACTER / W/H/C) ---
        {
            static const char* kCharacterNames[7] = { "Warm", "Punch", "Bright", "Hard", "Bitcrush", "Rectify", "Wavefold" };
            g.setColour(pal.baseBg);
            g.fillRect(statusRect);
            g.setColour(pal.borderLine);
            strokeFrame(statusRect);

            const auto inner = statusRect.reduced(5.0f * sx, 6.0f * sy);
            const float labelH = juce::jmax(12.0f, 13.0f * sy);
            const float valH   = juce::jmax(16.0f, 18.0f * sy);
            const float smallFont = juce::jmax(10.5f, 10.5f * sc);
            const float midFont   = juce::jmax(10.5f, 12.5f * sc);
            const auto mainTextCol = cachedBypassed ? pal.textDisabled : pal.textMain;

            float cy = inner.getY() + 4.0f * sy;
            // MACRO
            g.setColour(pal.textDisabled);
            g.setFont(lookAndFeel.monoFontPhysical(smallFont));
            g.drawFittedText("MACRO", juce::Rectangle<float>(inner.getX(), cy, inner.getWidth(), labelH).toNearestInt(),
                             juce::Justification::centred, 1, 0.85f);
            cy += labelH;
            g.setColour(mainTextCol);
            g.setFont(lookAndFeel.monoFontPhysical(midFont));
            g.drawFittedText(juce::String(static_cast<int>(std::lround(cachedMacro))) + "%",
                             juce::Rectangle<float>(inner.getX(), cy, inner.getWidth(), valH).toNearestInt(),
                             juce::Justification::centred, 1, 0.85f);
            cy += valH + 4.0f * sy;

            // Divider
            g.setColour(pal.borderLine);
            g.drawLine(inner.getX(), snapHairline(cy), inner.getRight(), snapHairline(cy), hairW);
            cy += 6.0f * sy;

            // CHARACTER
            g.setColour(pal.textDisabled);
            g.setFont(lookAndFeel.monoFontPhysical(smallFont));
            g.drawFittedText("CHARACTER", juce::Rectangle<float>(inner.getX(), cy, inner.getWidth(), labelH).toNearestInt(),
                             juce::Justification::centred, 1, 0.85f);
            cy += labelH;
            g.setColour(mainTextCol);
            g.setFont(lookAndFeel.monoFontPhysical(midFont));
            g.drawFittedText(kCharacterNames[juce::jlimit(0, 6, cachedChar)],
                             juce::Rectangle<float>(inner.getX(), cy, inner.getWidth(), valH).toNearestInt(),
                             juce::Justification::centred, 1, 0.80f);
            cy += valH + 4.0f * sy;

            // Divider
            g.setColour(pal.borderLine);
            g.drawLine(inner.getX(), snapHairline(cy), inner.getRight(), snapHairline(cy), hairW);
            cy += 6.0f * sy;

            // W / H / C compact 3-line effective readout
            g.setColour(mainTextCol);
            g.setFont(lookAndFeel.monoFontPhysical(smallFont));
            const float effLineH = juce::jmax(13.0f, (inner.getBottom() - cy) / 3.0f);
            auto drawEff = [&](const juce::String& s)
            {
                g.drawFittedText(s, juce::Rectangle<float>(inner.getX(), cy, inner.getWidth(), effLineH).toNearestInt(),
                                 juce::Justification::centred, 1, 0.85f);
                cy += effLineH;
            };
            drawEff("W" + juce::String(static_cast<int>(std::lround(cachedWarm))) + "%");
            drawEff("H" + juce::String(static_cast<int>(std::lround(cachedHard))) + "%");
            drawEff("C" + juce::String(static_cast<int>(std::lround(cachedComp))) + "%");
        }
    }

private:
    // IN / OUT / GR mini-bar height (review B5): 14 px at base
    // size with a 16 px floor, so the floored 10.5 px tag font
    // keeps vertical margin at the minimum window size (the bar
    // was 10.5 px tall there, exactly the font height). paint()
    // and rebuildTonePath() share this so the cached tone path
    // stays aligned with the stroked frame.
    static float meterBarHeight(float sy) noexcept
    {
        return juce::jmax(34.0f, 38.0f * sy);
    }

    // Loop-invariant crush constants for evalTransfer(): the
    // input gain, Macro pre-drive and Hard clip limits depend
    // only on the cached parameter values, not on the input x,
    // so rebuildCurvePath() computes them once instead of once
    // per point (45x std::pow -> 2x).
    struct TransferCoeffs
    {
        float inGain = 1.0f;
        float preDrive = 1.0f;
        float warmW = 0.0f;
        float hardW = 0.0f;
        float driveSum = 0.0f;
        // Hard-path shaper (see hardShaperForCharacter) and the
        // character gain (1.2 for Hard, 1.0 otherwise). The
        // transfer curve is drawn through the engine's shaper
        // (hardShapeMode), so it cannot drift from the audio path.
        int hardShaper = 0;
        float charGain = 1.0f;
    };

    TransferCoeffs transferCoeffs() const noexcept
    {
        TransferCoeffs c;
        c.inGain = std::pow(10.0f, cachedInputDrive / 20.0f);
        const float macroFrac = cachedPreDriveOn ? (cachedMacro * 0.01f) : 0.0f;
        c.preDrive = std::pow(10.0f, (12.0f * macroFrac * macroFrac * macroFrac) / 20.0f);
        c.warmW = cachedWarm * 0.01f;
        c.hardW = cachedHard * 0.01f;
        c.driveSum = c.warmW + c.hardW;
        c.hardShaper = sdblast::hardShaperForCharacter(cachedChar);
        c.charGain = (cachedChar == 3) ? 1.2f : 1.0f;
        return c;
    }

    float evalTransfer(float x, const TransferCoeffs& c) const noexcept
    {
        const float driveIn = x * c.inGain * c.preDrive;
        float out = x * c.inGain;
        if (c.driveSum > 0.0f)
        {
            const float w = (c.warmW > 0.0f) ? BlastEngine::warmShape(driveIn, c.warmW, cachedChar) : out;
            const float h = (c.hardW > 0.0f) ? BlastEngine::hardShapeMode(driveIn, c.hardW, c.hardShaper, c.charGain) : out;

            if (c.driveSum <= 1.0f)
                out = (1.0f - c.driveSum) * out + c.warmW * w + c.hardW * h;
            else
                out = (c.warmW * w + c.hardW * h) / c.driveSum;
        }
        if (cachedThick)
            out = (out * 1.18f) / (1.0f + 0.18f * std::abs(out));
        return out;
    }

    void rebuildCurvePath(const juce::Rectangle<float>& r)
    {
        cachedCurvePath.clear();
        constexpr int kPts = 45;
        cachedTransferCoeffs = transferCoeffs();
        for (int i = 0; i < kPts; ++i)
        {
            const float xNorm = -1.0f + 2.0f * static_cast<float>(i) / static_cast<float>(kPts - 1);
            const float yNorm = juce::jlimit(-1.05f, 1.05f, evalTransfer(xNorm, cachedTransferCoeffs));
            const float px = r.getCentreX() + xNorm * (r.getWidth() * 0.48f);
            const float py = r.getCentreY() - yNorm * (r.getHeight() * 0.46f);
            if (i == 0)
                cachedCurvePath.startNewSubPath(px, py);
            else
                cachedCurvePath.lineTo(px, py);
        }
        curvePathDirty = false;
    }

    static float freqToX(float freqHz, const juce::Rectangle<float>& plotRect) noexcept
    {
        const float fMin = 40.0f, fMax = 20000.0f;
        const float t = std::log(juce::jlimit(fMin, fMax, freqHz) / fMin) / std::log(fMax / fMin);
        return plotRect.getX() + t * plotRect.getWidth();
    }

    struct BiquadMag
    {
        float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
        float magAt(double freqHz, double sr) const noexcept
        {
            const double w = 2.0 * 3.141592653589793 * freqHz / sr;
            const double c1 = std::cos(w), s1 = std::sin(w);
            const double c2 = std::cos(2.0 * w), s2 = std::sin(2.0 * w);
            const double numRe = b0 + b1 * c1 + b2 * c2;
            const double numIm = -b1 * s1 - b2 * s2;
            const double denRe = 1.0 + a1 * c1 + a2 * c2;
            const double denIm = -a1 * s1 - a2 * s2;
            const double denMag2 = std::max(1e-12, denRe * denRe + denIm * denIm);
            return static_cast<float>(std::sqrt((numRe * numRe + numIm * numIm) / denMag2));
        }
    };

    void rebuildTonePath(const juce::Rectangle<float>& toneRect)
    {
        // Same trim as paint(): meterBarHeight(sy) + 4 * sy gap,
        // with sy from the visualizer height (base 186).
        const float sy = static_cast<float>(getHeight()) / 186.0f;
        const float sc = juce::jmin(static_cast<float>(getWidth()) / 800.0f, sy);
        const float subW = sd::ui::strokeWidth(sd::ui::kLineSub, sc);
        auto plotRect = toneRect.withTrimmedBottom(meterBarHeight(sy) + 4.0f * sy);
        // Same edge snapping as paint(), so the cached path aligns
        // with the stroked frame.
        plotRect.setX(sd::ui::snapForWidth(plotRect.getX(), subW));
        plotRect.setY(sd::ui::snapForWidth(plotRect.getY(), subW));
        plotRect.setRight(sd::ui::snapForWidth(plotRect.getRight(), subW));
        plotRect.setBottom(sd::ui::snapForWidth(plotRect.getBottom(), subW));
        cachedToneStrokePath.clear();
        cachedToneFillPath.clear();
        if (plotRect.getWidth() <= 4.0f || plotRect.getHeight() <= 4.0f)
            return;

        const double kVisSr = cachedSr;
        const float res = cachedLpfRes * 0.01f;
        const float q = 0.70710678f + res * res * 7.3f;
        const bool lpfBypass = (cachedLpfCut >= 20000.0f && cachedLpfRes <= 0.0f);

        BiquadMag lpf {};
        if (!lpfBypass)
        {
            const double safeCut = std::clamp(static_cast<double>(cachedLpfCut), 1.0, kVisSr * 0.49);
            const double w0 = 2.0 * 3.141592653589793 * safeCut / kVisSr;
            const double alpha = std::sin(w0) / (2.0 * static_cast<double>(q));
            const double cosw = std::cos(w0);
            const double a0 = 1.0 + alpha;
            lpf.b0 = static_cast<float>((1.0 - cosw) / 2.0 / a0);
            lpf.b1 = static_cast<float>((1.0 - cosw) / a0);
            lpf.b2 = lpf.b0;
            lpf.a1 = static_cast<float>(-2.0 * cosw / a0);
            lpf.a2 = static_cast<float>((1.0 - alpha) / a0);
        }

        BiquadMag shelf {};
        float charFreq = 3000.0f, charGainDb = 0.0f;
        // Shared table with the engine (see charShelf()): the drawn
        // curve cannot drift from the audio path.
        sdblast::charShelf(cachedChar, charFreq, charGainDb);
        // Same gate as BlastEngine: the shelf only shapes the audio
        // while Warm/Hard drive or Comp is above zero, so it is
        // only drawn then (Warm=0, Hard=0, Comp=0, Bright is flat).
        const bool shelfActive = charGainDb != 0.0f
            && ((cachedWarm + cachedHard) > 0.0f || cachedComp > 0.0f);
        if (shelfActive)
        {
            const double A = std::pow(10.0, static_cast<double>(charGainDb) / 40.0);
            const double w0 = 2.0 * 3.141592653589793 * static_cast<double>(charFreq) / kVisSr;
            const double cosw = std::cos(w0), sinw = std::sin(w0);
            const double alpha = sinw / 1.4142135623730951;
            const double twoSqrtAAlpha = 2.0 * std::sqrt(A) * alpha;
            const double a0 = (A + 1.0) - (A - 1.0) * cosw + twoSqrtAAlpha;
            shelf.b0 = static_cast<float>(A * ((A + 1.0) + (A - 1.0) * cosw + twoSqrtAAlpha) / a0);
            shelf.b1 = static_cast<float>(-2.0 * A * ((A - 1.0) + (A + 1.0) * cosw) / a0);
            shelf.b2 = static_cast<float>(A * ((A + 1.0) + (A - 1.0) * cosw - twoSqrtAAlpha) / a0);
            shelf.a1 = static_cast<float>(2.0 * ((A - 1.0) - (A + 1.0) * cosw) / a0);
            shelf.a2 = static_cast<float>(((A + 1.0) - (A - 1.0) * cosw - twoSqrtAAlpha) / a0);
        }

        // Map +8 dB (top) .. -24 dB (bottom) -> 0 dB sits at 25% from top.
        auto dbToY = [&plotRect](float db) -> float
        {
            const float norm = juce::jlimit(0.0f, 1.0f, (db + 24.0f) / 32.0f);
            return plotRect.getBottom() - norm * plotRect.getHeight();
        };

        constexpr int kPts = 48;
        const double logRatio = std::log(20000.0 / 40.0);
        cachedToneFillPath.startNewSubPath(plotRect.getX(), plotRect.getBottom());
        for (int i = 0; i < kPts; ++i)
        {
            const double freq = 40.0 * std::exp(logRatio * static_cast<double>(i) / static_cast<double>(kPts - 1));
            float mag = 1.0f;
            if (!lpfBypass)
                mag *= lpf.magAt(freq, kVisSr);
            if (shelfActive)
                mag *= shelf.magAt(freq, kVisSr);
            const float db = 20.0f * std::log10(std::max(1e-4f, mag));
            const float px = plotRect.getX() + (static_cast<float>(i) / static_cast<float>(kPts - 1)) * plotRect.getWidth();
            const float py = dbToY(db);

            if (i == 0)
                cachedToneStrokePath.startNewSubPath(px, py);
            else
                cachedToneStrokePath.lineTo(px, py);
            cachedToneFillPath.lineTo(px, py);
        }
        cachedToneFillPath.lineTo(plotRect.getRight(), plotRect.getBottom());
        cachedToneFillPath.closeSubPath();
        tonePathDirty = false;
    }

    SDBlastAudioProcessor& processor;
    RetroLookAndFeel& lookAndFeel;

    // Raw parameter pointers cached in the constructor (B2).
    std::atomic<float>* rawMacro = nullptr;
    std::atomic<float>* rawInputDrive = nullptr;
    std::atomic<float>* rawLpfCut = nullptr;
    std::atomic<float>* rawLpfRes = nullptr;
    std::atomic<float>* rawSubBypass = nullptr;
    std::atomic<float>* rawSubProtect = nullptr;
    std::atomic<float>* rawCharacter = nullptr;
    std::atomic<float>* rawBypass = nullptr;
    std::atomic<float>* rawThick = nullptr;

    float smoothInDb = -100.0f;
    float smoothOutDb = -100.0f;
    float smoothGrDb = 0.0f;

    bool cacheValid = false;
    bool curvePathDirty = true;
    bool tonePathDirty = true;
    float cachedWarm = 0.0f, cachedHard = 0.0f, cachedComp = 0.0f, cachedMacro = 0.0f, cachedInputDrive = 0.0f;
    float cachedLpfCut = 20000.0f, cachedLpfRes = 0.0f, cachedSubBypass = 90.0f;
    bool cachedSubProt = true, cachedBypassed = false, cachedThick = false, cachedPreDriveOn = false;
    int cachedChar = 0;
    double cachedSr = 48000.0;
    TransferCoeffs cachedTransferCoeffs;

    juce::Path cachedCurvePath;
    juce::Path cachedToneStrokePath;
    juce::Path cachedToneFillPath;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(BlastVisualizer)
};

} // namespace sdblast
