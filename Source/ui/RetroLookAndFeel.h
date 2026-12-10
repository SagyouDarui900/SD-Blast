#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <BinaryData.h>
#include <array>
#include <cmath>

namespace sdblast
{

// Fixed Light / Orange palette, identical to SD-EQ. There is no theme
// switch: the visualizer-only meaning colours (postFill, grMid, grHigh,
// textDisabled) are fixed Light / Orange values and are not used by the
// basic UI parts.
struct ColorPalette
{
    juce::Colour baseBg, sidebarBg, mainAccent, subDecor, textMain, textInverted;
    juce::Colour headerBandBg, textDisabled, postFill, grMid, grHigh, borderLine;
};

inline const ColorPalette kPalette = {
    juce::Colour(0xFFFFFFFF), // baseBg
    juce::Colour(0xFFFF9800), // sidebarBg
    juce::Colour(0xFFFF8C00), // mainAccent
    juce::Colour(0xFFFFCC80), // subDecor
    juce::Colour(0xFF3B2E25), // textMain
    juce::Colour(0xFFFFFFFF), // textInverted
    juce::Colour(0xFF3B2E25), // headerBandBg
    juce::Colour(0xFF7A6A5E), // textDisabled (warm gray-brown, 5.2:1 on white)
    juce::Colour(0xFFEF6C00), // postFill (deep orange)
    juce::Colour(0xFFD99B26), // grMid (amber)
    juce::Colour(0xFFD9483B), // grHigh (crimson red)
    juce::Colour(0xFFD6D6D6)  // borderLine
};

/**
 * Y2K high-contrast opaque vector LookAndFeel, same drawing as SD-EQ:
 *  - No translucent fills or light-gray strokes
 *  - Butt-capped value arc + 9 outer dot ticks + solid center circle
 *  - Solid accent/base fills with crisp borders
 *  - Audiowide for display text, Share Tech Mono for labels and values
 */
class RetroLookAndFeel : public juce::LookAndFeel_V4
{
public:
    RetroLookAndFeel()
    {
        displayTypeface = juce::Typeface::createSystemTypefaceFor(
            BinaryData::AudiowideRegular_ttf, BinaryData::AudiowideRegular_ttfSize);
        monoTypeface = juce::Typeface::createSystemTypefaceFor(
            BinaryData::ShareTechMonoRegular_ttf, BinaryData::ShareTechMonoRegular_ttfSize);

        setColour(juce::ComboBox::backgroundColourId, kPalette.baseBg);
        setColour(juce::ComboBox::textColourId, kPalette.textMain);
        setColour(juce::ComboBox::outlineColourId, kPalette.textMain);
        setColour(juce::ComboBox::arrowColourId, kPalette.textMain);

        setColour(juce::PopupMenu::backgroundColourId, kPalette.baseBg);
        setColour(juce::PopupMenu::textColourId, kPalette.textMain);
        setColour(juce::PopupMenu::highlightedBackgroundColourId, kPalette.mainAccent);
        setColour(juce::PopupMenu::highlightedTextColourId, kPalette.textInverted);
    }

    const ColorPalette& palette() const noexcept { return kPalette; }
    const ColorPalette& getCurrentPalette() const noexcept { return kPalette; }

    juce::Font displayFont(float height) const
    {
        return juce::Font(juce::FontOptions(displayTypeface).withHeight(height));
    }

    juce::Font monoFont(float height) const
    {
        return juce::Font(juce::FontOptions(monoTypeface).withHeight(height));
    }

    juce::Font getLabelFont(juce::Label& label) override
    {
        if (dynamic_cast<juce::Slider*>(label.getParentComponent()) != nullptr)
        {
            const float h = juce::jmax(12.5f, static_cast<float>(label.getHeight()) * 0.85f);
            return monoFont(h);
        }
        return juce::LookAndFeel_V4::getLabelFont(label);
    }

    juce::Font getComboBoxFont(juce::ComboBox& box) override
    {
        return monoFont(juce::jmax(10.0f, static_cast<float>(box.getHeight()) * 0.68f));
    }

    juce::Font getPopupMenuFont() override
    {
        return monoFont(13.0f);
    }

    void drawRotarySlider(juce::Graphics& g, int x, int y, int w, int h,
                          float sliderPos, float startAngle, float endAngle, juce::Slider& s) override
    {
        const auto& p = palette();
        const bool enabled = s.isEnabled();
        const float cx = x + w * 0.5f;
        const float cy = y + h * 0.5f;
        const float r = std::min(w, h) * 0.36f;
        const float ang = startAngle + sliderPos * (endAngle - startAngle);
        // All small dimensions scale with the knob width so the dots and arcs
        // keep their proportions at any editor size.
        const float unit = w / 44.0f;
        // Dot ring radius: keep the dots inside the knob bounds.
        const float dotR = std::min(r + 4.8f * unit, std::min(w, h) * 0.5f - 2.5f * unit);
        const float dotRad = 1.5f * unit;

        for (int i = 0; i < 9; ++i)
        {
            const float da = startAngle + (endAngle - startAngle) * (i / 8.0f) - juce::MathConstants<float>::halfPi;
            const float dx = cx + std::cos(da) * dotR;
            const float dy = cy + std::sin(da) * dotR;
            g.setColour(enabled && da <= (ang - juce::MathConstants<float>::halfPi + 0.01f) ? p.mainAccent : p.borderLine);
            g.fillEllipse(dx - dotRad, dy - dotRad, dotRad * 2.0f, dotRad * 2.0f);
        }

        juce::Path bgArc, valArc;
        bgArc.addCentredArc(cx, cy, r, r, 0.0f, startAngle, endAngle, true);
        g.setColour(p.borderLine);
        g.strokePath(bgArc, juce::PathStrokeType(2.8f * unit, juce::PathStrokeType::mitered, juce::PathStrokeType::butt));

        if (enabled && sliderPos > 0.005f)
        {
            valArc.addCentredArc(cx, cy, r, r, 0.0f, startAngle, ang, true);
            g.setColour(p.mainAccent);
            g.strokePath(valArc, juce::PathStrokeType(2.8f * unit, juce::PathStrokeType::mitered, juce::PathStrokeType::butt));
        }

        const float ir = r - 3.6f * unit;
        g.setColour(p.baseBg);
        g.fillEllipse(cx - ir, cy - ir, ir * 2.0f, ir * 2.0f);
        g.setColour(enabled ? (s.isMouseOverOrDragging() ? p.mainAccent : p.textMain) : p.borderLine);
        g.drawEllipse(cx - ir, cy - ir, ir * 2.0f, ir * 2.0f, 1.5f * unit);
        g.fillEllipse(cx - 1.8f * unit, cy - 1.8f * unit, 3.6f * unit, 3.6f * unit);

        const float pa = ang - juce::MathConstants<float>::halfPi;
        g.drawLine(cx, cy, cx + std::cos(pa) * (ir - 1.5f * unit), cy + std::sin(pa) * (ir - 1.5f * unit), 1.6f * unit);
    }

    void drawButtonBackground(juce::Graphics& g, juce::Button& b, const juce::Colour&,
                              bool, bool) override
    {
        const auto& p = palette();
        auto bounds = b.getLocalBounds().toFloat().reduced(0.8f);
        const float rad = bounds.getHeight() * 0.25f;
        const bool on = b.getToggleState();
        const bool isDark = b.getProperties().getWithDefault("darkStyle", false);
        const juce::Colour accent = isDark ? p.textMain : p.mainAccent;
        const juce::Colour border = b.isEnabled() ? accent : p.borderLine;

        g.setColour(on ? border : p.baseBg);
        g.fillRoundedRectangle(bounds, rad);
        if (!on)
        {
            g.setColour(border);
            g.drawRoundedRectangle(bounds, rad, bounds.getHeight() * 0.07f);
        }
    }

    void drawButtonText(juce::Graphics& g, juce::TextButton& b, bool, bool) override
    {
        const auto& p = palette();
        const bool on = b.getToggleState();
        g.setColour(!b.isEnabled() ? p.borderLine : on ? p.textInverted : p.textMain);
        const float fs = std::max(10.0f, b.getHeight() * 0.58f);
        g.setFont(monoFont(fs));
        g.drawFittedText(b.getButtonText(), b.getLocalBounds().reduced(3, 1), juce::Justification::centred, 1);
    }

    void drawComboBox(juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox&) override
    {
        const auto& p = palette();
        auto bounds = juce::Rectangle<float>(0.8f, 0.8f, w - 1.6f, h - 1.6f);
        const float rad = h * 0.28f;
        g.setColour(p.baseBg);
        g.fillRoundedRectangle(bounds, rad);
        g.setColour(p.textMain);
        g.drawRoundedRectangle(bounds, rad, h * 0.08f);

        juce::Path arrow;
        const float ax = w - h * 0.625f, ay = h * 0.5f;
        const float ahw = h * 0.19f;
        arrow.addTriangle(ax - ahw, ay - h * 0.125f, ax + ahw, ay - h * 0.125f, ax, ay + h * 0.156f);
        g.fillPath(arrow);
    }

    void positionComboBoxText(juce::ComboBox& box, juce::Label& label) override
    {
        label.setBounds(6, 1, box.getWidth() - 22, box.getHeight() - 2);
        label.setFont(getComboBoxFont(box));
    }

private:
    juce::Typeface::Ptr displayTypeface, monoTypeface;
};

} // namespace sdblast
