#include "BoxView.h"
#include "BoxKnobs.h"
#include "Capture.h"
#include "Module.h"
#include "Mutate.h"
#include "PinStyle.h"
#include "SampleCache.h"
#include "compiler/Split.h"

#include "gui/AnimationUtils.h"
#include "gui/HeldSliderAttachment.h"
#include "dsp/FmAlgorithms.h"
#include "gui/IlanaLookAndFeel.h"
#include "gui/MenuLook.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace ilm
{
using namespace IlanaTheme;

namespace
{
constexpr int menuRowHeight = 26, textRowHeight = 20, stepRowHeight = 80, wordRowHeight = 24;
constexpr int smallKnob = 46, bigKnob = 54; // the ring with room round it for modulators' arcs
constexpr int topPad = 4, bottomPad = 12;
const juce::Colour screenLine { 0xff0a0b0e };

float textWidth (const juce::Font& f, const juce::String& t) { return juce::GlyphArrangement::getStringWidth (f, t); }
juce::Font titleFont() { return juce::Font (font (TextSize::large, true)); }
juce::Font titleMenuFont() { return juce::Font (font (TextSize::title)); }
juce::Font wordFont() { return juce::Font (font (TextSize::body)); }

// A knob's name that fits its cell: the name, else a fixed short form (never
// squeezed, never cut with an ellipsis).
juce::String fittingLabel (const juce::String& name, float room)
{
    const auto f = BoxLook::labelFont();
    auto fits = [&f, room] (const juce::String& t) { return textWidth (f, t) <= room; };
    if (fits (name)) return name;
    static const std::pair<const char*, const char*> shorts[] {
        { "RESONANCE", "RESO" }, { "FEEDBACK", "FEEDBK" }, { "MATERIAL", "MATER" }, { "THRESHOLD", "THRESH" }, { "KEYTRACK", "KEYTRK" },
        { "HARDNESS", "HARD" }, { "STIFFNESS", "STIFF" }, { "POSITION", "POS" }, { "PRESSURE", "PRESS" }, { "DISTANCE", "DIST" },
        { "VELOCITY", "VEL" }, { "FREQUENCY", "FREQ" }, { "CROSSFADE", "XFADE" }, { "TRANSPOSE", "TRANSP" }, { "SYMMETRY", "SYMM" },
        { "REGISTER", "REGIST" }, { "EXCITER", "EXC" }, { "OUTPUT", "OUT" }, { "AMOUNT", "AMT" }, { "RANDOM", "RND" }, { "ATTACK", "ATK" },
        { "RELEASE", "REL" }, { "SUSTAIN", "SUS" }, { "DAMPING", "DAMP" }, { "COUPLING", "COUPLE" }, { "FEEDBK", "FB" }, { "MACRO ", "M" },
        { "LEVEL", "LVL" }, { "RATIO", "RAT" }, { "DENSITY", "DENS" }, { "SPREAD", "SPRD" }, { "DELAY", "DLY" }, { "STRING", "STR" } };
    auto t = name;
    for (auto& [from, to] : shorts)
    {
        t = t.replace (from, to);
        if (fits (t)) return t;
    }
    return t;
}
} // namespace

struct BoxView::Control
{
    enum class Place { rows, title, picture, foot, power, none }; // where on the card
    int param = 0;          // -1: a plugin macro knob (not a box knob)
    bool knob = false;
    Place place = Place::rows;
    bool shown = false;
    juce::String label;     // capitals
    std::unique_ptr<juce::Component> comp;
    std::unique_ptr<HeldSliderAttachment> attachment;
    juce::Rectangle<int> labelArea;
    std::vector<int> steps; // a step row: its params in order (param = the first)

    Knob* asKnob() const { return dynamic_cast<Knob*> (comp.get()); }
    TextMenu* asMenu() const { return dynamic_cast<TextMenu*> (comp.get()); }
    SwitchRow* asSwitch() const { return dynamic_cast<SwitchRow*> (comp.get()); }
};

juce::Colour BoxView::colourFor (const KindDef& k)
{
    if (k.id == "sub" || k.id == "noise") return juce::Colour (0xffd9b36a);
    if (k.id == "lfo") return juce::Colour (0xffff5fa2);
    if (k.id == "env") return juce::Colour (0xffff5a4a);
    if (k.id == "mseg") return juce::Colour (0xffffd166);
    if (k.id == "vector") return juce::Colour (0xff35c8ff);
    if (k.id == "macros") return juce::Colour (0xffff8a63);
    if (k.fxType != 0 || k.category == "Effects") return juce::Colour (0xfff09a62);
    if (k.category == "Oscillators") return juce::Colour (0xfff2b83d);
    if (k.category == "Filters") return juce::Colour (0xffb46bff);
    if (k.category == "Notes") return juce::Colour (0xff9be15d);
    if (k.category == "Outputs") return juce::Colour (0xff3fc4e0);
    if (k.category == "Shapers") return juce::Colour (0xff8fd0ff);
    if (k.category == "Modulators") return juce::Colour (0xffc08bff);
    return juce::Colour (0xffdfe3ea);
}

BoxView::BoxView (Canvas& c, const ModuleState& state)
    : canvas (c), id (state.id), kind (findKind (state.kind)), plan (cardPlan (*findKind (state.kind)))
{
    addMouseListener (&hover, true);
    perNote = state.perNote;
    data = state.data;
    title = juce::String (state.label.empty() ? kind->name : state.label).toUpperCase();
    tint = Ui::text;
    if (kind->takesFile)
    {
        fileButton.setButtonText (fileName());
        fileButton.setTooltip (kind->id == "dx7" ? "The DX7 bank this box plays: click for the DX7's ROM banks or Load..., or drop a .syx bank on the box."
                                                 : "The file this box plays: click for the factory sounds or Load..., or drop a WAV, AIFF, FLAC, SF2 or SFZ on the box.");
        fileButton.onClick = [this] { fileMenu(); };
        addAndMakeVisible (fileButton);
    }
    if (kind->id == "code")
    {
        fileButton.setButtonText ("EDIT CODE");
        fileButton.setTooltip ("Write this box's DSP in Faust (double-click the box too)");
        fileButton.onClick = [this] { openCode(); };
        addAndMakeVisible (fileButton);
        startTimerHz (4); // its status (compiled, or Faust's error)
    }
    for (auto& p : kind->params)
    {
        const auto it = state.params.find (p.id);
        values[p.id] = it != state.params.end() ? it->second : p.def;
    }
    if (kind->id == "env" || kind->id == "lfo" || kind->id == "mseg" || showsLevel()) startTimerHz (30);
    build();
}

BoxView::~BoxView()
{
    removeMouseListener (&hover);
    if (canvas.getHoverBox() == id) canvas.setHoverBox (0);
}

void BoxView::setIdentity (const juce::String& newTitle, juce::Colour newColour)
{
    if (newTitle == title && newColour == tint) return;
    const bool recolour = newColour != tint;
    title = newTitle;
    tint = newColour;
    if (recolour)
    {
        // (the picture and the step bars take their colour when they are made)
        if (kind->fxType != 0) fxPicture.reset();
        build();
    }
    else layoutCard();
}

void BoxView::glitch()
{
    if (lod >= 2) return;
    glitchUntil = juce::Time::getMillisecondCounterHiRes() + 150.0;
    repaint();
}

void BoxView::paintOverChildren (juce::Graphics& g)
{
    if (juce::Time::getMillisecondCounterHiRes() >= glitchUntil) return;
    // The picture tears: a few bands slid sideways in the box colour and its opposite.
    const auto pic = pictureArea();
    auto& rnd = juce::Random::getSystemRandom();
    const auto other = juce::Colour::fromHSV (std::fmod (tint.getHue() + 0.5f, 1.0f), tint.getSaturation(), tint.getBrightness(), 1.0f);
    for (int i = 0; i < 4; ++i)
    {
        const float y = pic.getY() + rnd.nextFloat() * (pic.getHeight() - 6.0f), h = 1.0f + rnd.nextFloat() * 5.0f;
        const float dx = (rnd.nextFloat() - 0.5f) * 10.0f;
        g.setColour ((i % 2 == 0 ? tint : other).withAlpha (0.4f));
        g.fillRect (juce::Rectangle<float> (pic.getX() + juce::jmax (0.0f, dx), y, pic.getWidth() - std::abs (dx), h));
    }
    g.setColour (Ui::bg.withAlpha (0.35f));
    g.fillRect (pic.withY (pic.getY() + rnd.nextFloat() * pic.getHeight() * 0.8f).withHeight (1.0f));
}

void BoxView::hoverChanged()
{
    if (isMouseOver (true)) canvas.setHoverBox (id);
    else if (canvas.getHoverBox() == id) canvas.setHoverBox (0);
}

// ------------------------------------------------------------ the controls
void BoxView::changed (const std::string& pid, float v)
{
    values[pid] = v;
    if (fxPicture != nullptr) fxPicture->set (pid, v);
    canvas.getHost().knobMoved (id, pid, v);
    repaint();
}

void BoxView::makeKnob (Control& c, const ParamDef& def)
{
    const auto pid = def.id;
    const bool amount = std::any_of (plan.pairs.begin(), plan.pairs.end(), [&pid] (auto& p) { return p.second == pid; });
    const auto look = amount || pid == plan.pictureSlider ? Knob::Look::line : plan.textRows ? Knob::Look::row : Knob::Look::ring;
    auto k = std::make_unique<Knob> (def, look);
    k->setColour (juce::Slider::rotarySliderFillColourId, tint);
    k->dotInColour = pid == plan.pictureSlider;
    k->setValue (values[pid], juce::dontSendNotification);
    auto* raw = k.get();
    k->onValueChange = [this, raw, pid] { changed (pid, (float) raw->getValue()); };
    k->onDragEnd = [this] { canvas.getHost().knobGestureEnded(); relayoutLater(); };
    c.comp = std::move (k);
}

void BoxView::makeMenu (Control& c, const ParamDef& def)
{
    const auto pid = def.id;
    auto m = std::make_unique<TextMenu>();
    // Long "Category / Name" lists (Airwindows, tables): a submenu per
    // category and only the name in the box, so it reads at full size.
    const bool grouped = std::any_of (def.choices.begin(), def.choices.end(), [] (const std::string& ch) { return ch.find (" / ") != std::string::npos; });
    if (grouped)
    {
        std::vector<std::string> cats;
        std::map<std::string, juce::PopupMenu> subs;
        for (size_t i = 0; i < def.choices.size(); ++i)
        {
            const auto& ch = def.choices[i];
            const auto cut = ch.find (" / ");
            const auto cat = cut == std::string::npos ? std::string() : ch.substr (0, cut);
            if (! subs.count (cat)) cats.push_back (cat);
            subs[cat].addItem ((int) i + 1, cut == std::string::npos ? ch : ch.substr (cut + 3));
        }
        for (auto& cat : cats)
            if (cat.empty()) { for (juce::PopupMenu::MenuItemIterator it (subs[cat]); it.next();) m->getRootMenu()->addItem (it.getItem()); }
            else m->getRootMenu()->addSubMenu (cat, subs[cat]);
    }
    else
        for (size_t i = 0; i < def.choices.size(); ++i) m->addItem (def.choices[i], (int) i + 1);
    m->setSelectedId ((int) std::lround (values[pid] - def.min) + 1, juce::dontSendNotification);
    if (kind->id == "dx7" && pid == "voice") voiceMenu = m.get();
    m->setTooltip (def.name);
    auto* raw = m.get();
    m->onChange = [this, raw, pid, &def]
    {
        changed (pid, def.min + (float) (raw->getSelectedId() - 1));
        canvas.getHost().knobGestureEnded();
        relayoutLater();
        followBank();
    };
    c.comp = std::move (m);
}

// An oscillator's kind beside its title ("OSC 1  Wavetable"): another kind in
// the same place, with the cables that still fit.
void BoxView::makeSwapMenu()
{
    if (kind->category != "Oscillators") return;
    swapMenu = std::make_unique<TextMenu>();
    int selected = 0, n = 0;
    std::vector<std::string> ids;
    for (auto& k : catalog())
        if (k.category == "Oscillators")
        {
            swapMenu->addItem (k.name, ++n);
            ids.push_back (k.id);
            if (k.id == kind->id) selected = n;
        }
    swapMenu->setSelectedId (selected, juce::dontSendNotification);
    swapMenu->face = titleMenuFont();
    swapMenu->setTooltip ("What makes this sound. Another kind keeps the cables that fit it.");
    swapMenu->onChange = [this, ids]
    {
        const int pick = swapMenu->getSelectedId() - 1;
        if (pick < 0 || pick >= (int) ids.size()) return;
        juce::Component::SafePointer<Canvas> c (&canvas);
        const int boxId = id;
        const auto to = ids[(size_t) pick];
        juce::MessageManager::callAsync ([c, boxId, to] { if (c != nullptr) c->swapKind (boxId, to); }); // (this card goes)
    };
    addAndMakeVisible (*swapMenu);
}

void BoxView::build()
{
    voiceMenu = nullptr;
    controls.clear();
    swapMenu.reset();
    makeSwapMenu();
    if (fxPicture == nullptr
        && (fxPicture = makeFxPicture (*kind, tint, [this] (int index) { return canvas.getHost().boxMeter (id, index); })) != nullptr)
    {
        for (auto& [pid, v] : values) fxPicture->set (pid, v);
        fxClip.setInterceptsMouseClicks (false, true);
        addAndMakeVisible (fxClip);
        fxClip.addAndMakeVisible (fxPicture->component());
    }
    // Step rows (8 or more "...stepN" knobs with one prefix) draw as bars.
    std::map<std::string, std::vector<int>> stepRows;
    for (int p = 0; p < (int) kind->params.size(); ++p)
        if (const auto st = stepOf (kind->params[(size_t) p].id); st.second > 0 && kind->params[(size_t) p].kind == ParamKind::Continuous)
            stepRows[st.first].push_back (p);
    for (auto it = stepRows.begin(); it != stepRows.end();)
        it = it->second.size() >= 8 ? std::next (it) : stepRows.erase (it);
    for (int p = 0; p < (int) kind->params.size(); ++p)
    {
        const auto& def = kind->params[(size_t) p];
        const auto st = stepOf (def.id);
        const bool isStep = stepRows.count (st.first) != 0;
        if (isStep && stepRows[st.first].front() != p) continue; // (the row's first step makes it)
        auto ctl = std::make_unique<Control>();
        ctl->param = p;
        if (isStep)
        {
            ctl->steps = stepRows[st.first];
            auto bars = std::make_unique<StepBars> (*kind, ctl->steps, tint);
            bars->get = [this] (int param) { return value (kind->params[(size_t) param].id); };
            bars->set = [this] (int param, float v) { changed (kind->params[(size_t) param].id, v); };
            bars->done = [this] { canvas.getHost().knobGestureEnded(); };
            ctl->comp = std::move (bars);
        }
        else if (isKnob (def))
        {
            ctl->knob = true;
            makeKnob (*ctl, def);
        }
        else if (def.kind == ParamKind::Toggle)
        {
            auto b = std::make_unique<SwitchRow> (def.name);
            b->setToggleState (values[def.id] > 0.5f, juce::dontSendNotification);
            b->onClick = [this, raw = b.get(), pid = def.id]
            {
                changed (pid, raw->getToggleState() ? 1.0f : 0.0f);
                canvas.getHost().knobGestureEnded();
                relayoutLater();
            };
            ctl->comp = std::move (b);
            if (def.name == "On") { ctl->place = Control::Place::power; powerControl = (int) controls.size(); }
        }
        else makeMenu (*ctl, def);
        if (kind->id == "vector" && (def.id.rfind ("px", 0) == 0 || def.id.rfind ("py", 0) == 0))
            ctl->place = Control::Place::none; // (dragged on the pad instead; still moved by cable)
        addChildComponent (*ctl->comp);
        controls.push_back (std::move (ctl));
    }

    // The Macros box: its bank's eight plugin macros as knobs (host parameters).
    if (kind->id == "macros")
    {
        static const std::vector<ParamDef> macroDefs = []
        {
            std::vector<ParamDef> d (Patch::numMacros);
            for (int m = 0; m < Patch::numMacros; ++m) { d[(size_t) m].id = "macro" + std::to_string (m + 1); d[(size_t) m].name = "Macro " + std::to_string (m + 1); }
            return d;
        }();
        builtBank = value ("bank") > 0.5f ? 8 : 0;
        for (int m = 0; m < 8; ++m)
        {
            auto ctl = std::make_unique<Control>();
            ctl->param = -1;
            ctl->knob = true;
            ctl->label = "MACRO " + juce::String (builtBank + m + 1);
            auto k = std::make_unique<Knob> (macroDefs[(size_t) (builtBank + m)]);
            k->setColour (juce::Slider::rotarySliderFillColourId, tint);
            if (auto* param = canvas.getHost().macroParam (builtBank + m))
                ctl->attachment = std::make_unique<HeldSliderAttachment> (*param, *k);
            k->onValueChange = [this] { repaint(); }; // (the picture's bars follow)
            ctl->comp = std::move (k);
            addChildComponent (*ctl->comp);
            controls.push_back (std::move (ctl));
        }
    }
    fillVoiceNames();
    setModulated (modulated); // (new knobs: their arcs again; lays the card out)
    applyDetail();
}

int BoxView::controlFor (const std::string& pid) const
{
    for (size_t i = 0; i < controls.size(); ++i)
        if (controls[i]->param >= 0 && kind->params[(size_t) controls[i]->param].id == pid) return (int) i;
    return -1;
}

// ------------------------------------------------------------ the layout
bool BoxView::isOn() const
{
    return powerControl < 0 || value (kind->params[(size_t) controls[(size_t) powerControl]->param].id) > 0.5f;
}

// A control shows when it is in the card's plan, moved off its default, moved
// by a cable, or asked for; one that is no use with the other settings never.
// An FM box shows the operators its algorithm has (RATIO 1..6, LEVEL 1..6).
bool BoxView::opInUse (const std::string& paramId) const
{
    if (kind->id != "fm" || (paramId.rfind ("ratio", 0) != 0 && paramId.rfind ("level", 0) != 0) || paramId.size() != 6) return true;
    const auto& algos = FmAlgorithms::all();
    return paramId.back() - '0' <= algos[(size_t) juce::jlimit (0, (int) algos.size() - 1, (int) value ("algorithm"))].numOperators;
}

void BoxView::chooseShown()
{
    const auto valueOf = [this] (const std::string& pid) { return value (pid); };
    hiddenParams.clear();
    for (auto& cp : controls)
    {
        auto& c = *cp;
        if (c.param < 0) { c.shown = true; continue; }
        const auto& def = kind->params[(size_t) c.param];
        c.label = juce::String (paramLabel (*kind, c.param, valueOf)).toUpperCase();
        if (! c.steps.empty()) c.label = c.label.trimCharactersAtEnd (" 0123456789"); // (the row's: STEP, not STEP 1)
        c.shown = false;
        if (c.place == Control::Place::power || c.place == Control::Place::none) continue;
        if (! isParamShown (*kind, def.id, valueOf) || ! opInUse (def.id)) continue;
        auto moved = [this] (int p)
        {
            const auto& d = kind->params[(size_t) p];
            return std::abs (value (d.id) - d.def) > 1.0e-5f * juce::jmax (1.0f, std::abs (d.max - d.min))
                || std::any_of (modulated.begin(), modulated.end(), [p] (auto& m) { return m.param == p; });
        };
        const bool used = c.steps.empty() ? moved (c.param) : std::any_of (c.steps.begin(), c.steps.end(), moved);
        const bool placed = def.id == plan.titleMenu || def.id == plan.pictureMenu || def.id == plan.pictureSlider;
        const bool core = def.id != plan.quiet && std::find (plan.core.begin(), plan.core.end(), def.id) != plan.core.end();
        if (used && ! core && ! placed) asked.insert (def.id); // (once here it stays: turning it back to nothing doesn't snatch it away)
        c.shown = placed || core || used || asked.count (def.id) != 0;
        if (! c.shown) hiddenParams.push_back (def.id);
    }
}

int BoxView::gridColumns (int n) const { return n <= 4 ? juce::jmax (1, n) : n <= 6 ? 3 : n == 9 ? 3 : 4; }

float BoxView::titleWidth() const { return textWidth (titleFont(), title); }

// Which rows the card has and how big it is on its own.
void BoxView::layoutCard()
{
    chooseShown();
    rows.clear();
    std::vector<bool> placed (controls.size(), false);

    // The header: title, its menu, then at the right the labels of snapped
    // cables and the On switch. A menu that doesn't fit takes a row instead.
    const float rightUse = labelRoom + (powerControl >= 0 ? 21.0f + 8.0f : 0.0f);
    float headerNeeds = (float) pad * 2.0f + titleWidth() + (rightUse > 0.0f ? rightUse + 8.0f : 0.0f);
    if (swapMenu != nullptr) headerNeeds += 10.0f + swapMenu->idealWidth();
    if (const int t = controlFor (plan.titleMenu); t >= 0)
    {
        auto& c = *controls[(size_t) t];
        auto* m = c.asMenu();
        if (m != nullptr) m->face = titleMenuFont();
        const float w = m != nullptr ? headerNeeds + 10.0f + m->idealWidth() : 1.0e9f;
        c.place = c.shown && w <= (float) widestCard ? Control::Place::title : Control::Place::rows;
        if (c.place == Control::Place::title) { headerNeeds = w; placed[(size_t) t] = true; }
        else if (m != nullptr) m->face = juce::Font (font (TextSize::body, true));
    }
    for (auto [pid, place] : { std::pair (plan.pictureMenu, Control::Place::picture), { plan.pictureSlider, Control::Place::foot } })
        if (const int i = controlFor (pid); i >= 0) { controls[(size_t) i]->place = place; placed[(size_t) i] = true; }

    // The rows, in the plan's order, then whatever else shows.
    std::vector<int> order;
    auto take = [&] (int i) { if (i >= 0 && ! placed[(size_t) i] && controls[(size_t) i]->shown && std::find (order.begin(), order.end(), i) == order.end()) order.push_back (i); };
    for (auto& pid : plan.core) take (controlFor (pid));
    for (auto& s : kind->sections)
        for (auto& pid : s.params) take (controlFor (pid));
    for (int i = 0; i < (int) controls.size(); ++i) take (i);
    auto shownNow = [&] (int i) { return i >= 0 && controls[(size_t) i]->shown; };
    for (auto& [menu, amount] : plan.pairs)
    {
        const int m = controlFor (menu), a = controlFor (amount);
        if (m < 0 || a < 0) continue;
        if (! shownNow (m) && ! shownNow (a)) continue;
        rows.push_back ({ Row::Kind::pair, { m, a }, menuRowHeight });
        placed[(size_t) m] = placed[(size_t) a] = true;
    }
    std::vector<int> switches, texts, knobs, steps;
    for (int i : order)
    {
        if (placed[(size_t) i]) continue;
        auto& c = *controls[(size_t) i];
        if (! c.steps.empty()) steps.push_back (i);
        else if (c.knob) (plan.textRows ? texts : knobs).push_back (i);
        else if (c.asSwitch() != nullptr) switches.push_back (i);
        else if (plan.textRows) texts.push_back (i);
        else rows.push_back ({ Row::Kind::menu, { i }, menuRowHeight });
    }
    // Switches two to a row when both names fit half a card.
    const auto f = BoxLook::labelFont();
    for (size_t k = 0; k < switches.size();)
    {
        auto fits = [&] (int i) { return textWidth (f, controls[(size_t) i]->label) + 27.0f <= (float) (cardWidth - 2 * pad) * 0.5f - 6.0f; };
        const bool pair = k + 1 < switches.size() && fits (switches[k]) && fits (switches[k + 1]);
        rows.push_back ({ Row::Kind::switches, pair ? std::vector<int> { switches[k], switches[k + 1] } : std::vector<int> { switches[k] }, menuRowHeight });
        k += pair ? 2 : 1;
    }
    for (int i : texts) rows.push_back ({ Row::Kind::text, { i }, textRowHeight });

    // The knobs' grid, and the width it wants.
    const int cols = gridColumns ((int) knobs.size());
    ownWidth = isCompact() ? compactWidth : plan.textRows ? 128 : cols >= 4 && ! knobs.empty() ? wideCardWidth : cardWidth;
    if (cols >= 4)
        for (int i : knobs)
            if (textWidth (f, controls[(size_t) i]->label) > (float) (wideCardWidth - 12) / 4.0f - 2.0f) { ownWidth = widestCard; break; }
    ownWidth = juce::jmax (ownWidth, (int) std::ceil (headerNeeds));
    const bool big = knobs.size() <= 3 && (kind->category == "Filters" || kind->id == "vca");
    knobCell = big ? 78 : 62;
    if (! knobs.empty()) rows.push_back ({ Row::Kind::knobs, knobs, ((int) knobs.size() + cols - 1) / cols * knobCell });
    for (int i : steps) rows.push_back ({ Row::Kind::steps, { i }, stepRowHeight });
    if (! hiddenParams.empty()) rows.push_back ({ Row::Kind::words, {}, wordRowHeight });

    contentHeight = header + plan.picture + (hasButtonRow() ? menuRowHeight + 4 : 0);
    for (auto& r : rows) contentHeight += r.height;
    if (! rows.empty()) contentHeight += topPad + (hiddenParams.empty() ? bottomPad : 4);
    const int portRows = juce::jmax ((int) kind->inputs.size(), (int) kind->outputs.size());
    if (isCompact()) contentHeight = juce::jmax (contentHeight, header + 16 + portRows * 26);

    for (auto& c : controls) c->comp->setVisible (c->shown && lod < 2);
    if (swapMenu != nullptr) swapMenu->setVisible (lod == 0);
    // An effect switched off reads as off: the whole box steps back.
    setAlpha (isOn() ? 1.0f : 0.65f);
    updateSize();
    placeRows();
    repaint();
}

void BoxView::updateSize()
{
    const int w = juce::jmax (givenWidth, ownWidth);
    setSize (w + 2 * side, contentHeight + extraHeight);
}

void BoxView::setCardWidth (int width)
{
    if (givenWidth == width) return;
    givenWidth = width;
    updateSize();
}

void BoxView::setExtraHeight (int extra)
{
    if (extraHeight == extra) return;
    extraHeight = extra;
    updateSize();
}

void BoxView::setTouching (Edges now)
{
    if (now == touching) return;
    touching = now;
    repaint();
}

void BoxView::setLabelRoom (float width)
{
    if (std::abs (width - labelRoom) < 0.5f) return;
    labelRoom = width;
    layoutCard();
}

void BoxView::resized() { placeRows(); }

juce::Rectangle<float> BoxView::pictureArea() const
{
    return cardArea().withTrimmedTop ((float) header).withHeight ((float) (plan.picture + extraHeight));
}

void BoxView::placeRows()
{
    const auto card = cardArea().toNearestInt();
    const auto pic = pictureArea().toNearestInt();
    if (fxPicture != nullptr)
    {
        // Edge to edge: the frame ilanaSynth's picture draws for itself falls outside.
        fxClip.setBounds (pic);
        fxPicture->component().setBounds (fxClip.getLocalBounds().expanded (3));
    }
    const int x = card.getX() + pad, w = card.getWidth() - 2 * pad;
    for (auto& c : controls)
    {
        if (! c->shown) continue;
        if (auto* m = c->asMenu(); m != nullptr && c->place == Control::Place::title)
            m->setBounds (x + (int) std::ceil (titleWidth()) + 10, card.getY() + 5, (int) std::ceil (m->idealWidth()), header - 10);
        else if (m != nullptr && c->place == Control::Place::picture)
        {
            m->face = titleMenuFont().boldened();
            m->setBounds (x, pic.getY() + 1, juce::jmin (w - 60, (int) std::ceil (m->idealWidth())), 22);
        }
        else if (c->place == Control::Place::foot) c->comp->setBounds (x - 4, pic.getBottom() - 16, w + 8, 14);
    }
    if (swapMenu != nullptr)
        swapMenu->setBounds (x + (int) std::ceil (titleWidth()) + 10, card.getY() + 5, (int) std::ceil (swapMenu->idealWidth()), header - 10);
    int y = pic.getBottom() + topPad;
    if (hasButtonRow())
    {
        fileButton.setBounds (x, y + 2, w, menuRowHeight - 4);
        y += menuRowHeight + 4;
    }
    // Menus' names share one column, as wide as the widest of them.
    int nameW = 44;
    for (auto& r : rows)
        if (r.kind == Row::Kind::menu)
            nameW = juce::jmax (nameW, (int) std::ceil (textWidth (BoxLook::labelFont(), controls[(size_t) r.items[0]]->label)) + 10);
    nameW = juce::jmin (nameW, w / 2);
    for (auto& r : rows)
    {
        auto at = [&] (int i) -> Control& { return *controls[(size_t) r.items[(size_t) i]]; };
        switch (r.kind)
        {
            case Row::Kind::pair:
            {
                auto& menu = at (0);
                auto& amount = at (1);
                menu.labelArea = { x, y, 40, r.height };
                const int name = (int) std::ceil (textWidth (BoxLook::labelFont(), menu.label)) + 6;
                menu.labelArea.setWidth (name);
                const int half = x + w * 56 / 100;
                menu.comp->setBounds (x + name, y + 2, juce::jmax (30, half - 8 - x - name), r.height - 4);
                amount.comp->setBounds (menu.shown ? half : x + name, y + 5, x + w - 36 - (menu.shown ? half : x + name), r.height - 10);
                amount.labelArea = { x + w - 36, y, 36, r.height }; // (its value)
                break;
            }
            case Row::Kind::menu:
                at (0).labelArea = { x, y, nameW, r.height };
                at (0).comp->setBounds (x + nameW, y + 2, w - nameW, r.height - 4);
                break;
            case Row::Kind::switches:
                for (int i = 0; i < (int) r.items.size(); ++i)
                {
                    const int half = r.items.size() == 1 ? w : w / 2 - 6;
                    at (i).comp->setBounds (i == 0 ? x : x + w - half, y + 2, half, r.height - 4);
                    at (i).labelArea = {};
                }
                break;
            case Row::Kind::text:
                at (0).labelArea = { x, y, w, r.height };
                at (0).comp->setBounds (x + w / 2, y, w - w / 2, r.height);
                if (auto* m = at (0).asMenu()) m->alignRight = true;
                break;
            case Row::Kind::knobs:
            {
                const int n = (int) r.items.size(), cols = gridColumns (n), lines = (n + cols - 1) / cols;
                // As even as they can be (5 knobs read 3 + 2), each line centred.
                const int perLine = (n + lines - 1) / lines, inner = card.getWidth() - 12, size = knobCell > 70 ? bigKnob : smallKnob;
                const float cell = (float) inner / (float) perLine;
                for (int i = 0; i < n; ++i)
                {
                    const int line = i / perLine, col = i % perLine, inLine = juce::jmin (perLine, n - line * perLine);
                    const float cx = (float) card.getX() + 6.0f + ((float) (perLine - inLine) * 0.5f + (float) col + 0.5f) * cell;
                    const int top = y + line * knobCell + (knobCell > 70 ? 7 : 3);
                    at (i).comp->setBounds (juce::roundToInt (cx) - size / 2, top, size, size);
                    at (i).labelArea = juce::Rectangle<int> (juce::roundToInt (cell) - 2, 14).withCentre ({ juce::roundToInt (cx), top + size + 6 });
                }
                break;
            }
            case Row::Kind::steps:
                at (0).labelArea = { x, y + 4, w, 14 };
                at (0).comp->setBounds (x, y + 19, w, r.height - 24);
                break;
            case Row::Kind::words: break; // (placeWords)
        }
        y += r.height;
    }
    placeWords();
}

// "+ Spectral   + FM   + 9 more": the sections that wait whole, as many as fit
// one line, then the rest behind one menu.
void BoxView::placeWords()
{
    words.clear();
    hoverWord = -1;
    if (hiddenParams.empty()) return;
    const auto card = cardArea();
    const float x0 = card.getX() + (float) pad, right = card.getRight() - (float) pad;
    const float y = card.getBottom() - 4.0f - (float) wordRowHeight;
    auto widthOf = [] (const juce::String& t) { return textWidth (wordFont(), t) + 14.0f; };
    std::vector<std::pair<std::string, int>> whole; // a section and how many wait in it
    for (auto& s : kind->sections)
    {
        int waiting = 0, showing = 0;
        for (auto& pid : s.params)
        {
            waiting += std::find (hiddenParams.begin(), hiddenParams.end(), pid) != hiddenParams.end() ? 1 : 0;
            const int i = controlFor (pid);
            showing += i >= 0 && controls[(size_t) i]->shown && controls[(size_t) i]->place == Control::Place::rows ? 1 : 0;
        }
        if (waiting > 0 && showing == 0 && ! s.params.empty()) whole.push_back ({ sectionOf (*kind, s.params.front()), waiting });
    }
    int rest = (int) hiddenParams.size();
    float x = x0;
    auto add = [&] (const juce::String& text, const std::string& section)
    {
        const float w = widthOf (text);
        words.push_back ({ text, section, { x, y, w, (float) wordRowHeight } });
        x += w + 12.0f;
    };
    for (size_t i = 0; i < whole.size(); ++i)
    {
        const bool last = rest == whole[i].second;
        const float after = last ? 0.0f : 12.0f + widthOf (juce::String (rest - whole[i].second) + " more");
        if (x + widthOf (whole[i].first) + after > right) continue;
        add (whole[i].first, whole[i].first);
        rest -= whole[i].second;
    }
    if (rest > 0)
    {
        // (one lone control by its name)
        const auto lone = [&]
        {
            const int p = kind->paramIndex (hiddenParams.front());
            return juce::String (kind->params[(size_t) p].name);
        };
        add (words.empty() && hiddenParams.size() == 1 && x + widthOf (lone()) <= right ? lone() : juce::String (rest) + " more", {});
    }
}

void BoxView::showSection (const std::string& section)
{
    for (auto& pid : hiddenParams)
        if (sectionOf (*kind, pid) == section) asked.insert (pid);
    relayoutIfNeeded();
}

void BoxView::showEverything()
{
    for (auto& pid : hiddenParams) asked.insert (pid);
    relayoutIfNeeded();
}

void BoxView::hideUnused()
{
    asked.clear();
    relayoutIfNeeded();
}

std::vector<int> BoxView::visibleParams() const
{
    std::vector<int> out;
    for (auto& c : controls)
        if (c->param >= 0 && c->shown) out.push_back (c->param);
    return out;
}

void BoxView::hiddenMenu()
{
    if (hiddenParams.size() == 1) { showEverything(); return; }
    juce::PopupMenu m;
    std::vector<std::string> ids = hiddenParams;
    std::string last = "?";
    const auto valueOf = [this] (const std::string& pid) { return value (pid); };
    // (in section order, so each section's name comes once)
    std::stable_sort (ids.begin(), ids.end(), [this] (auto& a, auto& b)
    {
        auto rank = [this] (const std::string& pid)
        {
            for (size_t i = 0; i < kind->sections.size(); ++i)
                if (sectionOf (*kind, pid) == sectionOf (*kind, kind->sections[i].params.empty() ? pid : kind->sections[i].params.front())) return i;
            return kind->sections.size();
        };
        return rank (a) < rank (b);
    });
    MenuLook::addTitle (m, title, tint, juce::String ((int) ids.size()) + " hidden");
    m.addItem (1, "Show all " + juce::String ((int) ids.size()));
    for (size_t i = 0; i < ids.size(); ++i)
    {
        const auto section = sectionOf (*kind, ids[i]);
        if (section != last) { if (! section.empty()) m.addSectionHeader (juce::String (section)); else m.addSeparator(); }
        last = section;
        m.addItem (10 + (int) i, juce::String (paramLabel (*kind, kind->paramIndex (ids[i]), valueOf)));
    }
    juce::Component::SafePointer<BoxView> safe (this);
    MenuLook::show (m, menuOptions (this).withMousePosition(), [safe, ids] (int r)
    {
        if (safe == nullptr || r <= 0) return;
        if (r == 1) { safe->showEverything(); return; }
        safe->asked.insert (ids[(size_t) (r - 10)]);
        safe->relayoutIfNeeded();
    });
}

// A setting that shows or hides other controls changed: lay the card out
// again, and the canvas its neighbours when the card's size did.
void BoxView::relayoutIfNeeded()
{
    const int w = ownWidth, h = contentHeight;
    layoutCard();
    if (ownWidth != w || contentHeight != h) canvas.boxSizeChanged();
    else repaint();
}

void BoxView::relayoutLater()
{
    // (Not inside a menu's or button's own callback: the card may move it.)
    juce::Component::SafePointer<BoxView> safe (this);
    juce::MessageManager::callAsync ([safe] { if (safe != nullptr) safe->relayoutIfNeeded(); });
}

void BoxView::setModulated (std::vector<Mod> mods)
{
    modulated = std::move (mods);
    for (auto& c : controls)
        if (auto* k = c->asKnob())
        {
            std::vector<ModArc> arcs;
            for (auto& m : modulated)
                if (c->param >= 0 && m.param == c->param) arcs.push_back ({ m.depth, m.colour });
            k->setMods (std::move (arcs));
        }
    layoutCard();
}

juce::Point<float> BoxView::modPortPos (int param) const { return { cardArea().getX(), knobCentre (param).y }; }

int BoxView::modPortAt (juce::Point<float> p) const
{
    for (auto& m : modulated)
        if (p.getDistanceFrom (modPortPos (m.param)) < 11.0f) return m.param;
    return -1;
}

void BoxView::sync (const ModuleState& state)
{
    perNote = state.perNote;
    if (state.data != data)
    {
        data = state.data;
        if (kind->takesFile) fileButton.setButtonText (fileName());
        if (kind->id == "dx7") fillVoiceNames();
    }
    for (auto& def : kind->params)
    {
        const auto it = state.params.find (def.id);
        const float v = it != state.params.end() ? it->second : def.def;
        values[def.id] = v;
        if (fxPicture != nullptr) fxPicture->set (def.id, v);
        const int i = controlFor (def.id);
        if (i < 0) continue;
        auto& c = *controls[(size_t) i];
        if (auto* k = c.asKnob()) { if (! k->isMouseButtonDown()) k->sweepTo (v); }
        else if (auto* b = c.asSwitch()) b->setToggleState (v > 0.5f, juce::dontSendNotification);
        else if (auto* m = c.asMenu()) m->setSelectedId ((int) std::lround (v - def.min) + 1, juce::dontSendNotification);
        else c.comp->repaint();
    }
    layoutCard();
    followBank();
}

void BoxView::showKnob (const std::string& paramId, float v)
{
    for (auto& c : controls)
    {
        if (c->param < 0) continue;
        const bool here = c->steps.empty() ? kind->params[(size_t) c->param].id == paramId
                                           : std::any_of (c->steps.begin(), c->steps.end(), [&] (int sp) { return kind->params[(size_t) sp].id == paramId; });
        if (! here) continue;
        if (c->comp->isMouseButtonDown()) return;
        values[paramId] = v;
        if (fxPicture != nullptr) fxPicture->set (paramId, v);
        if (auto* k = c->asKnob()) k->setValue (v, juce::dontSendNotification);
        c->comp->repaint();
        repaint();
        return;
    }
    // (A knob with no control of its own, the vector pad's points: the picture.)
    values[paramId] = v;
    repaint();
}

// The Macros box's bank changed: its eight knobs follow (later, not inside the control's own callback).
void BoxView::followBank()
{
    if (kind->id != "macros" || (value ("bank") > 0.5f ? 8 : 0) == builtBank) return;
    juce::Component::SafePointer<BoxView> safe (this);
    juce::MessageManager::callAsync ([safe]
    {
        if (safe == nullptr) return;
        // Not under a hand on a knob (build() would delete it mid-gesture): try again shortly.
        if (safe->isMouseButtonDownAnywhere() || safe->isMouseButtonDown (true)) { juce::Timer::callAfterDelay (120, [safe] { if (safe != nullptr) safe->followBank(); }); return; }
        safe->build();
    });
}

float BoxView::value (const std::string& paramId) const
{
    const auto it = values.find (paramId);
    return it != values.end() ? it->second : 0.0f;
}

// ------------------------------------------------------------ places
juce::Rectangle<float> BoxView::cardArea() const
{
    return getLocalBounds().toFloat().withTrimmedLeft ((float) side).withTrimmedRight ((float) side);
}

// (A side that touches another card has no edge to plug into: its ports sit
// just inside the card there.)
juce::Point<float> BoxView::inputPos (int port) const
{
    const auto c = cardArea();
    return { c.getX() + (touching.left ? 9.0f : 0.0f), c.getY() + (float) header + 14.0f + 24.0f * (float) port };
}

juce::Point<float> BoxView::outputPos (int port) const
{
    const auto c = cardArea();
    return { c.getRight() - (touching.right ? 9.0f : 0.0f), c.getY() + (float) header + 14.0f + 24.0f * (float) port };
}

int BoxView::inputAt (juce::Point<float> p) const
{
    for (int i = 0; i < (int) kind->inputs.size(); ++i)
        if (p.getDistanceFrom (inputPos (i)) < 11.0f) return i;
    return -1;
}

int BoxView::outputAt (juce::Point<float> p) const
{
    if (kind->id == "out") return -1;
    for (int i = 0; i < (int) kind->outputs.size(); ++i)
        if (p.getDistanceFrom (outputPos (i)) < 11.0f) return i;
    return -1;
}

int BoxView::knobAt (juce::Point<float> p) const
{
    for (auto& c : controls)
        if (c->param >= 0 && c->comp->isVisible() && (c->comp->getBounds().toFloat().expanded (4.0f).contains (p) || c->labelArea.toFloat().contains (p)))
        {
            if (auto* bars = dynamic_cast<StepBars*> (c->comp.get()))
                return bars->getParams()[(size_t) bars->barAt (p.x - (float) c->comp->getX())];
            return c->param;
        }
    return -1;
}

juce::Point<float> BoxView::knobCentre (int param) const
{
    for (auto& c : controls)
    {
        if (auto* bars = dynamic_cast<StepBars*> (c->comp.get()))
        {
            const auto& ps = bars->getParams();
            if (const auto it = std::find (ps.begin(), ps.end(), param); it != ps.end() && c->shown)
                return bars->barArea ((int) (it - ps.begin())).getCentre() + c->comp->getPosition().toFloat();
            continue;
        }
        if (c->param == param && c->shown)
        {
            const auto b = c->comp->getBounds().toFloat();
            return c->knob ? b.getCentre() : juce::Point<float> (b.getX() + 10.0f, b.getCentreY());
        }
    }
    return cardArea().getCentre();
}

juce::Rectangle<float> BoxView::powerArea() const
{
    const auto c = cardArea();
    return juce::Rectangle<float> (21.0f, 12.0f).withCentre ({ c.getRight() - (float) pad - 10.5f, c.getY() + (float) header * 0.5f });
}

juce::Rectangle<float> BoxView::vectorPad() const
{
    // (the same square BoxPictures draws the pad in)
    const auto box = pictureArea().reduced (8.0f, 6.0f).withTrimmedTop (12.0f).reduced (4.0f);
    const float edge = juce::jmin (box.getWidth(), box.getHeight());
    return box.withSizeKeepingCentre (edge, edge);
}

// ------------------------------------------------------------ zoom
void BoxView::setDetail (int level)
{
    if (level == lod) return;
    lod = level;
    applyDetail();
    layoutCard();
}

// Zoomed out: knobs without their numbers, menus and switches without words
// (all too small to read there; the shapes stay); further out, none at all.
void BoxView::applyDetail()
{
    for (auto& c : controls)
    {
        if (auto* k = c->asKnob()) k->setFar (lod >= 1);
        if (auto* m = c->asMenu()) m->hideText = lod >= 1;
        c->comp->repaint();
    }
    fileButton.setVisible (hasButtonRow() && lod < 2);
}

// ------------------------------------------------------------ drawing
void BoxView::paint (juce::Graphics& g)
{
    const auto card = cardArea();
    const bool selected = canvas.getSelected() == id || canvas.isPicked (id);

    // One neutral panel; a corner is square where another card touches it.
    auto corner = [] (bool a, bool b) { return a || b ? BoxLook::cornerTouching : BoxLook::corner; };
    const float tl = corner (touching.left, touching.above), tr = corner (touching.right, touching.above);
    const float br = corner (touching.right, touching.below), bl = corner (touching.left, touching.below);
    juce::Path shape;
    shape.startNewSubPath (card.getX() + tl, card.getY());
    shape.lineTo (card.getRight() - tr, card.getY());
    shape.quadraticTo (card.getRight(), card.getY(), card.getRight(), card.getY() + tr);
    shape.lineTo (card.getRight(), card.getBottom() - br);
    shape.quadraticTo (card.getRight(), card.getBottom(), card.getRight() - br, card.getBottom());
    shape.lineTo (card.getX() + bl, card.getBottom());
    shape.quadraticTo (card.getX(), card.getBottom(), card.getX(), card.getBottom() - bl);
    shape.lineTo (card.getX(), card.getY() + tl);
    shape.quadraticTo (card.getX(), card.getY(), card.getX() + tl, card.getY());
    shape.closeSubPath();
    g.setColour (BoxLook::panel);
    g.fillPath (shape);

    // The title in the box's colour (a new note brightens it).
    const auto head = card.withHeight ((float) header).reduced ((float) pad, 0.0f);
    g.setColour (flash > 0.0f ? tint.interpolatedWith (juce::Colours::white, 0.7f * flash) : tint);
    if (lod >= 1)
    {
        // Zoomed out: big enough to read on screen (~13 px).
        const float z = juce::jmax (0.05f, canvas.getZoom());
        g.setFont (font (juce::jmin (15.0f / z, (float) header * 0.95f), true));
        g.drawFittedText (title, head.toNearestInt().withTrimmedRight (powerControl >= 0 && lod < 2 ? 28 : 0), juce::Justification::centredLeft, 1, 0.6f);
    }
    else
    {
        g.setFont (titleFont());
        g.drawText (title, head, juce::Justification::centredLeft, false);
    }
    if (powerControl >= 0 && lod < 2) BoxLook::paintSwitch (g, powerArea(), isOn());

    const auto well = pictureArea();
    g.setColour (BoxLook::screen);
    g.fillRect (well);
    if (fxPicture == nullptr)
    {
        g.saveState();
        g.reduceClipRegion (well.toNearestInt());
        const bool toEdge = kind->id == "filter";
        auto r = toEdge ? well.withTrimmedTop (6.0f) : well.reduced ((float) pad - 2.0f, 8.0f);
        if (plan.pictureMenu.size() > 0) r = r.withTrimmedTop (14.0f);
        if (plan.pictureSlider.size() > 0) r = r.withTrimmedBottom (12.0f);
        paintPicture (g, r);
        g.restoreState();
    }

    if (lod == 0)
    {
        // Names and the amounts written beside their lines.
        const auto f = BoxLook::labelFont();
        for (auto& r : rows)
            for (size_t k = 0; k < r.items.size(); ++k)
            {
                const auto& c = *controls[(size_t) r.items[k]];
                const auto area = c.labelArea.toFloat();
                if (area.isEmpty() || (r.kind != Row::Kind::pair && ! c.shown)) continue;
                g.setFont (f);
                g.setColour (r.kind == Row::Kind::pair ? Ui::text3 : Ui::text2);
                if (r.kind == Row::Kind::pair && k == 1)
                {
                    if (! c.shown) continue;
                    g.setColour (Ui::text);
                    g.setFont (font (TextSize::body, true, true));
                    const auto& def = kind->params[(size_t) c.param];
                    g.drawText (shortValue (def, value (def.id)) + unitText (def, value (def.id)), area, juce::Justification::centredRight, false);
                }
                else if (r.kind == Row::Kind::knobs) g.drawText (fittingLabel (c.label, area.getWidth()), area, juce::Justification::centred, false);
                else if (r.kind == Row::Kind::text)
                {
                    g.setFont (font (TextSize::body));
                    g.drawText (c.label.substring (0, 1) + c.label.substring (1).toLowerCase(), area, juce::Justification::centredLeft, false);
                }
                else g.drawText (fittingLabel (c.label, area.getWidth()), area, juce::Justification::centredLeft, false);
            }
        for (size_t i = 0; i < words.size(); ++i)
        {
            const auto& w = words[i];
            g.setColour ((int) i == hoverWord ? Ui::text : Ui::text2);
            const float cx = w.area.getX() + 4.0f, cy = w.area.getCentreY();
            g.fillRect (juce::Rectangle<float> (8.0f, 1.4f).withCentre ({ cx, cy }));
            g.fillRect (juce::Rectangle<float> (1.4f, 8.0f).withCentre ({ cx, cy }));
            g.setFont (wordFont());
            g.drawText (w.text, w.area.withTrimmedLeft (13.0f).withWidth (w.area.getWidth()), juce::Justification::centredLeft, false);
        }
    }
    if (selected)
    {
        g.setColour (tint.withAlpha (0.8f));
        g.strokePath (shape, juce::PathStrokeType (1.5f));
    }

    // Ports, when they are wanted: filled when plugged in, by what they carry.
    if (! canvas.portsShownOn (*this)) return;
    const auto& patch = canvas.getHost().currentPatch();
    auto plugged = [&patch, this] (bool input, const std::string& port)
    {
        return std::any_of (patch.cables.begin(), patch.cables.end(), [&] (auto& c) { return input ? (c.toId == id && c.toPort == port) : (c.fromId == id && c.fromPort == port); });
    };
    for (int i = 0; i < (int) kind->inputs.size(); ++i)
        PinStyle::paint (g, inputPos (i), kind->inputs[(size_t) i].type, plugged (true, kind->inputs[(size_t) i].id), BoxLook::screen);
    // (Out's output is the plugin's own: not a port to wire.)
    for (int i = 0; kind->id != "out" && i < (int) kind->outputs.size(); ++i)
        PinStyle::paint (g, outputPos (i), kind->outputs[(size_t) i].type, plugged (false, kind->outputs[(size_t) i].id), BoxLook::screen);
}

// In steps of a pixel, so a still meter paints nothing.
bool BoxView::readLevels()
{
    const auto was = levels;
    for (int c = 0; c < 2; ++c)
        levels[(size_t) c] = juce::roundToInt (juce::jlimit (0.0f, 1.0f, 1.0f + juce::Decibels::gainToDecibels (canvas.getHost().boxMeter (id, Meter::left + c), -60.0f) / 48.0f) * 200.0f);
    return levels != was;
}

void BoxView::timerCallback()
{
    if (! IlanaAnim::showing (*this)) return;
    if (kind->id == "code")
    {
        const auto now = canvas.getHost().boxStatus (id);
        if (now != codeStatus) { codeStatus = now; repaint(); }
        return;
    }
    if (showsLevel())
    {
        if (readLevels()) repaint (pictureArea().getSmallestIntegerContainer());
        return;
    }
    const float v = canvas.getHost().boxMeter (id, Meter::value);
    const bool live = std::abs (v) > 1.0e-4f || modLive;
    if (std::abs (v - modNow) < 0.002f && live == modLive) return;
    modNow = v;
    modLive = std::abs (v) > 1.0e-4f;
    repaint (pictureArea().getSmallestIntegerContainer());
}

// ------------------------------------------------------------ the mouse
bool BoxView::hitTest (int x, int y)
{
    const auto p = juce::Point<float> ((float) x, (float) y);
    return cardArea().contains (p) || inputAt (p) >= 0 || outputAt (p) >= 0;
}

void BoxView::mouseMove (const juce::MouseEvent& e)
{
    int now = -1;
    for (size_t i = 0; i < words.size(); ++i)
        if (words[i].area.contains (e.position)) now = (int) i;
    setMouseCursor (now >= 0 || powerArea().expanded (3.0f).contains (e.position) && powerControl >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    if (now == hoverWord) return;
    hoverWord = now;
    repaint();
}

void BoxView::mouseExit (const juce::MouseEvent&)
{
    if (hoverWord < 0) return;
    hoverWord = -1;
    repaint();
}

void BoxView::mouseDown (const juce::MouseEvent& e)
{
    const auto p = e.position;
    // A seam or a cable's label on this card belongs to the cable.
    if (canvas.overlayPressed (e)) { dragging = Drag::Canvas; return; }
    if (powerControl >= 0 && ! e.mods.isPopupMenu() && powerArea().expanded (4.0f).contains (p))
    {
        auto* b = controls[(size_t) powerControl]->asSwitch();
        b->setToggleState (! b->getToggleState(), juce::sendNotificationSync);
        setAlpha (isOn() ? 1.0f : 0.65f);
        repaint();
        return;
    }
    if (e.mods.isShiftDown() && ! e.mods.isPopupMenu())
    {
        canvas.togglePicked (id); // shift-click: pick several (to group them)
        return;
    }
    // Alt+click a port: cut its cables (Blueprint's break links).
    if (e.mods.isAltDown() && ! e.mods.isPopupMenu())
    {
        if (const int out = outputAt (p); out >= 0) { canvas.cutPort (id, kind->outputs[(size_t) out].id, true); return; }
        if (const int in = inputAt (p); in >= 0) { canvas.cutPort (id, kind->inputs[(size_t) in].id, false); return; }
    }
    canvas.boxSelected (id);
    if (e.mods.isPopupMenu()) { boxMenu(); return; }
    if (const int out = outputAt (p); out >= 0)
    {
        dragging = Drag::Port;
        canvas.portPressed (*this, out, true, e);
        return;
    }
    if (const int in = inputAt (p); in >= 0)
    {
        dragging = Drag::Port;
        canvas.portPressed (*this, in, false, e);
        return;
    }
    for (auto& w : words)
        if (w.area.contains (p) && lod == 0)
        {
            const auto section = w.section; // (the words go as the card changes)
            if (section.empty()) hiddenMenu();
            else showSection (section);
            return;
        }
    if (kind->id == "vector" && vectorPad().expanded (8.0f).contains (p))
    {
        const auto padArea = vectorPad();
        auto at = [&] (float x, float y) { return juce::Point<float> (padArea.getX() + x * padArea.getWidth(), padArea.getBottom() - y * padArea.getHeight()); };
        dragPoint = 0;
        float best = 12.0f;
        if (value ("path") > 0.5f)
            for (int k = 1; k <= 8; ++k)
                if (const float d = p.getDistanceFrom (at (value ("px" + std::to_string (k)), value ("py" + std::to_string (k)))); d < best) { best = d; dragPoint = k; }
        dragging = Drag::Point;
        mouseDrag (e);
        return;
    }
    dragging = Drag::Move;
    grabOffset = e.getEventRelativeTo (getParentComponent()).getPosition() - getPosition();
    canvas.boxDragStarted (id);
}

void BoxView::mouseDoubleClick (const juce::MouseEvent&)
{
    if (kind->id == "code") openCode();
}

void BoxView::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging == Drag::Canvas) canvas.overlayDragged (e);
    else if (dragging == Drag::Port) canvas.portDragged (e);
    else if (dragging == Drag::Point)
    {
        const auto padArea = vectorPad();
        const float x = juce::jlimit (0.0f, 1.0f, (e.position.x - padArea.getX()) / padArea.getWidth());
        const float y = juce::jlimit (0.0f, 1.0f, (padArea.getBottom() - e.position.y) / padArea.getHeight());
        changed (dragPoint == 0 ? "x" : "px" + std::to_string (dragPoint), x);
        changed (dragPoint == 0 ? "y" : "py" + std::to_string (dragPoint), y);
    }
    else if (dragging == Drag::Move && (e.getDistanceFromDragStart() > 2 || canvas.isDraggingBox()))
        canvas.boxDragged (id, (e.getEventRelativeTo (getParentComponent()).getPosition() - grabOffset).toFloat());
}

void BoxView::mouseUp (const juce::MouseEvent& e)
{
    const auto was = dragging;
    dragging = Drag::None;
    if (was == Drag::Canvas) canvas.overlayReleased (e);
    else if (was == Drag::Port) canvas.portReleased (e);
    else if (was == Drag::Point) canvas.getHost().knobGestureEnded();
    else if (was == Drag::Move) canvas.boxDropped (id); // (may delete nothing, but moves this card)
}

void BoxView::boxMenu()
{
    juce::PopupMenu m;
    MenuLook::addTitle (m, title, tint, perNote ? "Per note" : "Once");
    if (kind->canSwitch()) m.addItem (1, perNote ? "Run once (summed)" : "Run per note");
    if (! hiddenParams.empty()) m.addItem (8, "Show every control");
    if (! asked.empty()) m.addItem (9, "Hide unused controls");
    m.addItem (2, "Duplicate");
    if (canvas.isSnapped (id)) m.addItem (10, "Pull apart");
    if (canvas.canSplitBox (id)) m.addItem (6, "Split open (advanced)");
    if (kind->id == "wavetable")
    {
        // CAPTURE: play a slot's latest take as frames (or back to the TABLE knob).
        juce::PopupMenu captures;
        for (int c = 0; c < Capture::numSlots; ++c)
            captures.addItem (200 + c, "Capture " + juce::String (c + 1), true, data == Capture::dataForSlot (c));
        captures.addSeparator();
        captures.addItem (199, "Off (the Table knob plays)", Capture::slotFromData (data) >= 0);
        m.addSubMenu ("Play a capture", captures);
    }
    {
        // MUTATE: lock this box's knobs (and the mod depths into them).
        const bool locked = mutateLocked (canvas.getHost().currentPatch(), id, "*");
        m.addItem (7, locked ? "Unlock for Mutate" : "Lock from Mutate");
    }
    m.addSeparator();
    auto pickedNow = canvas.getPicked();
    if (std::find (pickedNow.begin(), pickedNow.end(), id) == pickedNow.end()) pickedNow.push_back (id);
    m.addItem (4, pickedNow.size() > 1 ? "Group " + juce::String ((int) pickedNow.size()) + " boxes" : juce::String ("Put in a group"));
    const int inGroup = canvas.groupOf (id);
    if (inGroup != 0) m.addItem (5, "Ungroup");
    m.addSeparator();
    m.addItem (3, "Delete");
    juce::Component::SafePointer<BoxView> safe (this);
    juce::Component::SafePointer<Canvas> safeCanvas (&canvas); // (the menu may outlive the editor)
    const int boxId = id;
    MenuLook::show (m, menuOptions (this).withMousePosition(), [safeCanvas, boxId, safe, pickedNow, inGroup] (int r)
    {
        auto* cv = safeCanvas.getComponent();
        if (cv == nullptr) return;
        if (r == 7)
        {
            Patch next = cv->getHost().currentPatch();
            if (next.find (boxId) == nullptr) return; // (gone meanwhile)
            const auto key = std::to_string (boxId) + ".*";
            auto& locks = next.mutate.locks;
            if (auto it = std::find (locks.begin(), locks.end(), key); it != locks.end()) locks.erase (it);
            else locks.push_back (key);
            cv->getHost().applyEdit (next, "mutate lock");
            cv->refresh();
            return;
        }
        if (r == 8 && safe != nullptr) { safe->showEverything(); return; }
        if (r == 9 && safe != nullptr) { safe->hideUnused(); return; }
        if (r == 10) { cv->pullApart (boxId); return; }
        if (r == 199) { cv->setBoxData (boxId, ""); return; }
        if (r >= 200 && r < 200 + Capture::numSlots) { cv->setBoxData (boxId, Capture::dataForSlot (r - 200)); return; }
        if (r == 4) { cv->groupBoxes (pickedNow); return; }
        if (r == 6) { cv->splitBox (boxId); return; }
        if (r == 5) { cv->ungroup (inGroup); return; }
        if (r == 1) cv->askPerNote (boxId);
        if (r == 2) cv->duplicateBox (boxId);
        if (r == 3) cv->removeBox (boxId);
    });
}
} // namespace ilm
