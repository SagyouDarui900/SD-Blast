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

// Shared Y2K decoration helpers (dense honeycomb rosette, parallel
// 45-degree circuit frames, corner gussets, fade vias). All geometry
// is computed in base-resolution pixels and multiplied by the uniform
// scale sc = min(scaleX, scaleY) by the caller, so 45-degree angles
// (dx == dy) and hexagon proportions survive window resizing.
namespace decor
{

// tan(22.5 deg) = sqrt(2) - 1: exact vertex shift for parallel traces
// bending between axis-aligned and 45-degree runs. Using 0.5 * off
// instead makes the diagonal spacing differ from the axis spacing.
constexpr float kTan22_5 = 0.41421356f;

// Pixel snap for axis-aligned lines: a 1.0 px line is crisp when its
// centre sits on a pixel centre (n + 0.5), a 2.0 px line when its
// centre sits on a pixel boundary (integer).
inline float snapOdd(float v)  { return std::round(v - 0.5f) + 0.5f; }
inline float snapEven(float v) { return std::round(v); }

// Flat-top regular hexagon (0 deg start, 60 deg steps).
inline void addHexagon(juce::Path& path, float cx, float cy, float radius)
{
    constexpr float kDeg60 = 1.0471975511965977f; // pi / 3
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

// Dense 7-cell rosette: one centre cell plus six neighbours on the
// exact hex lattice. Centre distance d = sqrt(3) * R + gap leaves
// only the narrow groove (gap) between cells. The same hexagons are
// added to the fill path and the outline path.
inline void addRosette7(juce::Path& fillPath, juce::Path& strokePath,
                        float cx, float cy, float radius, float gap)
{
    const float d = std::sqrt(3.0f) * radius + gap;
    const float dx = d * 0.8660254f;
    const float dy = d * 0.5f;
    const float offsets[7][2] = {
        { 0.0f, 0.0f }, { 0.0f, -d }, { 0.0f, d },
        { dx, -dy }, { dx, dy }, { -dx, -dy }, { -dx, dy }
    };
    for (const auto& o : offsets)
    {
        addHexagon(fillPath, cx + o[0], cy + o[1], radius);
        addHexagon(strokePath, cx + o[0], cy + o[1], radius);
    }
}

// One line of a parallel 45-degree bracket frame (horizontal run,
// 45-degree bend, horizontal run, 45-degree bend, horizontal run).
// off is the perpendicular spacing from the reference line; bend
// vertices shift by kTan22_5 * off so the spacing stays exact on the
// diagonal runs. downward selects the offset direction (bottom frame
// offsets down, top frame offsets up). The horizontal runs are
// pixel-snapped (evenWidth: 2.0 px line, otherwise 1.0 px line);
// yOuter and yInner shift by the same snap delta so the 45-degree
// runs keep dx == dy.
inline void addBracket(juce::Path& path, float x0, float x1,
                       float bendL0, float bendL1, float bendR0, float bendR1,
                       float yOuter, float yInner, float off,
                       bool downward, bool evenWidth)
{
    const float s = downward ? 1.0f : -1.0f;
    const float yO = yOuter + s * off;
    const float snapped = evenWidth ? snapEven(yO) : snapOdd(yO);
    const float delta = snapped - yO;
    const float shift = kTan22_5 * off;
    path.startNewSubPath(x0, snapped);
    path.lineTo(bendL0 + shift, snapped);
    path.lineTo(bendL1 + shift, yInner + s * off + delta);
    path.lineTo(bendR0 - shift, yInner + s * off + delta);
    path.lineTo(bendR1 - shift, snapped);
    path.lineTo(x1, snapped);
}

// Corner gusset: double right-triangle frame (outer triangle plus a
// similar inner triangle inset by 3.5 px) in the pocket at a frame
// corner. (cornerX, cornerY) is the right-angle corner; dirX/dirY
// are +1/-1 leg directions; leg is the leg length (hypotenuse at
// 45 degrees).
inline void addGusset(juce::Path& path, float cornerX, float cornerY,
                      float leg, float dirX, float dirY)
{
    path.startNewSubPath(cornerX, cornerY);
    path.lineTo(cornerX + leg * dirX, cornerY);
    path.lineTo(cornerX, cornerY + leg * dirY);
    path.closeSubPath();
    const float inset = 3.5f;
    const float innerLeg = leg - 2.0f * inset;
    if (innerLeg > 1.0f)
    {
        path.startNewSubPath(cornerX + inset * dirX, cornerY + inset * dirY);
        path.lineTo(cornerX + (inset + innerLeg) * dirX, cornerY + inset * dirY);
        path.lineTo(cornerX + inset * dirX, cornerY + (inset + innerLeg) * dirY);
        path.closeSubPath();
    }
}

// Stepped fade via array: four ring vias in a vertical column, outer
// diameter 6.5 px, stroke 1.5 px, alpha stepping down away from the
// first via. Drawn directly because each via has its own alpha.
inline void drawFadeVias(juce::Graphics& g, float cx, float cy0,
                         float spacing, float sc, juce::Colour colour)
{
    static constexpr float kAlphas[4] = { 1.00f, 0.72f, 0.45f, 0.22f };
    const float r = 3.25f * sc;
    for (int i = 0; i < 4; ++i)
    {
        const float cy = cy0 + static_cast<float>(i) * spacing;
        g.setColour(colour.withAlpha(kAlphas[i]));
        g.drawEllipse(cx - r, cy - r, r * 2.0f, r * 2.0f, 1.5f * sc);
    }
}

} // namespace decor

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

    // Uniform editor scale (min(scaleX, scaleY)), set by the editor on
    // resize. Button/combo drawing caps its sizes with this so tall
    // buttons do not get oversized text or corner radii.
    void setUiScale(float s) noexcept { uiScale = juce::jmax(0.1f, s); }

    // Font heights passed to displayFont()/monoFont() are base
    // sizes (720x500 editor); the UI scale is applied here, same as
    // SD-Tune after its BUG-2 fix. Sizes derived from real pixel
    // geometry (component heights, cache render scales) must use
    // the *Physical getters instead, or the scale would apply twice.
    juce::Font displayFont(float height) const
    {
        return juce::Font(juce::FontOptions(displayTypeface).withHeight(height * uiScale));
    }

    juce::Font monoFont(float height) const
    {
        return juce::Font(juce::FontOptions(monoTypeface).withHeight(height * uiScale));
    }

    // Physical-pixel getters: the height is already in device
    // pixels, so no UI scale is applied.
    juce::Font displayFontPhysical(float heightPx) const
    {
        return juce::Font(juce::FontOptions(displayTypeface).withHeight(heightPx));
    }

    juce::Font monoFontPhysical(float heightPx) const
    {
        return juce::Font(juce::FontOptions(monoTypeface).withHeight(heightPx));
    }

    juce::Font getLabelFont(juce::Label& label) override
    {
        if (dynamic_cast<juce::Slider*>(label.getParentComponent()) != nullptr)
        {
            // Label height is physical pixels: physical getter.
            const float h = juce::jmax(12.5f, static_cast<float>(label.getHeight()) * 0.85f);
            return monoFontPhysical(h);
        }
        return juce::LookAndFeel_V4::getLabelFont(label);
    }

    juce::Font getComboBoxFont(juce::ComboBox& box) override
    {
        // Box height is physical pixels: physical getter (the cap
        // is scaled explicitly).
        return monoFontPhysical(juce::jlimit(10.0f, 14.0f * uiScale,
                                             static_cast<float>(box.getHeight()) * 0.68f));
    }

    juce::Font getPopupMenuFont() override
    {
        return monoFontPhysical(juce::jmax(11.0f, 13.0f * uiScale));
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

        // Bipolar knobs (property "bipolar", e.g. INPUT DRIVE
        // -24..+24 dB) light the dots and the value arc from the
        // centre angle instead of the left end, same as SD-Tune /
        // SD-Duck. The centre is the "bipolarCenter" property
        // (normalised position of the zero value, default 0.5), so
        // asymmetric ranges (OUTPUT -24..+12 dB, zero at 24/36)
        // centre on 0 dB rather than on the middle of the sweep.
        const bool isBipolar = static_cast<bool>(s.getProperties().getWithDefault("bipolar", false));
        const float bipolarCenter = juce::jlimit(0.0f, 1.0f,
            static_cast<float>(static_cast<double>(s.getProperties().getWithDefault("bipolarCenter", 0.5))));
        const float midAngle = startAngle + bipolarCenter * (endAngle - startAngle);

        for (int i = 0; i < 9; ++i)
        {
            const float t = i / 8.0f;
            const float da = startAngle + (endAngle - startAngle) * t - juce::MathConstants<float>::halfPi;
            const float dx = cx + std::cos(da) * dotR;
            const float dy = cy + std::sin(da) * dotR;

            bool reached = false;
            if (isBipolar)
            {
                const float lo = std::min(bipolarCenter, sliderPos) - 0.01f;
                const float hi = std::max(bipolarCenter, sliderPos) + 0.01f;
                reached = (t >= lo && t <= hi);
            }
            else
            {
                reached = da <= (ang - juce::MathConstants<float>::halfPi + 0.01f);
            }

            g.setColour(enabled && reached ? p.mainAccent : p.borderLine);
            g.fillEllipse(dx - dotRad, dy - dotRad, dotRad * 2.0f, dotRad * 2.0f);
        }

        juce::Path bgArc, valArc;
        bgArc.addCentredArc(cx, cy, r, r, 0.0f, startAngle, endAngle, true);
        g.setColour(p.borderLine);
        g.strokePath(bgArc, juce::PathStrokeType(2.8f * unit, juce::PathStrokeType::mitered, juce::PathStrokeType::butt));

        if (isBipolar)
        {
            if (enabled && std::abs(sliderPos - bipolarCenter) > 0.005f)
            {
                valArc.addCentredArc(cx, cy, r, r, 0.0f,
                                     std::min(midAngle, ang), std::max(midAngle, ang), true);
                g.setColour(p.mainAccent);
                g.strokePath(valArc, juce::PathStrokeType(2.8f * unit, juce::PathStrokeType::mitered, juce::PathStrokeType::butt));
            }
        }
        else if (enabled && sliderPos > 0.005f)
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
        // Cap the corner radius by width as well as height so tall,
        // narrow buttons keep a rounded-rectangle shape.
        const float rad = juce::jmin(5.0f * uiScale, bounds.getWidth() * 0.25f,
                                     bounds.getHeight() * 0.45f);
        const bool on = b.getToggleState();
        const bool isDark = b.getProperties().getWithDefault("darkStyle", false);
        const juce::Colour accent = isDark ? p.textMain : p.mainAccent;
        const juce::Colour border = b.isEnabled() ? accent : p.borderLine;

        g.setColour(on ? border : p.baseBg);
        g.fillRoundedRectangle(bounds, rad);
        if (!on)
        {
            g.setColour(border);
            g.drawRoundedRectangle(bounds, rad, 1.4f * uiScale);
        }
    }

    void drawButtonText(juce::Graphics& g, juce::TextButton& b, bool, bool) override
    {
        const auto& p = palette();
        const bool on = b.getToggleState();
        g.setColour(!b.isEnabled() ? p.textDisabled : on ? p.textInverted : p.textMain);
        // Cap the font size so tall buttons do not get oversized text
        // that then truncates with "...". The size derives from the
        // button height (physical pixels): physical getter.
        const float fs = juce::jlimit(10.0f, 14.0f * uiScale,
                                      static_cast<float>(b.getHeight()) * 0.52f);
        g.setFont(monoFontPhysical(fs));
        g.drawFittedText(b.getButtonText(), b.getLocalBounds().reduced(3, 1),
                         juce::Justification::centred, 1, 0.65f);
    }

    void drawComboBox(juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox&) override
    {
        const auto& p = palette();
        auto bounds = juce::Rectangle<float>(0.8f, 0.8f, w - 1.6f, h - 1.6f);
        const float rad = std::min(5.0f * uiScale, h * 0.28f);
        g.setColour(p.baseBg);
        g.fillRoundedRectangle(bounds, rad);
        g.setColour(p.textMain);
        // Same 1.4 px border as the buttons (h * 0.08 was 2.0 px at
        // h = 25 and looked heavier than the button borders).
        g.drawRoundedRectangle(bounds, rad, 1.4f * uiScale);

        juce::Path arrow;
        const float ax = w - h * 0.625f, ay = h * 0.5f;
        const float ahw = h * 0.19f;
        arrow.addTriangle(ax - ahw, ay - h * 0.125f, ax + ahw, ay - h * 0.125f, ax, ay + h * 0.156f);
        g.fillPath(arrow);
    }

    void positionComboBoxText(juce::ComboBox& box, juce::Label& label) override
    {
        // Left padding scales with the UI; the right inset follows
        // the arrow geometry in drawComboBox (arrow centre at
        // w - h * 0.625, half width h * 0.19, so the text must end
        // before w - h * 0.815). A fixed 22 px inset let the text
        // run under the arrow at large sizes.
        const int leftPad = juce::roundToInt(6.0f * uiScale);
        const int rightInset = juce::roundToInt(static_cast<float>(box.getHeight()) * 0.9f);
        label.setBounds(leftPad, 1, box.getWidth() - leftPad - rightInset, box.getHeight() - 2);
        label.setFont(getComboBoxFont(box));
    }

private:
    juce::Typeface::Ptr displayTypeface, monoTypeface;
    float uiScale = 1.0f;
};

} // namespace sdblast
