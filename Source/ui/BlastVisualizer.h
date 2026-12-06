#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <array>
#include <cmath>
#include <iomanip>
#include <sstream>
#include "../PluginProcessor.h"
#include "RetroLookAndFeel.h"

namespace sdblast
{

// Waveform + GR scope for the SD-Verb-style editor.
// The editor's timer calls sample() at 30 Hz; each call reads the
// processor's IN / OUT peak and GR atomics (message thread only) and
// appends one point to a 160-point ring buffer. No audio-thread FIFO
// is needed: the processor already publishes the peaks.
//
// Layout inside this component: a top strip (24 px, scaled by the
// editor) is left free for the preset / A / B / RND / BYPASS controls,
// which the editor positions over this component. The scope plot and
// the "WAVEFORM" badge are drawn below that strip.
class BlastVisualizer : public juce::Component
{
public:
    static constexpr int kScopePoints = 160;

    BlastVisualizer(SDBlastAudioProcessor& proc, RetroLookAndFeel& laf)
        : processor(proc), lookAndFeel(laf)
    {
        history.fill({ 0.0f, 0.0f, 0.0f });
        setName("visualizer");
        setOpaque(false);
    }

    void sample()
    {
        const float heldIn  = processor.consumeHeldInPeakDb();
        const float heldOut = processor.consumeHeldOutPeakDb();
        const float inDb  = (heldIn > -99.9f) ? heldIn : processor.getInPeakDb();
        const float outDb = (heldOut > -99.9f) ? heldOut : processor.getOutPeakDb();
        const float grDb  = processor.getGainReductionDb();

        history[static_cast<size_t>(writeIdx)] = { inDb, outDb, grDb };
        writeIdx = (writeIdx + 1) % kScopePoints;
        repaint();
    }

    void paint(juce::Graphics& g) override
    {
        const auto& pal = lookAndFeel.getCurrentPalette();
        const auto bounds = getLocalBounds().toFloat();

        // Header badge: WAVEFORM (top-left, below the editor's top strip
        // is not needed: the badge sits in the top strip's left part,
        // the editor's buttons occupy the right part).
        const float badgeH = 17.0f;
        const float badgeW = juce::jmin(120.0f, bounds.getWidth() * 0.4f);
        const auto badgeRect = juce::Rectangle<float>(bounds.getX() + 6.0f, bounds.getY() + 5.0f, badgeW, badgeH);
        g.setColour(pal.mainAccent);
        g.fillRoundedRectangle(badgeRect, badgeH * 0.5f);
        g.setColour(pal.textInverted);
        g.setFont(lookAndFeel.getHeavyFontOptions(9.8f));
        g.drawFittedText("WAVEFORM", badgeRect.reduced(6.0f, 0.0f).toNearestInt(),
                         juce::Justification::centred, 1, 0.85f);

        // Plot area: below the top strip, with a left gutter for dB labels.
        const float labelW = 34.0f;
        const auto plotArea = juce::Rectangle<float>(bounds.getX() + labelW, bounds.getY() + 28.0f,
                                                     bounds.getWidth() - labelW - 6.0f,
                                                     bounds.getHeight() - 28.0f - 6.0f);
        if (plotArea.getWidth() <= 4.0f || plotArea.getHeight() <= 4.0f)
            return;

        // Grid lines: 0 dB, -24 dB, -48 dB.
        g.setColour(pal.subDecor);
        const float y0db  = plotArea.getY();
        const float y24db = plotArea.getY() + plotArea.getHeight() * 0.4f;
        const float y48db = plotArea.getY() + plotArea.getHeight() * 0.8f;
        g.drawHorizontalLine(static_cast<int>(y0db),  plotArea.getX(), plotArea.getRight());
        g.drawHorizontalLine(static_cast<int>(y24db), plotArea.getX(), plotArea.getRight());
        g.drawHorizontalLine(static_cast<int>(y48db), plotArea.getX(), plotArea.getRight());

        g.setColour(pal.textMain);
        g.setFont(lookAndFeel.getNumericFontOptions(10.5f));
        g.drawText("0dB",   juce::Rectangle<float>(bounds.getX(), y0db - 6.0f,  labelW - 4.0f, 12.0f), juce::Justification::centredRight, false);
        g.drawText("-24dB", juce::Rectangle<float>(bounds.getX(), y24db - 6.0f, labelW - 4.0f, 12.0f), juce::Justification::centredRight, false);
        g.drawText("-48dB", juce::Rectangle<float>(bounds.getX(), y48db - 6.0f, labelW - 4.0f, 12.0f), juce::Justification::centredRight, false);

        auto dbToY = [&plotArea](float db) -> float
        {
            const float norm = juce::jlimit(0.0f, 1.0f, (db + 60.0f) / 60.0f);
            return plotArea.getBottom() - norm * plotArea.getHeight();
        };

        juce::Path inPath;
        juce::Path outFillPath;
        juce::Path outStrokePath;

        const float stepX = plotArea.getWidth() / static_cast<float>(kScopePoints - 1);
        inPath.startNewSubPath(plotArea.getX(), plotArea.getBottom());
        outFillPath.startNewSubPath(plotArea.getX(), plotArea.getBottom());

        float maxGr = 0.0f;
        for (int i = 0; i < kScopePoints; ++i)
        {
            const int idx = (writeIdx + i) % kScopePoints;
            const auto& pt = history[static_cast<size_t>(idx)];
            const float x = plotArea.getX() + static_cast<float>(i) * stepX;
            const float yIn  = dbToY(pt.inDb);
            const float yOut = dbToY(pt.outDb);
            maxGr = juce::jmax(maxGr, pt.grDb);

            inPath.lineTo(x, yIn);
            outFillPath.lineTo(x, yOut);
            if (i == 0)
                outStrokePath.startNewSubPath(x, yOut);
            else
                outStrokePath.lineTo(x, yOut);
        }
        inPath.lineTo(plotArea.getRight(), plotArea.getBottom());
        inPath.closeSubPath();
        outFillPath.lineTo(plotArea.getRight(), plotArea.getBottom());
        outFillPath.closeSubPath();

        // Layer 1: IN peak (opaque subDecor).
        g.setColour(pal.subDecor);
        g.fillPath(inPath);

        // Layer 2: OUT peak (opaque mainAccent + crisp contour).
        g.setColour(pal.mainAccent);
        g.fillPath(outFillPath);
        g.setColour(pal.textMain);
        g.strokePath(outStrokePath, juce::PathStrokeType(1.5f));

        // Baseline.
        g.setColour(pal.textMain);
        g.drawLine(plotArea.getX(), plotArea.getBottom(), plotArea.getRight(), plotArea.getBottom(), 1.2f);

        // GR bar at the top of the plot (0..-24 dB of reduction).
        if (maxGr > 0.05f)
        {
            const float barHeight = juce::jmax(3.0f, juce::jlimit(0.0f, 1.0f, maxGr / 24.0f) * (plotArea.getHeight() * 0.25f));
            g.setColour(pal.headerBandBg);
            g.fillRect(plotArea.getX(), plotArea.getY(), plotArea.getWidth(), barHeight);
        }

        // GR readout (top-right of the plot area).
        std::ostringstream ss;
        ss << "GR -" << std::fixed << std::setprecision(1) << maxGr << " dB";
        g.setFont(lookAndFeel.getNumericFontOptions(11.0f));
        g.setColour(maxGr > 12.0f ? pal.grHigh : (maxGr > 6.0f ? pal.grMid : pal.textMain));
        g.drawText(juce::String(ss.str()),
                   juce::Rectangle<float>(plotArea.getX(), plotArea.getY() + 2.0f, plotArea.getWidth() - 4.0f, 14.0f),
                   juce::Justification::centredRight, false);
    }

private:
    struct ScopePoint
    {
        float inDb = -100.0f;
        float outDb = -100.0f;
        float grDb = 0.0f;
    };

    SDBlastAudioProcessor& processor;
    RetroLookAndFeel& lookAndFeel;

    std::array<ScopePoint, kScopePoints> history {};
    int writeIdx = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(BlastVisualizer)
};

} // namespace sdblast
