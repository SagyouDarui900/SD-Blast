#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <BinaryData.h>
#include "SDCommonUI.h"
#include <algorithm>
#include <cmath>

namespace sdblast
{

/**
 * Y2K high-contrast opaque vector LookAndFeel:
 *  - Palette, decoration helpers and knob drawing come from the
 *    shared SDCommonUI.h (namespace sd::ui), synced from the
 *    SD-Series common UI source; this class keeps the font
 *    typefaces and the button / combo / popup drawing.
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

        const auto& p = sd::ui::kPalette;
        setColour(juce::ComboBox::backgroundColourId, p.baseBg);
        setColour(juce::ComboBox::textColourId, p.textMain);
        setColour(juce::ComboBox::outlineColourId, p.textMain);
        setColour(juce::ComboBox::arrowColourId, p.textMain);

        setColour(juce::PopupMenu::backgroundColourId, p.baseBg);
        setColour(juce::PopupMenu::textColourId, p.textMain);
        setColour(juce::PopupMenu::highlightedBackgroundColourId, p.mainAccent);
        // White on mainAccent is only 2.33:1 contrast; the dark
        // textMain on the orange highlight is readable (review D1).
        setColour(juce::PopupMenu::highlightedTextColourId, p.textMain);
    }

    const sd::ui::ThemePalette& palette() const noexcept { return sd::ui::kPalette; }
    const sd::ui::ThemePalette& getCurrentPalette() const noexcept { return sd::ui::kPalette; }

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
        // is scaled explicitly). The 10.5 px floor (review D4)
        // stays below the smallest combo height (top strip 14 px
        // at the minimum window size, text area 12 px).
        return monoFontPhysical(juce::jlimit(10.5f, 14.0f * uiScale,
                                             static_cast<float>(box.getHeight()) * 0.68f));
    }

    juce::Font getPopupMenuFont() override
    {
        // Scale-aware with an 11 px floor, above the 10.5 px
        // minimum (review D5: already compliant, kept as is).
        return monoFontPhysical(juce::jmax(11.0f, 13.0f * uiScale));
    }

    // Knob drawing is the shared sd::ui::drawKnob (270-degree sweep,
    // centre snapped to a pixel centre, unit from min(w, h)). The
    // sliders use the same sweep via setRotaryParameters in the
    // editor, so startAngle/endAngle are not needed here.
    // Bipolar knobs (property "bipolar", e.g. INPUT DRIVE
    // -24..+24 dB) light the dots and the value arc from the
    // "bipolarCenter" position (normalised position of the zero
    // value, default 0.5), so asymmetric ranges (OUTPUT
    // -24..+12 dB, zero at 24/36) centre on 0 dB rather than on
    // the middle of the sweep.
    void drawRotarySlider(juce::Graphics& g, int x, int y, int w, int h,
                          float sliderPos, float, float, juce::Slider& s) override
    {
        const bool bipolar = static_cast<bool>(s.getProperties().getWithDefault("bipolar", false));
        const float center = juce::jlimit(0.0f, 1.0f,
            static_cast<float>(static_cast<double>(s.getProperties().getWithDefault("bipolarCenter", 0.5))));
        // Pass the display render scale so drawKnob snaps the
        // centre to a physical pixel centre (review priority 15).
        // The bipolar centre tick in drawKnob sits at
        // start + bipolarCenter * sweep, i.e. at the exact zero
        // angle; for OUTPUT (bipolarCenter 24/36 = 0.667) the tick
        // lands between dot 5 and dot 6 of the 9-dot grid, on the
        // 0 dB angle (priority 16, header side).
        const bool bypassDim = static_cast<bool>(s.getProperties().getWithDefault("bypassDim", false));
        const float renderScale = juce::Component::getApproximateScaleFactorForComponent(&s);
        sd::ui::drawKnob(g, juce::Rectangle<float>(static_cast<float>(x), static_cast<float>(y),
                                                   static_cast<float>(w), static_cast<float>(h)),
                         sliderPos, s.isMouseOverOrDragging(), s.isMouseButtonDown(),
                         s.isEnabled() && !bypassDim, bipolar, center, renderScale);
    }

    void drawButtonBackground(juce::Graphics& g, juce::Button& b, const juce::Colour&,
                              bool isHighlighted, bool isDown) override
    {
        const auto& p = palette();
        auto bounds = b.getLocalBounds().toFloat().reduced(0.8f);
        // Cap the corner radius by width as well as height so tall,
        // narrow buttons keep a rounded-rectangle shape.
        const float rad = juce::jmin(5.0f * uiScale, bounds.getWidth() * 0.25f,
                                     bounds.getHeight() * 0.45f);
        const bool on = b.getToggleState();
        const bool isDark = b.getProperties().getWithDefault("darkStyle", false);
        // Single-action buttons (property "singleAction", e.g. RND)
        // are distinguished from state toggles by shape (review
        // D6): white fill, mainAccent frame and a filled triangle
        // marker in the top-right corner. They never show the
        // filled ON state.
        const bool singleAction = static_cast<bool>(b.getProperties().getWithDefault("singleAction", false));
        const juce::Colour accent = isDark ? p.textMain : p.mainAccent;
        const juce::Colour border = b.isEnabled() ? accent : p.borderLine;
        const bool activeFill = (on && !singleAction);

        juce::Colour fill = p.baseBg;
        if (activeFill)
            fill = border;
        else if (isDown && b.isEnabled())
            fill = isDark ? p.borderLine : p.subDecor;
        else if (isHighlighted && b.isEnabled())
            fill = isDark ? p.borderLine : p.baseBg;

        g.setColour(fill);
        g.fillRoundedRectangle(bounds, rad);
        if (!activeFill)
        {
            const float fw = (isHighlighted && b.isEnabled() ? 2.0f : sd::ui::kFrameLine) * uiScale;
            g.setColour(border);
            g.drawRoundedRectangle(bounds, rad, fw);
        }
        else if ((isHighlighted || isDown) && b.isEnabled())
        {
            g.setColour(isDark ? p.mainAccent : p.textMain);
            g.drawRoundedRectangle(bounds, rad, sd::ui::kFrameLine * uiScale);
        }
        if (singleAction)
        {
            const float leg = juce::jmin(7.0f * uiScale, bounds.getHeight() * 0.45f);
            const float rx = bounds.getRight() - 1.6f * uiScale;
            const float ty = bounds.getY() + 1.6f * uiScale;
            juce::Path marker;
            marker.addTriangle(rx - leg, ty, rx, ty, rx, ty + leg);
            g.setColour(b.isEnabled() ? p.mainAccent : p.borderLine);
            g.fillPath(marker);
        }
    }

    void drawButtonText(juce::Graphics& g, juce::TextButton& b, bool, bool) override
    {
        const auto& p = palette();
        const bool on = b.getToggleState();
        const bool isDark = b.getProperties().getWithDefault("darkStyle", false);
        const bool singleAction = static_cast<bool>(b.getProperties().getWithDefault("singleAction", false));
        // ON text on the mainAccent fill is textMain, not white
        // (2.33:1, review D1); only the darkStyle fill (textMain
        // background) keeps white text. Single-action buttons are
        // white-filled, so their text is always textMain.
        const juce::Colour onText = isDark ? p.textInverted : p.textMain;
        g.setColour(!b.isEnabled() ? p.textDisabled
                    : (on && !singleAction) ? onText : p.textMain);
        // Cap the font size so tall buttons do not get oversized text
        // that then truncates with "...". The size derives from the
        // button height (physical pixels): physical getter. The
        // 10.5 px floor (review D4) fits the smallest buttons (top
        // strip 14 px high at the minimum window size; the widest
        // label BYPASS measures 34 px at 10.5 px mono in a 41 px
        // text area).
        const float fs = juce::jlimit(10.5f, 14.0f * uiScale,
                                      static_cast<float>(b.getHeight()) * 0.52f);
        g.setFont(monoFontPhysical(fs));
        g.drawFittedText(b.getButtonText(), b.getLocalBounds().reduced(3, 1),
                         juce::Justification::centred, 1, 0.65f);
    }

    void drawComboBox(juce::Graphics& g, int w, int h, bool isButtonDown, int, int, int, int, juce::ComboBox& box) override
    {
        const auto& p = palette();
        auto bounds = juce::Rectangle<float>(0.8f, 0.8f, w - 1.6f, h - 1.6f);
        const float rad = std::min(5.0f * uiScale, h * 0.28f);
        const bool hover = box.isMouseOver(true);
        g.setColour(isButtonDown && box.isEnabled() ? p.subDecor : p.baseBg);
        g.fillRoundedRectangle(bounds, rad);
        g.setColour(!box.isEnabled() ? p.borderLine
                    : (hover || isButtonDown) ? p.mainAccent : p.textMain);
        const float fw = ((hover || isButtonDown) && box.isEnabled() ? 1.8f : sd::ui::kFrameLine) * uiScale;
        g.drawRoundedRectangle(bounds, rad, fw);

        juce::Path arrow;
        const float ax = w - h * 0.625f, ay = h * 0.5f;
        const float ahw = h * 0.19f;
        arrow.addTriangle(ax - ahw, ay - h * 0.125f, ax + ahw, ay - h * 0.125f, ax, ay + h * 0.156f);
        g.setColour(box.isEnabled() ? p.textMain : p.textDisabled);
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
