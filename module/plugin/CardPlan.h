// ilanaModule: what a box's card shows before you ask for more (ilana's pick
// "Snap together": a card shows what is used, the rest waits behind "+ ...").
// A control is on the card when it is in the plan, moved from its default,
// moved by a cable, or asked for.
#pragma once

#include "Catalog.h"

#include <string>
#include <utility>
#include <vector>

namespace ilm
{
struct CardPlan
{
    std::string titleMenu;     // a menu beside the title ("FILTER  Low Pass")
    std::string pictureMenu;   // a menu written on the picture (the table's name)
    std::string pictureSlider; // a line along the picture's foot (POSITION)
    // A menu and how much of it, on one line ("WARP  Bend +  ---o--  35%").
    std::vector<std::pair<std::string, std::string>> pairs;
    std::vector<std::string> core; // the controls always shown, in this order
    std::string quiet;             // one of them that only shows once it does something
    bool textRows = false;         // knobs as rows of text (Notes In)
    int picture = 60;              // the picture's height
};

const CardPlan& cardPlan (const KindDef& kind);
// The section a control waits in ("Spectral"), "" = none.
std::string sectionOf (const KindDef& kind, const std::string& paramId);
} // namespace ilm
