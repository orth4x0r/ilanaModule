#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

// What a pop-up menu says besides its rows' words (ilana 2026-12-26: "didnt cover right click menus"; the picture is
// ui-rethink-windows-2026-12-26/2-right-click-menus.png): whose menu it is, in that thing's colour with its value at
// the right, and a source's dot and depth on a routing's row. IlanaLookAndFeel draws it.
namespace MenuLook
{
// What a row shows besides its words. It travels as the item's image, the one place JUCE's menus carry a drawing.
class Mark : public juce::Drawable
{
public:
    juce::Colour dot;      // a source's colour (none: no dot)
    bool plain = false;    // the row starts at the menu's edge (no row of this menu is ticked)
    bool strong = false;   // the menu's main thing to do
    bool bar = false, bipolar = false;
    float depth = 0.0f;    // -1..1, with bar

    std::unique_ptr<juce::Drawable> createCopy() const override
    {
        auto copy = std::make_unique<Mark>();
        copy->dot = dot;
        copy->plain = plain;
        copy->strong = strong;
        copy->bar = bar;
        copy->bipolar = bipolar;
        copy->depth = depth;
        return copy;
    }
    juce::Rectangle<float> getDrawableBounds() const override { return {}; }
    juce::Path getOutlineAsPath() const override { return {}; }
};

inline std::unique_ptr<juce::Drawable> dotMark (juce::Colour colour)
{
    auto mark = std::make_unique<Mark>();
    mark->dot = colour;
    return mark;
}

inline std::unique_ptr<juce::Drawable> routeMark (juce::Colour colour, float depth, bool bipolar)
{
    auto mark = std::make_unique<Mark>();
    mark->dot = colour;
    mark->bar = true;
    mark->depth = depth;
    mark->bipolar = bipolar;
    return mark;
}

inline std::unique_ptr<juce::Drawable> strongMark()
{
    auto mark = std::make_unique<Mark>();
    mark->strong = true;
    return mark;
}

// A menu's title travels as a section name: a mark, then its colour, value and name.
struct Title { juce::String name, value; juce::Colour colour; };
inline constexpr juce::juce_wchar titleTag = 2, titleSplit = 31;

inline bool isTitle (const juce::String& section) { return section.isNotEmpty() && section[0] == titleTag; }

inline juce::String encode (const Title& title)
{
    const auto split = juce::String::charToString (titleSplit);
    return juce::String::charToString (titleTag) + title.colour.toString() + split + title.value + split + title.name;
}

inline Title decode (const juce::String& section)
{
    const auto split = juce::String::charToString (titleSplit);
    const auto rest = section.substring (1).fromFirstOccurrenceOf (split, false, false);
    return { rest.fromFirstOccurrenceOf (split, false, false), rest.upToFirstOccurrenceOf (split, false, false),
             juce::Colour::fromString (section.substring (1).upToFirstOccurrenceOf (split, false, false)) };
}

// The menu's first line: what was clicked, in its own colour, with its value.
inline void addTitle (juce::PopupMenu& menu, const juce::String& name, juce::Colour colour, const juce::String& value = {})
{
    menu.addSectionHeader (encode ({ name, value, colour }));
}

inline bool hasRows (const juce::PopupMenu& menu)
{
    for (juce::PopupMenu::MenuItemIterator it (menu); it.next();)
        if (! it.getItem().isSectionHeader)
            return true;
    return false;
}

// A row with a quiet note at its right end.
inline void addHinted (juce::PopupMenu& menu, int id, const juce::String& text, const juce::String& hint, bool enabled = true, bool ticked = false)
{
    juce::PopupMenu::Item item (text);
    item.itemID = id;
    item.shortcutKeyDescription = hint;
    item.isEnabled = enabled;
    item.isTicked = ticked;
    menu.addItem (std::move (item));
}

// A submenu whose row says what is chosen in it.
inline void addSubMenu (juce::PopupMenu& menu, const juce::String& text, const juce::PopupMenu& sub, const juce::String& now,
                        std::unique_ptr<juce::Drawable> mark = {})
{
    juce::PopupMenu::Item item (text);
    item.subMenu = std::make_unique<juce::PopupMenu> (sub);
    item.shortcutKeyDescription = now;
    item.image = std::move (mark);
    menu.addItem (std::move (item));
}

// A routing's amount as the menus write it: "+ 24%", "± 84%".
inline juce::String amountText (int percent, bool bipolar)
{
    const auto minus = juce::String::fromUTF8 ("\xe2\x88\x92 ");
    return (bipolar ? juce::String::fromUTF8 ("\xc2\xb1 ") + (percent < 0 ? minus : juce::String())
                    : percent < 0 ? minus : juce::String ("+ ")) + juce::String (std::abs (percent)) + "%";
}

// Before a menu shows: its first section name is its title, and with nothing ticked its rows start at the edge.
inline void tidy (juce::PopupMenu& menu)
{
    auto ticks = false;
    for (juce::PopupMenu::MenuItemIterator it (menu); it.next();)
        ticks = ticks || it.getItem().isTicked;

    auto first = true;
    for (juce::PopupMenu::MenuItemIterator it (menu); it.next(); first = false)
    {
        auto& item = it.getItem();
        if (item.isSectionHeader)
        {
            if (first && ! isTitle (item.text))
                item.text = encode ({ item.text, {}, juce::Colour (0xffeef0f4) });
            continue;
        }
        if (item.subMenu != nullptr)
            tidy (*item.subMenu);
        if (ticks || item.isSeparator || item.customComponent != nullptr)
            continue;
        if (item.image == nullptr)
            item.image = std::make_unique<Mark>();
        if (auto* mark = dynamic_cast<Mark*> (item.image.get()))
            mark->plain = true;
    }
}

// Every menu of ours opens through here.
inline void show (juce::PopupMenu& menu, const juce::PopupMenu::Options& options, std::function<void (int)> callback = {})
{
    tidy (menu);
    menu.showMenuAsync (options, std::move (callback));
}
inline void show (juce::PopupMenu&& menu, const juce::PopupMenu::Options& options, std::function<void (int)> callback = {})
{
    show (menu, options, std::move (callback));
}
} // namespace MenuLook
