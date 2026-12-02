#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <map>

#include "../PluginProcessor.h"
#include "IlanaLookAndFeel.h"
#include "ModNames.h"
#include "ParamControls.h"
#include "RemapEditor.h"

// A quiet dashed pill for something not set yet: VIA's "+" (it reads
// "+ VIA" under the mouse) and the "+ ADD MODULATION" row after the last
// routing (review 7: I7-45, V7-20, S7-35).
class DashedAddButton : public juce::Button
{
public:
    DashedAddButton (const juce::String& textIn, const juce::String& hoverTextIn)
        : juce::Button (textIn), text (textIn), hoverText (hoverTextIn)
    {
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }

    // The one "add" component of the interface (UI review 9, V9-12): a dashed
    // outline and "+  ADD X", the same height wherever it stands (pools of
    // LFOs and envelopes keep their square "+" tile).
    static constexpr int standardHeight = 32;

    void setLabel (const juce::String& label)
    {
        text = hoverText = label;
        setButtonText (label);
        repaint();
    }

    void paintButton (juce::Graphics& g, bool highlighted, bool down) override
    {
        const auto area = getLocalBounds().toFloat().reduced (1.0f);
        juce::Path outline, dashed;
        outline.addRoundedRectangle (area, 5.0f);
        const float dashes[] { 3.0f, 3.0f };
        juce::PathStrokeType (1.0f).createDashedStroke (dashed, outline, dashes, 2);
        g.setColour (highlighted || down ? IlanaTheme::Ui::text3 : IlanaTheme::Ui::line.withMultipliedAlpha (quiet ? 0.45f : 1.0f));
        if (solid)
        {
            // (On PLAY's dashed drop tile the buttons are solid, as in mockup v4.)
            g.setColour (highlighted || down ? IlanaTheme::Ui::hover : IlanaTheme::Ui::raised);
            g.fillRoundedRectangle (area, 5.0f);
            g.setColour (highlighted || down ? IlanaTheme::Ui::text3 : IlanaTheme::Ui::hover);
            g.drawRoundedRectangle (area, 5.0f, 1.2f);
        }
        else
            g.fillPath (dashed);
        if (highlighted || down)
        {
            g.setColour (juce::Colours::white.withAlpha (down ? 0.08f : 0.04f));
            g.fillRoundedRectangle (area, 5.0f);
        }
        g.setColour (highlighted || down || solid ? IlanaTheme::Ui::text : IlanaTheme::Ui::text3.withMultipliedAlpha (quiet ? 0.55f : 1.0f));
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::minInteractive, true));
        g.drawText (highlighted || down ? hoverText : text, getLocalBounds(), juce::Justification::centred, false);
    }

    void setSolid (bool shouldBeSolid)
    {
        if (solid != shouldBeSolid)
        {
            solid = shouldBeSolid;
            repaint();
        }
    }

    // A tile nobody has used: its rim and "+" step back until the pointer is on it.
    void setQuiet (bool shouldBeQuiet)
    {
        if (quiet != shouldBeQuiet)
        {
            quiet = shouldBeQuiet;
            repaint();
        }
    }

private:
    juce::String text, hoverText;
    bool quiet = false, solid = false;
};

namespace MatrixMenus
{
// Fills a combo box with every destination, grouped into sub-menus so the
// list of ~400 targets stays navigable. Item IDs are index + 1, which is
// what ComboBoxAttachment expects.
inline juce::PopupMenu buildDestinationMenu();

inline void fillDestinations (juce::ComboBox& combo)
{
    // Built once (the 64 rows each take a copy; ~1000 names).
    static const juce::PopupMenu menu = buildDestinationMenu();
    *combo.getRootMenu() = menu;
}

inline juce::PopupMenu buildDestinationMenu()
{
    using D = Mod::Destination;
    juce::PopupMenu rootMenu;
    auto* root = &rootMenu;

    // Each written as the page labels it, module first ("Filter 1 › Cutoff").
    const auto item = [] (juce::PopupMenu& menu, int index)
    {
        menu.addItem (index + 1, ModNames::destination (index));
    };

    const auto fill = [&] (juce::PopupMenu& menu, std::initializer_list<D> list)
    {
        for (const auto destination : list)
            item (menu, (int) destination);
    };

    item (*root, 0);
    root->addSeparator();

    // Oscillator and FM menus also collect the parameter destinations that
    // belong to them (appended after M4), so they're filled before adding.
    std::array<juce::PopupMenu, 6> oscillators;
    juce::PopupMenu fm;
    fill (oscillators[0], { D::Osc1Pitch, D::Osc1Frame, D::Osc1Level, D::Osc1Pan, D::Osc1Detune, D::Osc1Spread,
                            D::Osc1Blend, D::Osc1Warp, D::Osc1SampleStart, D::Osc1SampleEnd });
    fill (oscillators[1], { D::Osc2Pitch, D::Osc2Frame, D::Osc2Level, D::Osc2Pan, D::Osc2Detune, D::Osc2Spread,
                            D::Osc2Blend, D::Osc2Warp, D::Osc2SampleStart, D::Osc2SampleEnd });
    fill (oscillators[2], { D::SubPitch, D::SubFrame, D::SubLevel, D::SubPan, D::SubDetune, D::SubSpread,
                            D::SubBlend, D::SubWarp, D::SubSampleStart, D::SubSampleEnd, D::NoiseLevel });
    fill (oscillators[3], { D::Osc4Pitch, D::Osc4Frame, D::Osc4Level, D::Osc4Pan, D::Osc4Detune,
                            D::Osc4Spread, D::Osc4Blend, D::Osc4Warp, D::Osc4SampleStart, D::Osc4SampleEnd });
    fill (oscillators[4], { D::Osc5Pitch, D::Osc5Frame, D::Osc5Level, D::Osc5Pan, D::Osc5Detune,
                            D::Osc5Spread, D::Osc5Blend, D::Osc5Warp, D::Osc5SampleStart, D::Osc5SampleEnd });
    fill (oscillators[5], { D::Osc6Pitch, D::Osc6Frame, D::Osc6Level, D::Osc6Pan, D::Osc6Detune,
                            D::Osc6Spread, D::Osc6Blend, D::Osc6Warp, D::Osc6SampleStart, D::Osc6SampleEnd });
    fill (fm, { D::FmAmount, D::Fm1to2, D::Fm1to3, D::Fm2to3, D::Fm3to1, D::Fm3to2,
                D::FmFeedback, D::Fm2Feedback, D::Fm3Feedback });

    juce::PopupMenu global, keys, macros;
    juce::PopupMenu filters, voice;
    fill (filters, { D::Filter1Cutoff, D::Filter1Reso, D::Filter1Drive, D::Filter1Env, D::Filter1Fm, D::Filter1Morph,
                     D::Filter2Cutoff, D::Filter2Reso, D::Filter2Drive, D::Filter2Env, D::Filter2Fm, D::Filter2Morph });
    fill (voice, { D::AmpLevel, D::Pan, D::RingMod, D::Drift, D::ResAmount, D::ResDecay, D::ResOffset });

    // Envelopes, LFOs and effects have a sub-menu per module ("Amp Env",
    // "LFO 3", "FX Reverb"), in the order first met (review 7: the list
    // passed 900 targets).
    struct Nested
    {
        std::vector<juce::String> order;
        std::map<juce::String, juce::PopupMenu> menus;

        void add (int destination, juce::String module = {})
        {
            if (module.isEmpty())
                module = ModNames::destinationParts (destination).module;
            if (menus.find (module) == menus.end())
                order.push_back (module);
            menus[module].addItem (destination + 1, ModNames::destination (destination));
        }

        juce::PopupMenu build()
        {
            juce::PopupMenu menu;
            for (const auto& module : order)
                menu.addSubMenu (module.toUpperCase(), menus[module]);
            return menu;
        }
    };
    Nested envelopes, lfos, effects;

    for (const auto destination : { D::AmpAttack, D::AmpDecay, D::AmpSustain, D::AmpRelease,
                                    D::FeAttack, D::FeDecay, D::FeSustain, D::FeRelease,
                                    D::MeAttack, D::MeDecay, D::MeSustain, D::MeRelease,
                                    D::F2eAttack, D::F2eDecay, D::F2eSustain, D::F2eRelease,
                                    D::E4Attack, D::E4Decay, D::E4Sustain, D::E4Release })
        envelopes.add ((int) destination);
    for (int lfo = 0; lfo < Mod::numLfoSources; ++lfo)
        lfos.add ((int) Mod::lfoRateDestinationFor (lfo));
    lfos.add ((int) D::MsegRate);

    for (const auto destination : { D::FxDriveAmount, D::FxCrushMix, D::FxCombFreq, D::FxPhaserRate, D::FxChorusDepth,
                                    D::FxDelayMix, D::FxDelayFeedback, D::FxSmearMix, D::FxFreezeMix, D::FxReverbMix,
                                    D::FxReverbSize })
        effects.add ((int) destination);

    const auto& params = Mod::getParamDestinations();
    const char* const prefixes[] { "osc1_", "osc2_", "sub_", "osc4_", "osc5_", "osc6_" };

    for (int i = 0; i < (int) params.size(); ++i)
    {
        const juce::String id (params[(size_t) i].id);
        const auto destination = Mod::paramDestinationFor (i);
        const auto module = ModNames::destinationParts (destination).module;

        if (id.startsWith ("fx_"))
        {
            effects.add (destination, id.startsWith ("fx_slot") ? juce::String ("FX SLOT BLEND") : juce::String());
            continue;
        }

        if (i < Mod::numLegacyParamDestinations)
        {
            item (global, destination);
            continue;
        }

        if (id.startsWith ("fm_") || id == "opeg_key_offset")
        {
            item (fm, destination);
            continue;
        }

        if (module == "OP LFO" || module.startsWith ("LFO "))
        {
            lfos.add (destination);
            continue;
        }

        if (module == "OP PITCH" || module.contains ("Env"))
        {
            envelopes.add (destination);
            continue;
        }

        if (module.startsWith ("Macro "))
        {
            item (macros, destination);
            continue;
        }

        if (module.startsWith ("Filter "))
        {
            item (filters, destination);
            continue;
        }

        if (module == "Voice" || module == "Resonator")
        {
            item (voice, destination);
            continue;
        }

        // Operator, PD and pitch settings sit with their oscillator; the
        // physical and keys settings keep their own menu.
        auto placed = false;
        for (int osc = 0; osc < 6 && ! placed; ++osc)
            if (id.startsWith (prefixes[osc])
                && (id.endsWith ("_warp2_amt") || id.endsWith ("_pd_env_amt") || id.endsWith ("_key_level") || id.contains ("_eg_")
                    || id.endsWith ("_ratio") || id.endsWith ("_fixed_hz") || id.endsWith ("_spectral_amt") || id.endsWith ("_fb_gain")
                    || id.endsWith ("_fb_distance") || id.contains ("_sample_")))
            {
                item (oscillators[(size_t) osc], destination);
                placed = true;
            }

        if (! placed)
            item (keys, destination);
    }

    for (int osc = 0; osc < 6; ++osc)
        root->addSubMenu ("OSC " + juce::String (osc + 1), oscillators[(size_t) osc]);

    root->addSubMenu ("Filters", filters);
    root->addSubMenu ("Voice", voice);
    root->addSubMenu ("FM", fm);
    root->addSubMenu ("Envelopes", envelopes.build());
    root->addSubMenu ("LFOs & MSEG", lfos.build());
    root->addSubMenu ("Macros", macros);
    root->addSubMenu ("Effects", effects.build());
    root->addSubMenu ("Global", global);
    root->addSubMenu ("Physical & Keys", keys);
    return rootMenu;
}

// Fills a combo box with every source, grouped as the knobs' menus group
// them, by their one name. Item IDs are index + 1 (bind with IdComboAttachment).
inline void fillSources (juce::ComboBox& combo, const IlanaSynthAudioProcessor& processor, bool withNone)
{
    auto* root = combo.getRootMenu();
    root->clear();
    ModNames::fillSourceMenu (*root, &processor, nullptr, withNone);
}
} // namespace MatrixMenus

// Curve control: drag up or down to bend the response; click to draw the
// slot's remap curve (docked under the row by the matrix, else a pop-up).
// Draws the resulting transfer curve, the bend and the remap together.
class CurveControl : public juce::Component,
                     public juce::SettableTooltipClient
{
public:
    CurveControl (juce::RangedAudioParameter& parameterIn, IlanaSynthAudioProcessor& p, int slotIndexIn)
        : parameter (parameterIn),
          attachment (parameterIn, [this] (float) { repaint(); }, nullptr),
          processorRef (p),
          slotIndex (slotIndexIn)
    {
        setTooltip ("Curve\nDrag up or down to curve how the source maps to the amount.  "
                    "Click to draw a remap curve.  Double-click to straighten it.");
        attachment.sendInitialUpdate();
    }

    void setColour (juce::Colour newColour)
    {
        colour = newColour;
        repaint();
    }

    // The remap is not a parameter: the row polls it.
    void refresh()
    {
        const auto epoch = processorRef.getDataEpoch();
        if (epoch != lastEpoch)
        {
            lastEpoch = epoch;
            repaint();
        }
    }

    void paint (juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds().toFloat().reduced (1.0f);
        IlanaTheme::paintWell (g, bounds, 4.0f);

        const auto plot = bounds.reduced (5.0f, 4.0f);
        const auto curve = parameter.convertFrom0to1 (parameter.getValue());
        const auto exponent = std::exp2 (curve * 3.0f);
        const auto* remap = processorRef.readModSlot (slotIndex).remap;

        juce::Path path;

        for (int i = 0; i <= 48; ++i)
        {
            const auto x = (float) i / 48.0f;
            auto y = std::pow (x, exponent);
            if (remap != nullptr)
            {
                const auto position = y * (float) Mod::remapSize;
                const auto index = juce::jmin ((int) position, Mod::remapSize - 1);
                y = 0.5f * (remap[index] + (remap[index + 1] - remap[index]) * (position - (float) index) + 1.0f);
            }
            const juce::Point<float> point (plot.getX() + x * plot.getWidth(), plot.getBottom() - y * plot.getHeight());

            if (i == 0)
                path.startNewSubPath (point);
            else
                path.lineTo (point);
        }

        g.setColour (colour.withAlpha (isMouseOver() ? 1.0f : 0.8f));
        g.strokePath (path, juce::PathStrokeType (1.5f));

        // A drawn remap is marked in the corner.
        if (remap != nullptr)
            g.fillEllipse (juce::Rectangle<float> (4.0f, 4.0f).withCentre ({ bounds.getRight() - 5.0f, bounds.getY() + 5.0f }));
    }

    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }

    void mouseDown (const juce::MouseEvent&) override
    {
        dragStart = parameter.convertFrom0to1 (parameter.getValue());
        dragging = false;
    }

    void mouseDrag (const juce::MouseEvent& event) override
    {
        if (! dragging)
        {
            if (event.getDistanceFromDragStart() < 3)
                return;
            dragging = true;
            attachment.beginGesture();
        }

        const auto perPixel = event.mods.isShiftDown() ? 0.002f : 0.01f;   // shift = fine
        const auto value = juce::jlimit (-1.0f, 1.0f, dragStart - (float) event.getDistanceFromDragStartY() * perPixel);
        const ParameterEchoGuard::HandScope hand; // (the editor's own write: ParameterEchoGuard)
        attachment.setValueAsPartOfGesture (value);
    }

    void mouseUp (const juce::MouseEvent& event) override
    {
        if (dragging)
        {
            attachment.endGesture();
            dragging = false;
        }
        else if (event.mouseWasClicked() && event.getNumberOfClicks() == 1)
        {
            // Wait out a double-click before opening the editor.
            juce::Component::SafePointer<CurveControl> safeThis (this);
            juce::Timer::callAfterDelay (juce::MouseEvent::getDoubleClickTimeout() + 20, [safeThis]
            {
                if (safeThis != nullptr && ! safeThis->doubleClicked)
                    safeThis->openRemapEditor();
                if (safeThis != nullptr)
                    safeThis->doubleClicked = false;
            });
        }
    }

    void mouseDoubleClick (const juce::MouseEvent&) override
    {
        doubleClicked = true;
        const ParameterEchoGuard::HandScope hand; // (the editor's own write: ParameterEchoGuard)
        attachment.setValueAsCompleteGesture (0.0f);
    }

    int getSlotIndex() const { return slotIndex; }

    // Set by the matrix to open the editor under the row instead of in a
    // call-out over the other rows.
    std::function<void (int slot)> onOpenRemap;

    void openRemapEditor()
    {
        if (onOpenRemap != nullptr)
        {
            onOpenRemap (slotIndex);
            return;
        }

        auto editor = std::make_unique<RemapEditor> (processorRef, slotIndex, colour);
        auto* parent = IlanaTheme::calloutParent (*this);
        juce::CallOutBox::launchAsynchronously (std::move (editor),
                                                parent != nullptr ? parent->getLocalArea (this, getLocalBounds())
                                                                  : getScreenBounds(),
                                                parent);
    }

private:
    juce::RangedAudioParameter& parameter;
    juce::ParameterAttachment attachment;
    IlanaSynthAudioProcessor& processorRef;
    int slotIndex;
    juce::Colour colour = IlanaTheme::accent();
    float dragStart = 0.0f;
    bool dragging = false, doubleClicked = false;
    unsigned lastEpoch = 0;
};

// Binds a choice parameter to a combo box by item ID (ID = choice + 1)
// rather than by position, so the items can be grouped into sub-menus in
// any order. JUCE's ComboBoxAttachment matches by position.
class IdComboAttachment
{
public:
    IdComboAttachment (juce::RangedAudioParameter& parameterIn, juce::ComboBox& comboIn)
        : parameter (parameterIn),
          combo (comboIn),
          attachment (parameterIn, [this] (float value)
                      {
                          combo.setSelectedId (juce::roundToInt (value) + 1, juce::dontSendNotification);
                      },
                      nullptr)
    {
        combo.onChange = [this]
        {
            if (combo.getSelectedId() > 0)
                attachment.setValueAsCompleteGesture ((float) (combo.getSelectedId() - 1));
        };

        attachment.sendInitialUpdate();
    }

private:
    juce::RangedAudioParameter& parameter;
    juce::ComboBox& combo;
    juce::ParameterAttachment attachment;
};

// Polarity as three segments: + (pushes the knob up), - (pushes it down) and
// +/- (swings both sides), as Vital and Serum 2 offer. The parameter's Auto
// (choice 0) follows the source's own range: the segment it gives is
// outlined rather than filled. Click a segment to fix the polarity; click
// the fixed one again, or double-click, to go back to Auto.
// Segments 0, 1, 2 are the parameter's choices Unipolar (1), Negative (3)
// and Bipolar (2).
class PolarityToggle : public juce::Component,
                       public juce::SettableTooltipClient
{
public:
    explicit PolarityToggle (juce::RangedAudioParameter& parameterIn)
        : attachment (parameterIn, [this] (float value) { choice = juce::roundToInt (value); updateTooltip(); repaint(); if (onChange != nullptr) onChange(); }, nullptr)
    {
        attachment.sendInitialUpdate();
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }

    // What Auto gives the row's source (an LFO swings both ways).
    void setAutoBipolar (bool bipolar)
    {
        if (autoBipolar != bipolar)
        {
            autoBipolar = bipolar;
            updateTooltip();
            repaint();

            if (onChange != nullptr)
                onChange();
        }
    }

    void setColour (juce::Colour newColour)
    {
        colour = newColour;
        repaint();
    }

    // Called when the polarity changes (the amount's text follows it).
    std::function<void()> onChange;

    int getChoice() const { return choice; }

    // Sets the polarity (0 auto, 1 positive, 2 bipolar, 3 negative) as one undo step.
    void setChoice (int wanted) { const ParameterEchoGuard::HandScope hand; attachment.setValueAsCompleteGesture ((float) wanted); }
    bool isEffectivelyBipolar() const { return choice == 2 || (choice == 0 && autoBipolar); }

    // Clicking a segment (0 +, 1 -, 2 +/-); public for the tests.
    void clickSegment (int segment)
    {
        const auto wanted = segment == 0 ? 1 : segment == 1 ? 3 : 2;
        const ParameterEchoGuard::HandScope hand; // (the editor's own write: ParameterEchoGuard)
        attachment.setValueAsCompleteGesture ((float) (choice == wanted ? 0 : wanted));
    }

    void paint (juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds().toFloat().reduced (0.5f, 2.5f);
        IlanaTheme::paintWell (g, bounds, 5.0f);
        const auto lit = choice == 3 ? 1 : isEffectivelyBipolar() ? 2 : 0;

        for (int segment = 0; segment < 3; ++segment)
        {
            const auto area = segmentBounds (segment);

            if (segment == lit)
            {
                g.setColour (colour.withAlpha (0.85f));

                if (choice == 0)
                    g.drawRoundedRectangle (area.reduced (1.0f), 4.0f, 1.2f); // Auto: outlined in the source's colour.
                else
                    g.fillRoundedRectangle (area.reduced (1.0f), 4.0f);
            }

            // The signs as strokes as tall as the row's text, not the font's
            // small + - glyphs (UI review 31, item 10: they were 4 px).
            g.setColour (segment == lit ? (choice == 0 ? IlanaTheme::Ui::text : IlanaTheme::Ui::bg) : IlanaTheme::Ui::text2);
            paintSign (g, segment, area);
        }
    }

    // The arms of + and - are this long (design px); one stroke weight.
    static constexpr float signSize = 8.0f, signStroke = 1.6f;

    static void paintSign (juce::Graphics& g, int segment, juce::Rectangle<float> area)
    {
        const auto c = area.getCentre();
        const auto half = signSize * 0.5f;
        const auto bar = [&g] (float x, float y, float w, float h)
        {
            g.fillRoundedRectangle (juce::Rectangle<float> (w, h).withCentre ({ x, y }), signStroke * 0.5f);
        };

        if (segment == 0) // +
        {
            bar (c.x, c.y, signSize, signStroke);
            bar (c.x, c.y, signStroke, signSize);
        }
        else if (segment == 1) // -
        {
            bar (c.x, c.y, signSize, signStroke);
        }
        else // +/-: a smaller plus over a bar, the pair as tall as the plus
        {
            const auto small = signSize * 0.75f;
            const auto top = c.y - half + small * 0.5f - 0.5f;
            bar (c.x, top, small, signStroke);
            bar (c.x, top, signStroke, small);
            bar (c.x, c.y + half, small, signStroke);
        }
    }

    void mouseUp (const juce::MouseEvent& event) override
    {
        if (event.mods.isPopupMenu() || event.mouseWasDraggedSinceMouseDown() || event.getNumberOfClicks() > 1)
            return;

        clickSegment (juce::jlimit (0, 2, (int) (event.position.x / (float) juce::jmax (1, getWidth()) * 3.0f)));
    }

    void mouseDoubleClick (const juce::MouseEvent&) override { const ParameterEchoGuard::HandScope hand; attachment.setValueAsCompleteGesture (0.0f); }

private:
    juce::Rectangle<float> segmentBounds (int segment) const
    {
        auto area = getLocalBounds().toFloat().reduced (2.0f, 4.0f);
        const auto width = area.getWidth() / 3.0f;
        return area.withX (area.getX() + width * (float) segment).withWidth (width);
    }

    void updateTooltip()
    {
        const auto range = choice == 3 ? juce::String ("Negative: only pushes the knob down")
                                       : isEffectivelyBipolar() ? juce::String ("Bipolar: swings either side of the knob's value")
                                                                : juce::String ("Positive: only pushes the knob up");
        setTooltip ("Polarity\n" + range + (choice == 0 ? juce::String ("  (auto: the source's own range).") : juce::String (".")) +
                    "\nClick + (up), - (down) or +/- (both sides) to fix it; click the fixed one again, or double-click, for auto.");
    }

    juce::ParameterAttachment attachment;
    int choice = 0;
    bool autoBipolar = false;
    juce::Colour colour = IlanaTheme::accent();
};

// One row of the modulation matrix, bound to one slot's parameters.
class MatrixRow : public juce::Component,
                  public juce::SettableTooltipClient
{
public:
    void setMacroNames (const juce::StringArray& names)
    {
        for (int m = 0; m < names.size(); ++m)
        {
            // As every source is named (ModNames::macroName): "TONE", the
            // number only when two macros share a name.
            const auto base = "Macro " + juce::String (m + 1);
            auto text = names[m].equalsIgnoreCase (base) || names[m].isEmpty() ? base.toUpperCase() : names[m].toUpperCase();

            if (text != base.toUpperCase())
                for (int other = 0; other < names.size(); ++other)
                    if (other != m && names[other].equalsIgnoreCase (names[m]))
                        text += " (M" + juce::String (m + 1) + ")";

            const auto itemId = (int) Mod::macroSourceFor (m) + 1;

            for (auto* box : { &source, &via })
            {
                // getSelectedId() matches on the item text too, so read it
                // before renaming.
                const auto wasSelected = box->getSelectedId() == itemId;
                box->changeItemText (itemId, text);

                if (wasSelected)
                    box->setSelectedId (itemId, juce::dontSendNotification);
            }
        }
    }

    // An LFO or envelope outside its pool is greyed out in SOURCE and VIA
    // (kept in the lists, whose positions the attachments use), unless this
    // row already plays it. The "+" on the LFO and envelope pools adds one.
    void setSourcesInPatch (const std::vector<bool>& inPatch)
    {
        for (auto* box : { &source, &via })
        {
            const auto selected = box->getSelectedId();

            for (int item = 2; item <= (int) inPatch.size(); ++item)
                box->setItemEnabled (item, inPatch[(size_t) item - 1] || item == selected);
        }
    }

    bool isSourceItemEnabled (int itemId) const { return source.isItemEnabled (itemId); }

    MatrixRow (IlanaSynthAudioProcessor& p, int slotIndexIn)
        : processorRef (p),
          slotIndex (slotIndexIn),
          curve (*p.apvts.getParameter (p.getModSlotParamId (slotIndexIn, "curve")), p, slotIndexIn),
          polarity (*p.apvts.getParameter (p.getModSlotParamId (slotIndexIn, "pol")))
    {
        const auto id = [this] (const char* field) { return processorRef.getModSlotParamId (slotIndex, field); };

        // Sources by their one name, grouped as everywhere else.
        MatrixMenus::fillSources (source, p, true);
        MatrixMenus::fillSources (via, p, true);
        via.setTextWhenNothingSelected ("none");
        MatrixMenus::fillDestinations (destination);

        source.setTooltip ("Source\nWhat moves the destination.");
        via.setTooltip ("Via (aux)\nA second source that scales this routing: e.g. the mod wheel fading an LFO in.  "
                        "None leaves the amount as set.");

        viaButton.setQuiet (true); // (no row uses VIA until one says so: setViaExpanded)
        // Until a via source is set, VIA is an empty dashed "+" (the
        // destination's "+" style) and opens the same list.
        viaButton.setTooltip ("Via (aux)\nScale this routing by a second source (the mod wheel fading an LFO in, say).");
        viaButton.onClick = [this]
        {
            via.getRootMenu()->showMenuAsync (IlanaTheme::menuOptions (&viaButton),
                                              [safeThis = juce::Component::SafePointer<MatrixRow> (this)] (int result)
                                              {
                                                  if (safeThis != nullptr && result > 0)
                                                      safeThis->via.setSelectedId (result, juce::sendNotificationSync);
                                              });
        };
        destination.setTooltip ("Destination\nWhat gets modulated.");

        amount.setSliderStyle (juce::Slider::LinearHorizontal);
        amount.setTextBoxStyle (juce::Slider::TextBoxRight, false, 44, 16);
        amount.setTooltip ("Amount\nHow far the destination moves.  Negative values invert.  Double-click to zero.  "
                           "The bar under it shows what the routing adds right now.");
        amount.setDoubleClickReturnValue (true, 0.0);

        bypass.setClickingTogglesState (true);
        bypass.getProperties().set ("switch", true);
        bypass.setTooltip ("Switch this routing on or off without losing its settings.");

        stereo.setClickingTogglesState (true);
        stereo.setTooltip ("Stereo\nOn: the left and right sides get opposite amounts (the sign flips on the right), "
                           "so the sound spreads across the stereo field.  Works on filter cutoff, resonance, morph and drive, "
                           "on a wavetable oscillator's FRAME and WARP, and on a physical string's decay, damping, stiffness, "
                           "excite position, hammer and bow pressure.");

        remove.setButtonText (juce::String::fromUTF8 ("\xc3\x97"));
        remove.setTooltip ("Remove this routing");
        remove.onClick = [this] { processorRef.performEdit ("Remove modulation", [this] { processorRef.clearModSlot (slotIndex); }); };

        for (auto* component : std::initializer_list<juce::Component*> { &bypass, &source, &via, &viaButton, &amount, &curve,
                                                                          &polarity, &stereo, &destination, &remove })
            addAndMakeVisible (component);

        auto& state = p.apvts;
        sourceAttachment = std::make_unique<IdComboAttachment> (*state.getParameter (id ("src")), source);
        viaAttachment = std::make_unique<IdComboAttachment> (*state.getParameter (id ("aux")), via);
        destinationAttachment = std::make_unique<IdComboAttachment> (*state.getParameter (id ("dst")), destination);
        amountAttachment = std::make_unique<HeldSliderAttachment> (state, id ("amt"), amount);
        // The amount reads as the share of the knob's range the route
        // covers: a bipolar route's 100 % is the whole range (Mod::shownPercent).
        // Typed numbers mean the same.
        amount.textFromValueFunction = [this] (double value)
        {
            const auto percent = Mod::shownPercent ((float) value, polarity.isEffectivelyBipolar());
            return (percent > 0 ? "+" : "") + juce::String (percent) + "%";
        };
        amount.valueFromTextFunction = [this] (const juce::String& text)
        {
            return (double) juce::jlimit (-1.0f, 1.0f, Mod::depthFromShownPercent (text.retainCharacters ("-+0123456789.").getFloatValue(),
                                                                                    polarity.isEffectivelyBipolar()));
        };
        polarity.onChange = [this] { amount.updateText(); };
        amount.updateText();
        amount.addMouseListener (this, true); // right-click: polarity and typed amount
        // A left-click anywhere on the row (its number, the gaps, any of its
        // controls) also shows its curve in the dock: the small curve was the
        // only way in (ilana 2026-11-12). The curve keeps its own click (it
        // opens and closes), and the cross only removes.
        addMouseListener (&rowClick, true);
        stereoAttachment = std::make_unique<juce::ButtonParameterAttachment> (*state.getParameter (id ("stereo")), stereo);
        bypassAttachment = std::make_unique<ReverseButtonAttachment> (*state.getParameter (id ("byp")), bypass);
    }

    ~MatrixRow() override { removeMouseListener (&rowClick); }

    int getSlotIndex() const { return slotIndex; }
    int getDisplayNumber() const { return displayNumber; }
    bool isDuplicate() const { return duplicateOf.isNotEmpty(); }
    CurveControl& getCurve() { return curve; }
    PolarityToggle& getPolarity() { return polarity; }
    juce::ComboBox& getSourceBox() { return source; }
    juce::ComboBox& getDestinationBox() { return destination; }
    // Why the routing does nothing now (its module is off), or empty.
    const juce::String& getIdleReason() const { return idleReason; }

    // The "!" of a repeated routing: the page offers to merge it.
    std::function<void (int slot)> onDuplicateClicked;
    // A left-click anywhere on the row: the page shows its curve.
    std::function<void (int slot)> onRowClicked;
    // (The listener that sees those clicks, for the tests.)
    juce::MouseListener& getRowClickListener() { return rowClick; }
    // A right-click on the row (not on a control): the page's row menu.
    std::function<void (int slot)> onRowMenu;
    // The menu's items without the menu (1 duplicate, 2 show destination,
    // 3 solo, 4 remove); the page sets it, the tests call it.
    std::function<void (int choice)> onRowMenuChoice;
    juce::Button& getBypassButton() { return bypass; }
    juce::Button& getStereoButton() { return stereo; }
    // Opens the destination list (a duplicated row picks its new target).
    void showDestinationList() { destination.showPopup(); }

    // The row whose remap the dock shows is outlined.
    void setSelected (bool shouldBeSelected)
    {
        if (selected != shouldBeSelected)
        {
            selected = shouldBeSelected;
            repaint();
        }
    }

    // The row's number in the list (1..n as shown; the slot stays in the
    // tooltip) and the other rows with the same source and destination.
    void setDisplayNumber (int number, const juce::String& duplicateRows)
    {
        if (number == displayNumber && duplicateRows == duplicateOf)
            return;

        displayNumber = number;
        duplicateOf = duplicateRows;
        updateTooltip();
        repaint();
    }

    // VIA takes its full width only while some row uses it.
    void setViaExpanded (bool shouldExpand)
    {
        if (viaExpanded != shouldExpand)
        {
            viaExpanded = shouldExpand;
            viaButton.setQuiet (! viaExpanded);
            resized();
        }
    }

    void refresh()
    {
        const auto slot = processorRef.readModSlot (slotIndex);
        const auto hasVia = slot.aux != Mod::Source::None;

        via.setVisible (hasVia);
        viaButton.setVisible (! hasVia);
        polarity.setAutoBipolar (Mod::isBipolarSource (slot.source));

        const auto colour = slot.source != Mod::Source::None ? modSourceColour ((int) slot.source) : IlanaTheme::accent();

        if (colour != lastColour)
        {
            lastColour = colour;
            // The row's switch takes the source's colour, as the design draws
            // it (the dock's chips and the matrix agree on a source's colour).
            bypass.getProperties().set ("switchColour", (int) colour.getARGB());
            bypass.repaint();
            // SOURCE reads in its source's colour, outlined with it, as the
            // design draws the row.
            source.setColour (juce::ComboBox::outlineColourId, IlanaTheme::Ui::line);
            source.setColour (juce::ComboBox::backgroundColourId, IlanaTheme::Ui::raised);
            source.setColour (juce::ComboBox::textColourId, IlanaTheme::Ui::text);
            source.repaint();
            amount.setColour (juce::Slider::rotarySliderFillColourId, colour);
            curve.setColour (IlanaTheme::Ui::text2);
            polarity.setColour (IlanaTheme::Ui::text2);
        }

        // STEREO only where a destination can split left and right: elsewhere the cell is left
        // empty, so the chips that do something stand out (UI review 31, item 42; it was a greyed
        // chip on most rows, and lit on every row before UI review 27).
        const auto stereoAllowed = slot.destination >= 0 && Mod::canBeStereoAnywhere (slot.destination);
        if (stereo.isVisible() != stereoAllowed)
        {
            stereo.setEnabled (stereoAllowed);
            stereo.setVisible (stereoAllowed);
        }

        // A route with no source does nothing: its switch is drawn off and
        // can't be pressed until a source is picked (UI review 31, item 5).
        const auto sourceless = slot.source == Mod::Source::None;
        if (const auto lit = ! sourceless && ! slot.bypass; bypass.getToggleState() != lit || bypass.isEnabled() == sourceless)
        {
            bypass.setToggleState (lit, juce::dontSendNotification);
            bypass.setEnabled (! sourceless);
        }

        curve.refresh();
        // An operator's level by its name on the pages (UI review 8, I8-2).
        ModNames::nameOperatorTrims (destination, processorRef);
        liveValue = slot.isActive() ? Mod::shape (slot, processorRef.getSourceDisplayValue ((int) slot.source)) * slot.depth : 0.0f;
        active = slot.isActive();

        // A routing into a module that is off can't be heard: the row dims
        // and says why (UI review 6, S6-15 / V5-20).
        const auto idle = slot.source != Mod::Source::None ? ModNames::whyDestinationIsIdle (processorRef, slot.destination) : juce::String();

        if (idle != idleReason)
        {
            idleReason = idle;
            destination.setTooltip ("Destination\nWhat gets modulated."
                                    + (idle.isNotEmpty() ? "\nNo effect now: " + idle + "." : juce::String()));
            updateTooltip();

            for (auto* component : std::initializer_list<juce::Component*> { &source, &via, &viaButton, &amount, &curve, &polarity, &destination })
                component->setAlpha (idle.isNotEmpty() ? IlanaTheme::dimmedAlpha : 1.0f);
        }

        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds().toFloat().reduced (0.0f, 2.0f);
        const auto idle = idleReason.isNotEmpty();

        // Flat row; the source's colour marks its left edge.
        // (Every other row a shade lighter: a long list reads in lines, review 12, S12-9.)
        g.setColour (IlanaTheme::Ui::panel
                         .interpolatedWith (juce::Colours::white, displayNumber % 2 == 0 ? 0.025f : 0.0f));
        g.fillRoundedRectangle (bounds, 5.0f);
        g.setColour (selected ? lastColour.withAlpha (0.8f) : IlanaTheme::Ui::line);
        g.drawRoundedRectangle (bounds.reduced (0.5f), 5.0f, selected ? 1.5f : 1.0f);
        g.setColour (lastColour.withAlpha (active && ! idle ? 0.9f : 0.3f));
        g.fillRoundedRectangle (bounds.withWidth (3.0f).reduced (0.0f, 6.0f).translated (1.0f, 0.0f), 1.5f);

        // The row number; a second routing of the same source to the same
        // destination is marked in amber, and clicking it offers a merge.
        const auto numberArea = numberBounds();

        if (isDuplicate())
        {
            g.setColour (amber().withAlpha (numberHover ? 0.4f : 0.22f));
            g.fillRoundedRectangle (numberArea.toFloat().reduced (1.0f, 5.0f), 4.0f);
            g.setColour (amber());
        }
        else
        {
            g.setColour (active ? IlanaTheme::Ui::text2 : IlanaTheme::Ui::text3);
        }

        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::label, true));
        g.drawText (juce::String (displayNumber) + (isDuplicate() ? "!" : ""), numberArea, juce::Justification::centred);

        // (No arrow before the destination: the unlabelled mark said nothing
        // the column heads don't, S7-35. A dimmed row says why in its tooltip.)
    }

    // The live bar: what the routing adds right now, drawn in the amount
    // slider's track from zero, as wide as the track and brighter than the
    // amount's own fill, ending in a white tick (Vital's matrix shows the
    // same; UI review 6, V6-22).
    void paintOverChildren (juce::Graphics& g) override
    {
        if (! active || std::abs (liveValue) < 0.002f)
            return;

        const auto track = amountTrack();
        const auto zeroX = track.getCentreX();
        const auto liveX = zeroX + juce::jlimit (-1.0f, 1.0f, liveValue) * track.getWidth() * 0.5f;
        const auto bar = juce::Rectangle<float>::leftTopRightBottom (juce::jmin (zeroX, liveX), track.getY() - 1.0f,
                                                                    juce::jmax (zeroX, liveX), track.getBottom() + 1.0f);
        const auto idle = idleReason.isNotEmpty();
        g.setColour (IlanaTheme::Ui::bg.withAlpha (0.6f));
        g.fillRoundedRectangle (bar.expanded (0.0f, 1.0f), 3.0f);
        g.setColour (lastColour.interpolatedWith (juce::Colours::white, 0.3f).withAlpha (idle ? 0.35f : 0.95f));
        g.fillRoundedRectangle (bar, 2.5f);
        g.setColour (juce::Colours::white.withAlpha (idle ? 0.4f : 0.95f));
        g.fillRoundedRectangle (juce::Rectangle<float> (2.0f, bar.getHeight() + 6.0f).withCentre ({ liveX, bar.getCentreY() }), 1.0f);
    }

    void mouseDown (const juce::MouseEvent& event) override
    {
        // The row's own menu: a right-click on its number or between its
        // controls (UI review 31, item 33).
        if (event.mods.isPopupMenu() && event.originalComponent == this)
        {
            if (onRowMenu != nullptr)
                onRowMenu (slotIndex);
            return;
        }

        if (! event.mods.isPopupMenu() || ! (event.originalComponent == &amount || amount.isParentOf (event.originalComponent)))
            return;

        const auto current = polarity.getChoice();
        juce::PopupMenu menu;
        menu.addItem (1, "Polarity: positive (up)", true, current == 1);
        menu.addItem (2, "Polarity: negative (down)", true, current == 3);
        menu.addItem (3, "Polarity: bipolar (both sides)", true, current == 2);
        menu.addItem (4, "Polarity: auto (the source's range)", true, current == 0);
        menu.addSeparator();
        menu.addItem (5, "Type an amount...");
        menu.showMenuAsync (IlanaTheme::menuOptions (&amount),
                            [safe = juce::Component::SafePointer<MatrixRow> (this)] (int result)
                            {
                                if (safe == nullptr || result == 0)
                                    return;

                                if (result == 5)
                                    safe->amount.showTextBox();
                                else
                                    safe->polarity.setChoice (result == 1 ? 1 : result == 2 ? 3 : result == 3 ? 2 : 0);
                            });
    }

    void mouseMove (const juce::MouseEvent& event) override { setNumberHover (isDuplicate() && numberBounds().contains (event.getPosition())); }
    void mouseExit (const juce::MouseEvent&) override { setNumberHover (false); }

    void mouseUp (const juce::MouseEvent& event) override
    {
        if (isDuplicate() && numberBounds().contains (event.getPosition()) && ! event.mouseWasDraggedSinceMouseDown()
            && onDuplicateClicked != nullptr)
            onDuplicateClicked (slotIndex);
    }

    // Column layout shared with the header labels. VIA is narrow (a "+")
    // until some row uses it.
    struct Columns
    {
        static constexpr int number = 30, bypass = 34, source = 150, viaWide = 120, viaNarrow = 32, viaPill = 32,
                             amountBase = 158, curve = 50, polarity = 76, stereo = 60, destination = 216, remove = 24, gap = 6;
        static int via (bool expanded) { return expanded ? viaWide : viaNarrow; }
        // While no row uses VIA its column is a small "+" and the AMOUNT slider, the control people drag, takes the width (S14-2).
        static int amount (bool viaExpanded) { return amountBase + (viaExpanded ? 0 : viaWide - viaNarrow); }
    };

    static constexpr int rowHeight = 28;

    void resized() override
    {
        // A taller row (few routings fill the page: V8-20) keeps its controls
        // at their size, centred.
        auto area = getLocalBounds().withSizeKeepingCentre (getWidth(), juce::jmin (getHeight(), rowHeight + 2)).reduced (0, 3);
        area.removeFromLeft (Columns::number);
        bypass.setBounds (area.removeFromLeft (Columns::bypass).withSizeKeepingCentre (32, 18));
        area.removeFromLeft (Columns::gap * 2);
        source.setBounds (area.removeFromLeft (Columns::source));
        area.removeFromLeft (Columns::gap);
        const auto viaArea = area.removeFromLeft (Columns::via (viaExpanded));
        via.setBounds (viaArea);
        viaButton.setBounds (viaArea.withWidth (juce::jmin (viaArea.getWidth(), Columns::viaPill)).reduced (0, 2));
        area.removeFromLeft (Columns::gap * 2);
        amount.setBounds (area.removeFromLeft (Columns::amount (viaExpanded)));
        area.removeFromLeft (Columns::gap);
        curve.setBounds (area.removeFromLeft (Columns::curve));
        area.removeFromLeft (Columns::gap);
        polarity.setBounds (area.removeFromLeft (Columns::polarity));
        area.removeFromLeft (Columns::gap);
        stereo.setBounds (area.removeFromLeft (Columns::stereo).reduced (0, 2));
        area.removeFromLeft (Columns::gap * 2);
        // (DESTINATION takes the row's spare width, the cross at the row's end: no empty column after it, UI review 26.)
        destination.setBounds (area.removeFromLeft (juce::jmax (Columns::destination, area.getWidth() - Columns::gap - Columns::remove - 4)));
        area.removeFromLeft (Columns::gap);
        remove.setBounds (area.removeFromLeft (Columns::remove));
    }

    static juce::Colour amber() { return juce::Colour (0xffffb020); }

private:
    juce::Rectangle<int> numberBounds() const { return { 4, 0, 24, getHeight() }; }

    // The amount slider's track, in row coordinates.
    juce::Rectangle<float> amountTrack()
    {
        const auto layout = amount.getLookAndFeel().getSliderLayout (amount);
        return layout.sliderBounds.toFloat().translated ((float) amount.getX(), (float) amount.getY())
            .withSizeKeepingCentre ((float) layout.sliderBounds.getWidth(), 6.0f);
    }

    void setNumberHover (bool hover)
    {
        if (hover != numberHover)
        {
            numberHover = hover;
            setMouseCursor (hover ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
            repaint();
        }
    }

    void updateTooltip()
    {
        setTooltip ("Slot " + juce::String (slotIndex + 1)
                    + (duplicateOf.isNotEmpty() ? "\nSame source and destination as row " + duplicateOf
                                                      + ": the two add up.  Click the ! to merge them into one row."
                                                : juce::String())
                    + (idleReason.isNotEmpty() ? "\nNo effect now: " + idleReason + "." : juce::String()));
    }

    // The bypass parameter is "off = active", but the button reads as a
    // power switch: lit means the routing is on.
    struct ReverseButtonAttachment
    {
        ReverseButtonAttachment (juce::RangedAudioParameter& parameterIn, juce::Button& buttonIn)
            : button (buttonIn),
              attachment (parameterIn, [this] (float value) { button.setToggleState (value < 0.5f, juce::dontSendNotification); },
                          nullptr)
        {
            button.onClick = [this] { const ParameterEchoGuard::HandScope hand; attachment.setValueAsCompleteGesture (button.getToggleState() ? 0.0f : 1.0f); };
            attachment.sendInitialUpdate();
        }

        juce::Button& button;
        juce::ParameterAttachment attachment;
    };

    IlanaSynthAudioProcessor& processorRef;
    struct RowClick : juce::MouseListener
    {
        explicit RowClick (MatrixRow& r) : row (r) {}
        void mouseDown (const juce::MouseEvent& event) override
        {
            const auto* hit = event.originalComponent;
            if (event.mods.isPopupMenu() || hit == &row.remove || hit == &row.curve || row.curve.isParentOf (hit)
                || row.onRowClicked == nullptr)
                return;
            row.onRowClicked (row.slotIndex);
        }
        MatrixRow& row;
    };

    int slotIndex;
    RowClick rowClick { *this };
    juce::TextButton bypass, remove, stereo { "STEREO" }; // (full words: Impeccable re-score toward 35)
    std::unique_ptr<juce::ButtonParameterAttachment> stereoAttachment;
    DashedAddButton viaButton { "+", "VIA" };
    juce::ComboBox source, via, destination;
    juce::Slider amount;
    CurveControl curve;
    PolarityToggle polarity;
    std::unique_ptr<IdComboAttachment> sourceAttachment, viaAttachment, destinationAttachment;
    std::unique_ptr<HeldSliderAttachment> amountAttachment;
    std::unique_ptr<ReverseButtonAttachment> bypassAttachment;
    juce::Colour lastColour = IlanaTheme::accent();
    juce::String idleReason;
    float liveValue = 0.0f;
    bool active = false;
    bool viaExpanded = false;
    bool selected = false;
    bool numberHover = false;
    int displayNumber = 0;
    juce::String duplicateOf;
};
