// ilanaModule: a box's picture, drawn from its knobs (BoxPictures.cpp).
#pragma once

#include "Catalog.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <string>
#include <vector>

namespace ilm
{
// Paints `kind`'s picture into `well` (inside the card's well); false = this
// kind has no picture here. `value` reads a knob by id (the Macros box also
// answers "macro1".."macro8": its bank's macros).
bool paintBoxPicture (juce::Graphics& g, juce::Rectangle<float> well, const KindDef& kind,
                      const std::function<float (const std::string&)>& value, juce::Colour tint);
// Tables::names() built once per catalog size (it allocates a few hundred strings), for paint code.
const std::vector<std::string>& cachedTableNames();
} // namespace ilm
