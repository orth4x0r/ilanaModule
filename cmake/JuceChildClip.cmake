# A second fix to JUCE 8.0.15's component painting, applied to its fetched
# source at configure time (idempotent: the marker comment says it is in).
#
# JUCE 8 decides whether to paint a child from the BOUNDS of the area being
# redrawn, not the area itself. On PLAY a held note animates the filter graph,
# the envelope and LFO cards, both wave displays (middle and bottom) and the
# header scope and meters (top and bottom): those few small areas span the
# window, so every knob, menu and card on the page ran its paint each frame
# and PLAY fell to ~30 fps on ilana's PC (Direct2D, 175 %) while FX held 50-60
# (ilanaSnapshot --fps with ILANA_ANIM_WHO, 2026-12-10). Asking the clip region
# itself (Direct2D keeps it as a rectangle list) skips children outside every
# redrawn area. Same pixels: the skipped children's drawing was clipped away.
set(_juce_component "${juce_SOURCE_DIR}/modules/juce_gui_basics/components/juce_Component.cpp")
file(READ "${_juce_component}" _source)
string(REPLACE "\r\n" "\n" _source "${_source}") # (the file has Windows line ends)
string(FIND "${_source}" "ilanaSynth: a child outside every redrawn area" _done)
if(_done EQUAL -1)
    set(_old_layer "        if (child->isTransformed() || child->componentTransparency != 0)\n        {\n            Graphics::ScopedSaveState ss (g);")
    set(_new_layer "        // ilanaSynth: a child outside every redrawn area is not painted (the clip region, not its bounds).\n        if (! child->isTransformed() && ! g.clipRegionIntersects (child->getBounds()))\n        {\n            if (child->componentTransparency == 0)\n            {\n                const auto skippedPopper = opaqueLayer.pushComponent (*child);\n                opaqueLayer.removeOpaqueComponentAndChildren (*child);\n            }\n            continue;\n        }\n\n${_old_layer}")
    string(FIND "${_source}" "${_old_layer}" _at)
    if(_at EQUAL -1)
        message(WARNING "JuceChildClip: JUCE's child painting code has changed; the fix was not applied (see cmake/JuceChildClip.cmake)")
    else()
        string(REPLACE "${_old_layer}" "${_new_layer}" _source "${_source}")
        file(WRITE "${_juce_component}" "${_source}")
        message(STATUS "JuceChildClip: applied")
    endif()
endif()
