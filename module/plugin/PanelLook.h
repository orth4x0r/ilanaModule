// The small windows' shared look (ScenesPanel, MutatePanel, CableToolsPanel,
// LibraryPopup, CodePanel): a call-out's plain card, WindowParts' type sizes,
// names in small grey capitals, values at the right edge.
#pragma once

#include "gui/WindowParts.h"

namespace ilm::PanelLook
{
constexpr int pad = Space::s16, nameW = 84, rowH = 28;

inline void title (juce::Label& l, juce::Colour colour = IlanaTheme::Ui::text)
{
    l.setFont (juce::Font (IlanaTheme::font (WindowParts::titleSize, true)));
    l.setColour (juce::Label::textColourId, colour);
    l.setBorderSize ({});
}
inline void name (juce::Label& l)
{
    l.setFont (juce::Font (IlanaTheme::font (WindowParts::capsSize)));
    l.setColour (juce::Label::textColourId, IlanaTheme::Ui::text3);
    l.setBorderSize ({});
}
// A sentence under the controls.
inline void note (juce::Label& l)
{
    l.setFont (juce::Font (IlanaTheme::font (WindowParts::noteSize)));
    l.setColour (juce::Label::textColourId, IlanaTheme::Ui::text3);
    l.setBorderSize ({});
    l.setJustificationType (juce::Justification::topLeft);
}
// A drop-down on the card: a step lighter than the card, as the plain buttons are.
inline void menu (juce::ComboBox& box) { box.setColour (juce::ComboBox::backgroundColourId, IlanaTheme::Ui::hover.withAlpha (0.75f)); }
// A slider whose value ends on the panel's right edge.
inline void slider (juce::Slider& s, int valueW = 72)
{
    s.setSliderStyle (juce::Slider::LinearHorizontal);
    s.setTextBoxStyle (juce::Slider::TextBoxRight, false, valueW, 22);
    s.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    for (auto* child : s.getChildren())
        if (auto* l = dynamic_cast<juce::Label*> (child))
        {
            l->setJustificationType (juce::Justification::centredRight);
            l->setBorderSize ({ 1, 0, 1, 0 });
        }
}
// (A slider's track starts a thumb's radius in: pulled left so tracks and menus share one edge.)
inline juce::Rectangle<int> sliderArea (juce::Rectangle<int> line) { return line.withTrimmedLeft (-11); }
} // namespace ilm::PanelLook
