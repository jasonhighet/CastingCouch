#pragma once

#include <JuceHeader.h>

namespace castingcouch
{

struct Theme
{
    static inline const juce::Colour bgDarkest     { 0xff111318 };
    static inline const juce::Colour bgPanel       { 0xff191c24 };
    static inline const juce::Colour bgSlot        { 0xff212631 };
    static inline const juce::Colour bgSlotHover   { 0xff282e3d };
    static inline const juce::Colour bgHeader      { 0xff151820 };
    static inline const juce::Colour borderSubtle  { 0xff2d3343 };
    static inline const juce::Colour textPrimary   { 0xffeceff4 };
    static inline const juce::Colour textSecondary { 0xff9aa3b5 };
    static inline const juce::Colour textMuted     { 0xff626b7d };

    static inline const juce::Colour accentOrange  { 0xffff7a2f };
    static inline const juce::Colour accentCyan    { 0xff2ac3de };
    static inline const juce::Colour accentGreen   { 0xff73daca };
    static inline const juce::Colour accentPurple  { 0xffbb9af7 };
    static inline const juce::Colour accentYellow  { 0xffe0af68 };
    static inline const juce::Colour accentRed     { 0xfff7768e };

    static juce::Colour getShiftBadgeColour(int semitones, bool hasKey)
    {
        if (!hasKey)
            return bgSlotHover;
        int absSt = std::abs(semitones);
        if (absSt == 0)
            return accentGreen.withAlpha(0.85f);
        if (absSt <= 1)
            return accentCyan.withAlpha(0.85f);
        if (absSt <= 2)
            return accentYellow.withAlpha(0.85f);
        return accentPurple.withAlpha(0.85f);
    }
};

class StudioLookAndFeel : public juce::LookAndFeel_V4
{
public:
    StudioLookAndFeel()
    {
        setColour(juce::ResizableWindow::backgroundColourId, Theme::bgDarkest);
        setColour(juce::TextButton::buttonColourId, Theme::bgSlot);
        setColour(juce::TextButton::buttonOnColourId, Theme::accentOrange);
        setColour(juce::TextButton::textColourOffId, Theme::textPrimary);
        setColour(juce::TextButton::textColourOnId, Theme::bgDarkest);

        setColour(juce::ComboBox::backgroundColourId, Theme::bgSlot);
        setColour(juce::ComboBox::textColourId, Theme::textPrimary);
        setColour(juce::ComboBox::outlineColourId, Theme::borderSubtle);
        setColour(juce::ComboBox::arrowColourId, Theme::accentCyan);

        setColour(juce::PopupMenu::backgroundColourId, Theme::bgPanel);
        setColour(juce::PopupMenu::textColourId, Theme::textPrimary);
        setColour(juce::PopupMenu::highlightedBackgroundColourId, Theme::accentCyan.withAlpha(0.25f));

        setColour(juce::TextEditor::backgroundColourId, Theme::bgDarkest);
        setColour(juce::TextEditor::textColourId, Theme::textPrimary);
        setColour(juce::TextEditor::outlineColourId, Theme::borderSubtle);
        setColour(juce::TextEditor::focusedOutlineColourId, Theme::accentCyan);

        setColour(juce::TableListBox::backgroundColourId, Theme::bgPanel);
        setColour(juce::TableListBox::outlineColourId, Theme::borderSubtle);
        setColour(juce::TableHeaderComponent::backgroundColourId, Theme::bgHeader);
        setColour(juce::TableHeaderComponent::textColourId, Theme::textSecondary);
        setColour(juce::TableHeaderComponent::outlineColourId, Theme::borderSubtle);

        setColour(juce::ScrollBar::thumbColourId, Theme::borderSubtle.brighter(0.25f));
        setColour(juce::Slider::thumbColourId, Theme::accentCyan);
        setColour(juce::Slider::trackColourId, Theme::accentCyan.withAlpha(0.55f));
        setColour(juce::Slider::backgroundColourId, Theme::bgDarkest);

        setColour(juce::TreeView::backgroundColourId, Theme::bgPanel);
        setColour(juce::TreeView::linesColourId, Theme::borderSubtle.withAlpha(0.35f));
        setColour(juce::TreeView::selectedItemBackgroundColourId, Theme::accentCyan.withAlpha(0.20f));
    }

    void drawTreeviewPlusMinusBox(juce::Graphics& g, const juce::Rectangle<float>& area,
                                  juce::Colour backgroundColour, bool isOpen, bool isMouseOver) override
    {
        juce::ignoreUnused(backgroundColour);
        auto h = area.getHeight();
        auto triSize = std::min(9.0f, h * 0.38f);
        auto centreX = area.getCentreX();
        auto centreY = area.getCentreY();

        juce::Path p;
        if (isOpen)
        {
            p.addTriangle(centreX - triSize * 0.5f, centreY - triSize * 0.3f,
                          centreX + triSize * 0.5f, centreY - triSize * 0.3f,
                          centreX, centreY + triSize * 0.45f);
        }
        else
        {
            p.addTriangle(centreX - triSize * 0.3f, centreY - triSize * 0.5f,
                          centreX + triSize * 0.45f, centreY,
                          centreX - triSize * 0.3f, centreY + triSize * 0.5f);
        }

        g.setColour(isMouseOver ? Theme::accentCyan : Theme::textSecondary.withAlpha(0.85f));
        g.fillPath(p);
    }

    void drawButtonBackground(juce::Graphics& g,
                              juce::Button& button,
                              const juce::Colour& backgroundColour,
                              bool shouldDrawButtonAsHighlighted,
                              bool shouldDrawButtonAsDown) override
    {
        auto bounds = button.getLocalBounds().toFloat().reduced(0.5f);
        auto baseColour = backgroundColour;
        if (shouldDrawButtonAsDown)
            baseColour = baseColour.brighter(0.18f);
        else if (shouldDrawButtonAsHighlighted)
            baseColour = baseColour.brighter(0.08f);

        g.setColour(baseColour);
        g.fillRoundedRectangle(bounds, 4.0f);

        g.setColour(button.getToggleState() ? baseColour.brighter(0.3f) : Theme::borderSubtle);
        g.drawRoundedRectangle(bounds, 4.0f, 1.0f);
    }
};

} // namespace castingcouch
