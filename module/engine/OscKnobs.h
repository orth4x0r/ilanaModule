// ilanaModule: ilanaSynth's oscillator knobs (OscKinds.inc, generated from its
// parameter layout by ilmFxCatalogGen), for the boxes that play its oscillator
// engines and for the preset import. Ids are ilanaSynth's without "osc1_".
#pragma once

#include "Catalog.h"

namespace ilm
{
// The knob as ilanaSynth has it (range, skew, default, choices), with the
// box's own label.
ParamDef oscKnob (const char* id, const char* label);
// The box kind that plays an ilanaSynth exciter, and the exciter's place in
// that box's menu (nullptr: none).
const char* physicalKindFor (int excite, int& menuIndex);
} // namespace ilm
