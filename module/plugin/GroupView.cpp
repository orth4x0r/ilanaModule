#include "GroupView.h"
#include "NamePanel.h"
#include "BoxView.h"

#include "gui/IlanaLookAndFeel.h"
#include "gui/ConfirmOverlay.h"
#include "gui/MenuLook.h"

namespace ilm
{
using namespace IlanaTheme;

namespace
{
const juce::Colour groupColour { 0xffc9ced8 };
constexpr int portRow = 26;
}

const std::vector<GroupView::Swatch>& GroupView::palette()
{
    static const std::vector<Swatch> p {
        { "Grey", 0 }, { "Pink", 0xffff7ab8 }, { "Orange", 0xffffa45c }, { "Yellow", 0xffffd95c },
        { "Green", 0xff7fe08a }, { "Teal", 0xff5fd6d0 }, { "Blue", 0xff6fa8ff }, { "Violet", 0xffb48cff } };
    return p;
}

juce::Colour GroupView::tintOf (uint32_t argb) { return argb == 0 ? groupColour : juce::Colour (argb); }

GroupView::GroupView (Canvas& c, int groupId) : canvas (c), id (groupId) {}

void GroupView::sync (const BoxGroup& group, juce::Rectangle<int> membersBounds, std::vector<Port> inputs, std::vector<Port> outputs)
{
    folded = group.folded;
    split = group.split;
    status = split ? juce::String (canvas.getHost().blockStatus (id)) : juce::String();
    if (split && ! status.startsWith ("NATIVE")) startTimerHz (4); // until the native build is in
    name = juce::String (group.name);
    tint = tintOf (group.colour);
    count = (int) group.members.size();
    ins = std::move (inputs);
    outs = std::move (outputs);
    if (folded)
    {
        const int rows = juce::jmax ((int) ins.size(), (int) outs.size(), 1);
        setBounds ((int) group.x, (int) group.y, BoxView::cardWidth + 2 * BoxView::side, BoxView::header + 30 + rows * portRow + 10);
    }
    else
        setBounds (membersBounds.expanded (pad).withTrimmedTop (-tab));
    repaint();
}

juce::Rectangle<float> GroupView::cardArea() const
{
    return folded ? getLocalBounds().toFloat().reduced ((float) BoxView::side, 0.0f) : getLocalBounds().toFloat();
}

juce::Rectangle<float> GroupView::tabArea() const
{
    if (folded) return cardArea().withHeight ((float) BoxView::header);
    return getLocalBounds().toFloat().withHeight ((float) tab).withWidth (juce::jmin ((float) getWidth(), 300.0f));
}

juce::Point<float> GroupView::inputPos (int boxId, const std::string& port) const
{
    for (size_t i = 0; i < ins.size(); ++i)
        if (ins[i].boxId == boxId && ins[i].port == port)
            return { cardArea().getX(), (float) (BoxView::header + 30 + (int) i * portRow + portRow / 2) };
    return { -1.0f, -1.0f };
}

juce::Point<float> GroupView::outputPos (int boxId, const std::string& port) const
{
    for (size_t i = 0; i < outs.size(); ++i)
        if (outs[i].boxId == boxId && outs[i].port == port)
            return { cardArea().getRight(), (float) (BoxView::header + 30 + (int) i * portRow + portRow / 2) };
    return { -1.0f, -1.0f };
}

void GroupView::paint (juce::Graphics& g)
{
    // Zoomed out, the name keeps ~13 px on screen and the small text goes (as on cards).
    const float z = juce::jmax (0.05f, canvas.getZoom());
    const bool far = BoxView::detailFor (z) >= 1;
    const auto label = (folded ? juce::String (juce::CharPointer_UTF8 ("\xe2\x96\xb8  ")) : juce::String (juce::CharPointer_UTF8 ("\xe2\x96\xbe  ")))
                     + name.toUpperCase();
    auto boxes = juce::String (count) + (count == 1 ? " box" : " boxes");
    // A split block says how it runs: on the interpreter (just edited), native
    // code, or why it didn't compile.
    if (split)
        boxes = status.startsWith ("ERROR") ? juce::String ("DOESN'T COMPILE")
              : status == "NATIVE" ? juce::String ("COMPILED") : status == "INTERP" ? juce::String ("COMPILING...") : juce::String ("BLOCK");
    if (! folded)
    {
        // A quiet frame around the boxes, its name on a tab.
        const auto frame = getLocalBounds().toFloat().withTrimmedTop ((float) tab - 4.0f).reduced (1.0f);
        g.setColour (tint.withAlpha (tint == groupColour ? 0.035f : 0.07f));
        g.fillRoundedRectangle (frame, 14.0f);
        g.setColour (tint.withAlpha (0.28f));
        g.drawRoundedRectangle (frame, 14.0f, 1.4f);
        // The tab sits on the frame (its bottom is the frame's top edge, square corners there).
        const auto t = tabArea().withTrimmedTop (4.0f).withBottom (frame.getY() + 1.0f).withTrimmedLeft (1.0f);
        juce::Path tp;
        tp.addRoundedRectangle (t.getX(), t.getY(), t.getWidth(), t.getHeight(), 8.0f, 8.0f, true, true, false, false);
        g.setColour (Ui::bg.brighter (0.08f));
        g.fillPath (tp);
        g.setColour (tint.withAlpha (tint == groupColour ? 0.0f : 0.22f));
        g.fillPath (tp);
        g.setColour (tint.withAlpha (0.5f));
        g.strokePath (tp, juce::PathStrokeType (1.0f));
        g.setColour (Ui::text);
        g.setFont (far ? font (juce::jmin (13.0f / z, t.getHeight() * 0.85f), true) : font (TextSize::title, true).withKerningFactor (0.06f));
        g.drawText (label, t.reduced (12.0f, 0.0f), juce::Justification::centredLeft, true);
        if (far) return;
        // How a split block runs, with a state dot (green compiled, amber building, red error).
        const auto st = t.reduced (12.0f, 0.0f);
        const auto sf = juce::Font (font (TextSize::label, true).withKerningFactor (0.04f));
        const float sw = juce::GlyphArrangement::getStringWidth (sf, boxes);
        g.setFont (sf);
        g.setColour (Ui::text2);
        g.drawText (boxes, st, juce::Justification::centredRight, true);
        if (split)
        {
            const auto dotColour = status.startsWith ("ERROR") ? juce::Colour (0xffe5534b) : status == "NATIVE" ? juce::Colour (0xff57c278) : juce::Colour (0xffe0a33a);
            g.setColour (dotColour);
            g.fillEllipse (juce::Rectangle<float> (6.0f, 6.0f).withCentre ({ st.getRight() - sw - 9.0f, st.getCentreY() }));
        }
        return;
    }

    const auto card = cardArea();
    paintCard (g, card, 10.0f, tint);
    if (far)
    {
        g.setColour (Ui::text);
        g.setFont (font (juce::jmin (13.0f / z, (float) BoxView::header * 0.8f), true));
        g.drawFittedText (label, card.toNearestInt().withHeight (BoxView::header).reduced (12, 0), juce::Justification::centredLeft, 1, 0.6f);
    }
    else
        paintCardTitle (g, card.toNearestInt().withHeight (BoxView::header).reduced (12, 0), label, tint);
    g.setColour (far ? juce::Colours::transparentBlack : Ui::text3);
    g.setFont (font (TextSize::tiny));
    g.drawText (boxes + " (double-click to open)", card.withTrimmedTop ((float) BoxView::header).withHeight (24.0f).reduced (12.0f, 0.0f),
                juce::Justification::centredLeft, true);

    // Ports: each cable that crosses the group's edge, named after where it goes inside.
    g.setFont (font (TextSize::tiny).withStyle ("Italic"));
    for (size_t i = 0; i < ins.size(); ++i)
    {
        const auto p = inputPos (ins[i].boxId, ins[i].port);
        g.setColour (Ui::bg);
        g.fillEllipse (juce::Rectangle<float> (13.0f, 13.0f).withCentre (p));
        g.setColour (juce::Colours::white);
        g.drawEllipse (juce::Rectangle<float> (11.0f, 11.0f).withCentre (p), 2.2f);
        g.setColour (far ? juce::Colours::transparentBlack : Ui::text2);
        g.drawText (ins[i].label, juce::Rectangle<float> (p.x + 12.0f, p.y - 10.0f, card.getWidth() * 0.5f - 14.0f, 20.0f),
                    juce::Justification::centredLeft, true);
    }
    for (size_t i = 0; i < outs.size(); ++i)
    {
        const auto p = outputPos (outs[i].boxId, outs[i].port);
        g.setColour (Ui::bg);
        g.fillEllipse (juce::Rectangle<float> (13.0f, 13.0f).withCentre (p));
        g.setColour (juce::Colours::white);
        g.drawEllipse (juce::Rectangle<float> (11.0f, 11.0f).withCentre (p), 2.2f);
        g.setColour (far ? juce::Colours::transparentBlack : Ui::text2);
        g.drawText (outs[i].label, juce::Rectangle<float> (card.getCentreX() + 2.0f, p.y - 10.0f, card.getWidth() * 0.5f - 14.0f, 20.0f),
                    juce::Justification::centredRight, true);
    }
}

bool GroupView::hitTest (int x, int y)
{
    const auto p = juce::Point<float> ((float) x, (float) y);
    // Open, only the tab takes clicks (the boxes inside stay reachable).
    return folded ? cardArea().contains (p) : tabArea().contains (p);
}

void GroupView::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu()) { menu(); return; }
    moving = true;
    startPos = getPosition();
    grabOffset = e.getEventRelativeTo (getParentComponent()).getPosition() - getPosition();
    canvas.groupDragStarted (id);
}

void GroupView::mouseDrag (const juce::MouseEvent& e)
{
    if (! moving) return;
    const auto at = e.getEventRelativeTo (getParentComponent()).getPosition() - grabOffset;
    canvas.previewGroupMove (at - startPos);
}

void GroupView::mouseUp (const juce::MouseEvent& e)
{
    if (moving && e.getDistanceFromDragStart() > 2)
        canvas.moveGroup (id, (getPosition() - startPos).toFloat());
    else if (moving && getPosition() != startPos)
        canvas.placeBoxes(); // (a click that slipped)
    moving = false;
}

void GroupView::timerCallback()
{
    const auto now = juce::String (canvas.getHost().blockStatus (id));
    if (now != status) { status = now; repaint(); }
    if (! split || status.startsWith ("NATIVE") || status.startsWith ("ERROR")) stopTimer();
}

void GroupView::mouseDoubleClick (const juce::MouseEvent&) { canvas.setFolded (id, ! folded); }

void GroupView::menu()
{
    juce::PopupMenu m;
    int boxes = 0;
    for (const auto& g : canvas.getHost().currentPatch().groups)
        if (g.id == id) boxes = (int) g.members.size();
    MenuLook::addTitle (m, juce::String (name), tint, juce::String (boxes) + (boxes == 1 ? " box" : " boxes"));
    m.addItem (1, folded ? "Open" : "Fold");
    m.addItem (2, "Rename...");
    juce::PopupMenu colours;
    for (size_t i = 0; i < palette().size(); ++i)
    {
        const auto& sw = palette()[i];
        colours.addColouredItem (100 + (int) i, sw.name, tintOf (sw.argb), true, tintOf (sw.argb) == tint);
    }
    m.addSubMenu ("Colour", colours);
    m.addItem (4, "Save to library");
    if (canvas.groupIsAllParts (id) || split)
        m.addItem (5, "Compile as one block", true, split);
    m.addSeparator();
    m.addItem (3, "Ungroup");
    juce::Component::SafePointer<GroupView> safe (this);
    juce::Component::SafePointer<Canvas> safeCanvas (&canvas); // (the menu and rename window may outlive the editor)
    const int groupId = id;
    const bool wasFolded = folded;
    const bool wasSplit = split;
    const auto oldName = name;
    MenuLook::show (m, IlanaTheme::menuOptions (this).withMousePosition(), [safeCanvas, groupId, wasFolded, wasSplit, oldName, safe] (int r)
    {
        auto* cv = safeCanvas.getComponent();
        if (cv == nullptr) return;
        if (r == 1) cv->setFolded (groupId, ! wasFolded);
        if (r == 5) cv->setGroupSplit (groupId, ! wasSplit);
        if (r == 3) cv->ungroup (groupId);
        if (r >= 100 && r < 100 + (int) palette().size()) cv->setGroupColour (groupId, palette()[(size_t) (r - 100)].argb);
        if (r == 4)
        {
            std::string savedAs;
            const bool ok = cv->saveGroupToLibrary (groupId, savedAs);
            ConfirmOverlay::tell (cv, ok ? "Saved to the library" : "Not saved",
                                  ok ? juce::String (savedAs) + " is in the library, under Saved groups." : juce::String ("The group could not be written to the Groups folder."));
        }
        if (r == 2 && safe != nullptr)
        {
            auto* host = IlanaTheme::calloutParent (*safe);
            auto panel = std::make_unique<NamePanel> ("Rename group", juce::String (oldName), [safeCanvas, groupId] (const juce::String& text)
            {
                if (safeCanvas != nullptr) safeCanvas->renameGroup (groupId, text.toStdString());
            });
            const auto at = host->getLocalArea (safe.getComponent(), safe->getLocalBounds()).getIntersection (host->getLocalBounds());
            juce::CallOutBox::launchAsynchronously (std::move (panel), at.withHeight (juce::jmin (at.getHeight(), 24)), host);
        }
    });
}
} // namespace ilm
