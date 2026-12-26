# UI conventions

The rules every page follows, so a control looks and reads the same wherever it is (UI review 7, I7-35 to I7-37, V7-36). Most are built into the shared widgets in `src/gui/` (named below), so a page gets them by using those widgets.

## On/off switches
- **A card's own module** (WEST, BODY, VECTOR, SUB + NOISE, an FX card, an oscillator): the switch sits in the card header, at the right (`IlanaTheme::cardSwitchBounds`).
- **A tabbed card's engines** (SEQ's ARP / PROB SEQ / CLIP, the FM operators): the engine's switch is in its tab, not in the body. Where a click in the tab is the engine's power (`CardTabs::onToggle`, SEQ's PATTERN tabs), the tab draws a small switch left of its name, clicked apart from the tab itself; otherwise the tab shows the on dot (below).
- **A part inside a card** (SNAP TO KEY, STRUM, SPRAY): a switch in its sub-box header, with the state word after it.
- Never state "on" or "off" in text without a switch beside it.

## The on dot
- Every tab that names something that can be switched on or off shows one indicator: a lit dot with a halo while on, a quiet ring while off (`IlanaTheme::paintOnDot`, used by `CardTabs`, `StateTabs` and the FM operator pills), or, in a `CardTabs` with `onToggle`, the tab's switch in its place.
- Tabs that name things that are always on (AMP ENV / FILT ENV, F1 / F2) have no dot.

## Captions and hints
- **Header captions** (a card's or a section's subtitle): lower-case fragments, no full stop ("rows modulate columns", "same controls as its OSC card"). `paintCardHeader` and `paintSectionTitle` apply this (`IlanaTheme::captionFragment`).
- **Hints under or beside a control**: full sentences with a full stop ("Drag the graph's points: across for time, up or down for level.").
- Tooltips: the control's name on the first line, then sentences.

## Casing
- Names of modules and sources are upper case in labels, chips, tabs and combos: AMP ENV, FILT ENV, OSC 1, LFO 2, OP ENV.
- Sentence case only for prose: hints, tooltips, dialog text, menu items that are actions ("Reset to default").
- Values keep their own case in menus and pills: waveform and mode names (Sine, Square, Saw, Wavetable, Poly) and units (-1 Oct) are values, not names, so SUB's pills and the strips' menus stay as they are (review 14, V14-15).
- Values keep their units' own case (ms, dB, Hz, ×1.00).
- Buttons say what they do in upper case everywhere, dialogs included: SAVE, CANCEL, LOAD ANYWAY, SAVE AND LOAD, GOT IT (UI review 8, S8-23). Check boxes are sentences ("Don't show this again"), the same words wherever the same tick appears.

## Separators
- Parts of a status line or a summary are joined with a middle dot " · " ("VECTOR OFF · switch on to mix the corners", "3 VOICES · 12 ct · 50% WIDTH"), never a spaced hyphen (UI review 8, I8-35).
- A missing or switched-off part in a label reads "OSC 4: none", "OSC 2: off", not in parentheses.

## Text that may not fit
- All fitted text goes through `IlanaTheme::drawFitted` (labels, knob values and menus get it from the look and feel): a line that is too long first shrinks, down to the passive floor (the interactive floor for buttons, menus and values), then is cut with an ellipsis. It is never condensed sideways (JUCE's `drawFittedText` with a horizontal scale under 1), which read as a broken font (UI review 8, V8-12, I8-25).
- The UI test paints every page on three patches at 100 % and 75 % and fails on any cut text; it also fails if `drawFittedText` appears anywhere in `src/` but the helper.

## On dots and cards without a switch
- A tab for something with no switch of its own (VOICE, SOUNDBOARD) has no on dot (`StateTabs::Item::dot`), rather than a dot lit by "some value is above zero" (UI review 8, I8-21). An off oscillator's tab only puts its dot out; it doesn't also say OFF.
- A card without a family colour (OUTPUT, SIGNAL FLOW) has no tag in its title: a grey dot read as "switched off" (`IlanaTheme::hasFamilyColour`, I8-32).

## Page switches
- Every tab is one page (PLAY, VECTOR, MATRIX, FM, SEQ, FX, PATCH, and INPUT on the effect build); the old PHYSICAL, OSC, FILTER, ENV / LFO and MOD tabs were folded into PLAY and the source pop-ups. The tabs stand in the one top bar, left of the preset (2026-12-23).

## PLAY, "Side by side" (ilana's pick, 2026-12-23)
- An oscillator picture always shows its `2D | 3D` switch (ilana 2026-12-26: "2d view for oscillators is gone"); the choice is kept per oscillator in the settings. A view or a tool never hides until the mouse is over it.
- One column per oscillator, three in view; a fourth brings the slider under them. Nothing folds and no column shrinks. The column shows what is played most; the rest is in its "..." menu and under "All controls" (one wide card over the page, `OscFullView`).
- A stage that is off is a quiet "+ Warp" link; picking from its list turns it on and the link becomes the menu.
- Cards are a plain panel with no outline; a picture runs edge to edge. Menus in a card are bare words with a chevron.
- Only live things have colour: an oscillator's name, its picture and its rings; SUB, NOISE and the bottom bar are neutral.
- What a control says stays in its tooltip; the live value line shows over the tabs while a knob moves.
- The column pictures follow ilana's mockup in detail (2026-12-24, "the mockup had a bunch of stuff that looked better"): graph handles are hollow rings that always show, the playing spot is a white dot, the traces are thick over a stronger fill; no badge or "+N" beside a knob until the mouse is on it; "+" links are packed to the left, and when no column has a stage on, the wave pictures take the freed height; names that are not picked are regular weight.

## The other pages (ilana's "Build all six", 2026-12-24)
- Every page uses `PageLook`: cards 10 px apart, a title line with the name at the left and quiet words at the right, 13 to 17 px text. Things a click adds are "+ Name"; actions are plain words ("Reset", "Fit", "Remove"); a menu is its small name, its value and a chevron.
- Knobs are rings with the value inside and the name under them, menus and switches on the line above; an FX column and a PATCH window order them the same way (`WindowLook`, `FxPage::packControl`).
- Section titles keep capitals (FILTER 1, SPRAY); buttons, menu words and captions in pictures are sentence case.
- An effect's small picture is `FxGlyphs`, the same on FX, PATCH and the "Add effect" list.
- Compare with the picture at the picture's own sound before calling a page done.

## Windows, pop-ups and menus (ilana's "Build all of it, both synths", 2026-12-26)
- A window is a plain card with a soft shadow (`FloatShadow`) and no outline: its name at the left, its few words and a cross at the right. Its parts come from `WindowParts`: one filled button for the main action, plain words for the rest, a switch after its words, dark wells for fields.
- A browser (presets, wavetables, samples) or an editor (zones, wavetable) stands over the page at `IlanaTheme::windowArea`, under the title row; groups with their counts go down the left side. Escape, the cross and a press outside close it.
- A right-click menu opens with what was clicked, in its own colour, and its value at the right (`MenuLook::addTitle`). What it holds reads "name, amount"; each item is a sentence-case word, a shortcut or a value stands quietly at the right. Open menus with `MenuLook::show`, which drops empty sections and doubled lines.
- After a rethink of the look, list every page, window, pop-up and menu, and every control that only showed on hover, before calling it done.

## Vocabulary: one name for one thing (UI review 10, I10-3, I10-13)
- **RANDOMISE** (the dice): scramble the parameters. The header's dice menu randomises the patch or a part of it; the FX page's dice (tooltip "Randomise FX") the chain. **Random** (the preset browser) is a different action: it loads an existing preset from the list shown.
- **SAVE** is the patch (header SAVE, "Save as..." in the browser); **SAVE CHAIN / LOAD CHAIN** is the FX chain's file. A button that writes or reads a chain says CHAIN.
- **KEYBOARD** is the on-screen keyboard (the header button); **KEYS** is the SEQ chain's input node only (the preset category is a browser filter, not a control). The OSC strip's acoustic-keys tab is **SOUNDBOARD** and its drone strings **STRINGS**, the nouns the signal flow uses.
- **VOICE** is how notes are shared out (mode, voices, bend, glide) and lives in one place: the bottom bar. The header's VOICES count and the settings menu's "Voice mode (bottom bar)..." open its mode menu; there is no second menu. **UNISON** is the oscillator's stack of detuned copies only (its card's row); the spread, phase and drift every voice shares sit beside the voice settings in the same VOICE tab (review 14, V14-9).
- A DX7 operator shows one level, **OUTPUT**. The oscillator's own level into the voice is **VOICE LEVEL** (OSC page, WAVE row).
- A button that opens a file chooser says **LOAD...**; one that jumps to another page is **EDIT <WHAT> ›** (`styleJumpLink`; the cards' header link `CardTabs` draws is the same words, "EDIT ›").
- Oscillator pickers are `OscPicker` everywhere (a coloured dot and "OSC n", the number alone when the header is tight); no page draws its own.
- A menu beside a switch lists only what is on: the "Off" choice stays in the parameter (indices never change) but the switch is the only off; while the switch is off the menu reads the choice it will bring back.
- **Operator** is a kind of oscillator (like WAVETABLE or SAMPLE), never a second name: a DX7 operator is **OSC n** on every page, "OSC n . OPERATOR" on FM's card, and the OSC picker's tag is always the engine (WAVETABLE, OPERATOR, SAMPLE...); the role (OUT, MOD -> 2) is in the tab's tooltip and the FM pill (review 13, I13-1, I13-2).
- **Patch** is the sound you are editing ("New patch", "Random patch", "replace an edited patch"); **preset** is the saved file ("Save preset as", Random). **Resample** is what the OSC header's RESAMPLE button and menu say; "bounce" is the code's name for it (`Bounce.cpp`) (I13-13, I13-14).
