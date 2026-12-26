// A drop-down that opens its list on the mouse press and never sticks.
//
// juce::ComboBox keeps a "menu active" flag that a quick click, a double
// event from the host or a menu dismissed by the same press can leave set,
// after which every click opens nothing (ilanaSynth's PopupCombo, #266). This
// is that fix for the module's plain selects: OwnMenuBox (shared with
// ilanaSynth) takes the press and the Return key itself, and the list is a
// PopupMenu of the box's items opened inside the editor (IlanaTheme::menuOptions).
#pragma once

#include "gui/MenuLook.h"
#include "gui/MenuParent.h"
#include "gui/OwnMenuBox.h"

namespace ilm
{
class PressCombo : public OwnMenuBox
{
public:
    PressCombo()
    {
        ownMenu = [this]
        {
            auto menu = *getRootMenu();
            const auto selected = getSelectedId();
            for (juce::PopupMenu::MenuItemIterator it (menu, true); it.next();)
                if (it.getItem().itemID != 0) it.getItem().isTicked = it.getItem().itemID == selected;
            menu.setLookAndFeel (&getLookAndFeel());
            MenuLook::show (menu, IlanaTheme::menuOptions (this)
                                    .withMinimumWidth (getWidth())
                                    .withMaximumNumColumns (1)
                                    .withInitiallySelectedItem (selected)
                                    .withStandardItemHeight (juce::jlimit (20, 30, getHeight())),
                                [safe = juce::Component::SafePointer<PressCombo> (this)] (int id)
                                {
                                    if (safe != nullptr && id != 0) safe->setSelectedId (id, juce::sendNotificationAsync);
                                });
        };
    }
};
} // namespace ilm
