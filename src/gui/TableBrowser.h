#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <map>
#include <vector>

#include "../PluginProcessor.h"
#include "../dsp/BuiltInTables.h"
#include "../dsp/TableFactory.h"
#include "IlanaLookAndFeel.h"
#include "TableStack.h"
#include "WindowParts.h"

// Where the editor keeps its settings (set while an editor exists): the
// browser's favourites live there, as the preset browser's do.
inline juce::PropertiesFile*& tableBrowserSettings()
{
    static juce::PropertiesFile* file = nullptr;
    return file;
}

// The wavetables, over the page like the preset picker (ilana 2026-12-26): the groups down the left side, every table
// as its stack of frames. A click puts the table in the oscillator and plays a note with it ("Hear on click"), and the
// window stays for the next try; a double click or Return keeps it and closes. The star puts it under Favourites,
// Mine holds this patch's own tables, and after the synth's groups come the built-in packs (BuiltInTables).
class TableBrowser : public juce::Component,
                     private juce::Timer
{
public:
    TableBrowser (IlanaSynthAudioProcessor& p, juce::String parameterIdIn, juce::Colour colourIn)
        : processorRef (p), parameterId (std::move (parameterIdIn)), colour (colourIn)
    {
        using namespace WindowParts;
        styleSearch (search, "Search tables", colour);
        search.onTextChange = [this] { rebuild(); };
        search.onReturnKey = [this]
        {
            // Return takes the first match, or keeps the table playing.
            if (! search.isEmpty() && ! items.empty())
                pick (items.front().choice);
            close();
        };
        search.onEscapeKey = [this] { escape(); };
        addAndMakeVisible (search);

        hearSwitch.onColour = colour;
        hearSwitch.setToggleState (tableBrowserSettings() == nullptr || tableBrowserSettings()->getBoolValue ("tableHearOnClick", true), juce::dontSendNotification);
        hearSwitch.setTooltip ("Hear on click\nPlay a note with the table each time you pick one.");
        hearSwitch.onClick = [this]
        {
            if (! hearSwitch.getToggleState())
                stopNote();
            if (tableBrowserSettings() != nullptr)
                tableBrowserSettings()->setValue ("tableHearOnClick", hearSwitch.getToggleState());
        };
        addAndMakeVisible (hearSwitch);

        closeButton.setTooltip ("Close (Esc)");
        closeButton.onClick = [this] { close(); };
        addAndMakeVisible (closeButton);

        loadButton.setTooltip ("Load a wavetable (.wav of single-cycle frames), or turn any recording into a wavetable");
        loadButton.onClick = [this] { closeThen (onLoad); };
        editButton.setTooltip ("Draw and shape this table's frames in the wavetable editor (a factory table is copied first)");
        editButton.onClick = [this] { closeThen (onEdit); };
        libraryButton.setTooltip ("Your wavetable library (Documents/ilanaSynth Wavetables), in folders: pick one to load it into this patch");
        libraryButton.onClick = [this] { openLibrary(); };
        for (auto* button : { &loadButton, &editButton, &libraryButton })
            addChildComponent (button);

        groups.marks = false;
        groups.onSelect = [this] (const juce::String& key)
        {
            group = key;
            rebuild();
            viewport.setViewPosition (0, 0);
        };
        addAndMakeVisible (groups);

        content.owner = this;
        viewport.setViewedComponent (&content, false);
        viewport.setScrollBarsShown (true, false);
        viewport.setScrollBarThickness (8);
        addAndMakeVisible (viewport);
        setWantsKeyboardFocus (true);
        shown = current();
        setSize (1032, 584);
        startTimerHz (10);
    }

    ~TableBrowser() override
    {
        stopNote();
        setLookAndFeel (nullptr);
    }

    // The words at the foot show when their callbacks are given.
    void setLoaders (std::function<void()> onLoadIn, std::function<void (const juce::File&)> onLibraryPickIn, std::function<void()> onEditIn = {})
    {
        onLoad = std::move (onLoadIn);
        onLibraryPick = std::move (onLibraryPickIn);
        onEdit = std::move (onEditIn);
        loadButton.setVisible (onLoad != nullptr);
        libraryButton.setVisible (onLibraryPick != nullptr);
        editButton.setVisible (onEdit != nullptr);
        resized();
    }

    // Opens the browser over the page of the editor the component is in.
    static void show (IlanaSynthAudioProcessor& processor, const juce::String& parameterId, juce::Colour colour,
                      juce::Component& target, std::function<void()> onLoadIn = {},
                      std::function<void (const juce::File&)> onLibraryPickIn = {}, std::function<void()> onEditIn = {})
    {
        auto* parent = IlanaTheme::calloutParent (target);
        if (parent == nullptr)
            return;
        auto* browser = new TableBrowser (processor, parameterId, colour); // (the modal manager deletes it once it is closed)
        browser->setLoaders (std::move (onLoadIn), std::move (onLibraryPickIn), std::move (onEditIn));
        browser->setLookAndFeel (&target.getLookAndFeel());
        parent->addAndMakeVisible (browser);
        FloatShadow::attach (*browser, WindowParts::radius);
        browser->setBounds (IlanaTheme::windowArea (*parent));
        browser->enterModalState (false, nullptr, true);
        browser->search.grabKeyboardFocus();
        browser->showCurrent();
    }

    void close()
    {
        stopNote();
        if (isCurrentlyModal (false))
            exitModalState (0);
    }

    void inputAttemptWhenModal() override { close(); }

    void resized() override
    {
        // (off-grid: the picture's own numbers)
        const auto side = 196;
        closeButton.setBounds (getWidth() - 32, 5, 24, 24);
        const auto hearWidth = hearSwitch.preferredWidth();
        hearSwitch.setBounds (closeButton.getX() - Space::s12 - hearWidth, 6, hearWidth, 22);
        searchBox = { side + 4, 6, juce::jmin (420, hearSwitch.getX() - side - Space::s16), 24 };
        search.setBounds (searchBox.withTrimmedLeft (28).withTrimmedRight (Space::s4));

        const auto foot = getHeight() - footHeight;
        groups.setBounds (Space::s6, 34, 178, foot - 34 - Space::s8);
        viewport.setBounds (side, 40, getWidth() - side - Space::s6, foot - 40 - Space::s4);

        auto x = Space::s12;
        for (auto* button : { &loadButton, &editButton, &libraryButton })
            if (button->isVisible())
            {
                button->setBounds (x, foot + 1, button->preferredWidth(), footHeight - 1);
                x = button->getRight() + 20;
            }
        rebuild();
    }

    void paint (juce::Graphics& g) override
    {
        using namespace WindowParts;
        paintCard (g, getLocalBounds().toFloat(), false);
        const juce::Rectangle<int> title (Space::s12, 0, 180, 36);
        words (g, "TABLES", title, titleSize, colour, true);
        words (g, "for " + oscName(), title.withTrimmedLeft (textWidth ("TABLES", titleSize, true) + Space::s8), 14.2f, IlanaTheme::Ui::text3);
        paintSearch (g, searchBox.toFloat());
        paintRule (g, { Space::s12, getHeight() - footHeight, getWidth() - 2 * Space::s12, 1 });
        words (g, juce::String (items.size()) + (items.size() == 1 ? " table" : " tables"),
               { getWidth() - 212, getHeight() - footHeight + 1, 200, footHeight - 1 }, noteSize, IlanaTheme::Ui::text3, false, juce::Justification::centredRight);
    }

    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress::escapeKey)
            escape();
        else if (key == juce::KeyPress::returnKey)
            close();
        else if (key == juce::KeyPress::leftKey || key == juce::KeyPress::rightKey)
            step (key == juce::KeyPress::rightKey ? 1 : -1);
        else if (key == juce::KeyPress::upKey || key == juce::KeyPress::downKey)
            step (key == juce::KeyPress::downKey ? columns : -columns);
        else
            return false;
        return true;
    }

    // How a factory table's name shows here: spaced Title Case ("DriveSaw"
    // reads "Drive Saw"), and ANALOG's "Basic" reads "Analog Saw" so it isn't
    // taken for the BASIC group. Display only: the stored names (and the
    // patches that keep them) don't change.
    static juce::String displayName (int index, const juce::String& name)
    {
        if (index == 0 && name == "Basic")
            return "Analog Saw";

        juce::String spaced;
        juce::juce_wchar previous = 0;

        for (auto pointer = name.getCharPointer(); ! pointer.isEmpty();)
        {
            const auto c = pointer.getAndAdvance();

            if (juce::CharacterFunctions::isUpperCase (c) && juce::CharacterFunctions::isLowerCase (previous))
                spaced << " ";

            spaced << juce::String::charToString (c);
            previous = c;
        }

        auto words = juce::StringArray::fromTokens (spaced, " ", "");

        for (auto& word : words)
            word = word.substring (0, 1).toUpperCase() + word.substring (1);

        return words.joinIntoString (" ");
    }

    // For the tests: the search, a group, the tables shown, and picking a built-in table.
    void pickBuiltInTable (int index) { pick (builtInBase() + index); }
    void setSearchText (const juce::String& text) { search.setText (text, true); }
    void selectGroup (const juce::String& key) { groups.selected = key; groups.repaint(); groups.onSelect (key); }

    juce::StringArray getGroups() const
    {
        juce::StringArray keys;
        for (const auto& entry : groups.entries)
            keys.add (entry.key);
        return keys;
    }

    juce::StringArray getShownNames() const
    {
        juce::StringArray names;
        for (const auto& item : items)
            names.add (item.name);
        return names;
    }

private:
    static constexpr int footHeight = 28, columns = 6, rowStep = 129, tileHeight = 124; // off-grid
    inline static const juce::String favouritesKey { "*fav" }, mineKey { "*mine" };

    struct Item
    {
        int choice = 0;
        juce::String name, group, folder;
    };

    struct Content : public juce::Component,
                     public juce::TooltipClient
    {
        TableBrowser* owner = nullptr;

        // A long table name is cut in its tile: the tip carries all of it, and the folder a pack keeps it in.
        juce::String getTooltip() override
        {
            const auto* item = owner != nullptr ? owner->itemAtIndex (owner->hovered) : nullptr;
            return item == nullptr ? juce::String() : owner->overStar ? "Favourite" : item->name + (item->folder.isNotEmpty() ? "\n" + item->folder : juce::String());
        }

        void paint (juce::Graphics& g) override { owner->paintTiles (g); }
        void mouseMove (const juce::MouseEvent& event) override { owner->hoverAt (event.getPosition()); }
        void mouseExit (const juce::MouseEvent&) override { owner->hoverAt ({ -1, -1 }); }
        void mouseUp (const juce::MouseEvent& event) override { if (! event.mouseWasDraggedSinceMouseDown()) owner->clickAt (event.getPosition()); }
        void mouseDoubleClick (const juce::MouseEvent& event) override { if (! owner->overStar && owner->indexAt (event.getPosition()) >= 0) owner->close(); }
    };

    // ---------------------------------------------------------------- the lists

    std::vector<Item> allItems() const
    {
        std::vector<Item> all;
        const auto names = TableFactory::getFactoryTableNames();
        const auto categories = TableFactory::getFactoryTableCategories();
        for (const auto& category : TableFactory::getCategoryOrder())
            for (int i = 0; i < names.size(); ++i)
                if (categories[i] == category)
                    all.push_back ({ i, displayName (i, names[i]), category, {} });

        // Only the slots that hold a table: the rest are empty names.
        for (int slot = 0; slot < IlanaSynthAudioProcessor::numUserSlots; ++slot)
            if (processorRef.isUserSlotEdited (slot) || names.size() + slot == current())
                all.push_back ({ names.size() + slot, "User " + juce::String (slot + 1), mineKey, {} });

        for (int k = 0; k < BuiltInTables::count(); ++k)
        {
            const auto folder = BuiltInTables::group (k);
            all.push_back ({ builtInBase() + k, BuiltInTables::name (k), folder.upToFirstOccurrenceOf (" / ", false, false), folder });
        }
        return all;
    }

    void rebuild()
    {
        const auto all = allItems();
        const auto wanted = juce::StringArray::fromTokens (search.getText().trim().toLowerCase(), " ", "");
        const auto factory = TableFactory::getFactoryTableNames();
        const auto matches = [&] (const Item& item)
        {
            const auto text = (item.name + " " + (item.choice < factory.size() ? factory[item.choice] + " " : juce::String())
                               + (item.group == mineKey ? "mine user" : item.group + " " + item.folder)).toLowerCase();
            return std::all_of (wanted.begin(), wanted.end(), [&] (const auto& word) { return text.contains (word); });
        };

        // Each group with how many of its tables the search leaves.
        groups.entries = { { {}, "All", 0, {}, false, false }, { favouritesKey, "Favourites", 0, {}, false, false }, { mineKey, "Mine", 0, {}, false, false } };
        const auto entryOf = [this] (const juce::String& key) -> WindowParts::CategoryList::Entry&
        {
            for (auto& entry : groups.entries)
                if (entry.key == key)
                    return entry;
            groups.entries.push_back ({ key, key, 0, {}, groups.entries.size() == 3, false });
            return groups.entries.back();
        };

        items.clear();
        for (const auto& item : all)
        {
            entryOf (item.group);
            if (! matches (item))
                continue;
            ++groups.entries[0].count;
            ++entryOf (item.group).count;
            const auto starred = isFavourite (item);
            if (starred)
                ++groups.entries[1].count;
            if (group.isEmpty() || group == item.group || (group == favouritesKey && starred))
                items.push_back (item);
        }
        groups.selected = group;
        groups.repaint();

        hovered = -1;
        const auto rows = ((int) items.size() + columns - 1) / columns;
        content.setSize (juce::jmax (60, viewport.getWidth() - 10), juce::jmax (rows * rowStep, viewport.getHeight()));
        content.repaint();
        repaint();
    }

    int builtInBase() const { return TableFactory::getFactoryTableNames().size() + IlanaSynthAudioProcessor::numUserSlots; }

    int current() const
    {
        const auto* value = processorRef.apvts.getRawParameterValue (parameterId);
        return value != nullptr ? (int) value->load() : 0;
    }

    juce::String oscName() const
    {
        const auto osc = parameterId.retainCharacters ("0123456789");
        return parameterId.startsWith ("osc") && osc.isNotEmpty() ? "OSC " + osc : parameterId.upToFirstOccurrenceOf ("_", false, false).toUpperCase();
    }

    // (A factory table's star is kept under its name, as before; a pack's under its path.)
    juce::String starKey (const Item& item) const
    {
        const auto names = TableFactory::getFactoryTableNames();
        return item.choice < names.size() ? "tablefav_" + names[item.choice]
               : item.choice >= builtInBase() ? "tablefav_" + BuiltInTables::path (item.choice - builtInBase()) : juce::String();
    }

    bool isFavourite (const Item& item) const
    {
        const auto key = starKey (item);
        return key.isNotEmpty() && tableBrowserSettings() != nullptr && tableBrowserSettings()->getValue (key) == "1";
    }

    // ---------------------------------------------------------------- the tiles

    juce::Rectangle<int> tileBounds (int index) const
    {
        const auto step = (float) content.getWidth() / (float) columns;
        const auto left = juce::roundToInt (step * (float) (index % columns));
        return { left, index / columns * rowStep, juce::roundToInt (step * (float) (index % columns + 1)) - left - Space::s4, tileHeight };
    }

    juce::Rectangle<int> starBounds (int index) const
    {
        const auto tile = tileBounds (index);
        return { tile.getRight() - 28, tile.getBottom() - 29, 28, 28 }; // off-grid
    }

    const Item* itemAtIndex (int index) const { return juce::isPositiveAndBelow (index, (int) items.size()) ? &items[(size_t) index] : nullptr; }

    int indexAt (juce::Point<int> position) const
    {
        if (position.y < 0 || position.x < 0)
            return -1;
        const auto first = position.y / rowStep * columns;
        for (int i = first; i < juce::jmin (first + columns, (int) items.size()); ++i)
            if (tileBounds (i).contains (position))
                return i;
        return -1;
    }

    void paintTiles (juce::Graphics& g)
    {
        using namespace WindowParts;
        if (items.empty())
        {
            const auto text = ! search.isEmpty() ? "No tables match \"" + search.getText().trim() + "\"."
                              : group == favouritesKey ? juce::String ("No favourites yet. Click the star on a table to add it.")
                                                       : juce::String ("No tables of your own in this patch yet. Load a sound as a table, or edit one.");
            words (g, text, content.getLocalBounds().withHeight (80), textSize, IlanaTheme::Ui::text3, false, juce::Justification::centred);
            return;
        }

        const auto clip = g.getClipBounds();
        const auto playing = current();
        for (int i = juce::jmax (0, clip.getY() / rowStep * columns); i < (int) items.size() && tileBounds (i).getY() < clip.getBottom(); ++i)
        {
            const auto tile = tileBounds (i);
            if (! tile.intersects (clip))
                continue;
            const auto& item = items[(size_t) i];
            const auto selected = item.choice == playing;
            const auto over = i == hovered;
            const auto fill = selected ? IlanaTheme::Ui::hover : IlanaTheme::Ui::well.interpolatedWith (IlanaTheme::Ui::hover, over ? 0.45f : 0.0f);
            g.setColour (fill);
            g.fillRoundedRectangle (tile.toFloat(), 8.0f);

            const auto picture = tile.withHeight (90).reduced (Space::s8, 0).withTrimmedTop (Space::s12);
            if (selected)
                paintStack (g, item.choice, picture.toFloat(), colour, fill);
            else
                drawCached (g, item.choice, picture);

            auto foot = tile.withTop (tile.getBottom() - 30).withTrimmedLeft (Space::s8 + 1); // off-grid
            const auto star = starBounds (i);
            const auto canStar = tableBrowserSettings() != nullptr && starKey (item).isNotEmpty();
            words (g, item.name, foot.withRight (canStar ? star.getX() + Space::s4 : tile.getRight() - Space::s8), 15.0f, IlanaTheme::Ui::text, selected);
            if (canStar)
            {
                const auto starred = isFavourite (item);
                g.setColour (starred ? favourite : over && overStar ? IlanaTheme::Ui::text : IlanaTheme::Ui::text3.withAlpha (over ? 0.9f : 0.45f));
                g.fillPath (IlanaIcons::make (starred ? IlanaIcons::Icon::Star : IlanaIcons::Icon::StarOutline, star.toFloat().withSizeKeepingCentre (12.0f, 12.0f)));
            }
        }
    }

    void paintStack (juce::Graphics& g, int choice, juce::Rectangle<float> area, juce::Colour ink, juce::Colour behind)
    {
        if (choice >= builtInBase())
        {
            const auto& frames = BuiltInTables::preview (choice - builtInBase()).frames;
            if (! frames.empty())
                TableStack::paint (g, area, ink, behind, [&] (int layer, int point) { return frames[(size_t) layer][(size_t) point]; });
            return;
        }

        const auto* table = processorRef.getWavetable (choice);
        if (table == nullptr || table->getNumFrames() == 0)
            WindowParts::words (g, "Empty", area.toNearestInt(), WindowParts::noteSize, IlanaTheme::Ui::text3, false, juce::Justification::centred);
        else
            TableStack::paint (g, area, ink, behind, [table] (int layer, int point) { return TableStack::sampleOf (*table, layer, point); });
    }

    // A tile's grey stack is drawn once and kept while it is near the view, so the list scrolls smoothly.
    void drawCached (juce::Graphics& g, int choice, juce::Rectangle<int> area)
    {
        const auto scale = g.getInternalContext().getPhysicalPixelScaleFactor();
        if (! juce::approximatelyEqual (scale, cachedScale) || pictures.size() > 120)
        {
            pictures.clear();
            cachedScale = scale;
        }
        auto& picture = pictures[{ choice, area.getWidth() }];
        if (! picture.isValid())
        {
            picture = juce::Image (juce::Image::ARGB, juce::jmax (1, juce::roundToInt ((float) area.getWidth() * scale)),
                                   juce::jmax (1, juce::roundToInt ((float) area.getHeight() * scale)), true);
            juce::Graphics pg (picture);
            pg.addTransform (juce::AffineTransform::scale (scale));
            paintStack (pg, choice, area.withZeroOrigin().toFloat(), juce::Colour (0xffaab0bb), IlanaTheme::Ui::well);
        }
        g.setOpacity (1.0f);
        g.drawImage (picture, area.toFloat());
    }

    void hoverAt (juce::Point<int> position)
    {
        const auto index = indexAt (position);
        const auto star = index >= 0 && starBounds (index).contains (position);
        if (index == hovered && star == overStar)
            return;
        for (const auto each : { hovered, index })
            if (each >= 0)
                content.repaint (tileBounds (each));
        hovered = index;
        overStar = star;
    }

    void clickAt (juce::Point<int> position)
    {
        const auto index = indexAt (position);
        if (index < 0)
            return;
        const auto item = items[(size_t) index];
        const auto key = starKey (item);
        if (starBounds (index).contains (position) && key.isNotEmpty() && tableBrowserSettings() != nullptr)
        {
            tableBrowserSettings()->setValue (key, isFavourite (item) ? "0" : "1");
            tableBrowserSettings()->saveIfNeeded();
            rebuild();
            return;
        }
        grabKeyboardFocus(); // (the arrows walk the tiles from here)
        pick (item.choice);
    }

    // ---------------------------------------------------------------- picking and hearing

    void pick (int choice)
    {
        if (choice >= builtInBase())
            BuiltInTables::build (choice - builtInBase()); // ready before the first note

        if (auto* parameter = processorRef.apvts.getParameter (parameterId); parameter != nullptr && choice != current())
            processorRef.performEdit (parameter->getName (64), [parameter, choice]
            {
                parameter->beginChangeGesture();
                HandEdit::set (*parameter, parameter->convertTo0to1 ((float) choice));
                parameter->endChangeGesture();
            });

        shown = current();
        content.repaint();
        if (hearSwitch.getToggleState() && isShowing())
            playNote();
    }

    void step (int by)
    {
        auto index = -1;
        for (int i = 0; i < (int) items.size(); ++i)
            if (items[(size_t) i].choice == current())
                index = i;
        const auto next = index < 0 ? 0 : index + by;
        if (! juce::isPositiveAndBelow (next, (int) items.size()))
            return;
        pick (items[(size_t) next].choice);
        showCurrent();
    }

    // Scrolls until the table that plays is in view.
    void showCurrent()
    {
        for (int i = 0; i < (int) items.size(); ++i)
            if (items[(size_t) i].choice == current())
            {
                const auto tile = tileBounds (i);
                const auto top = viewport.getViewPositionY(), room = viewport.getViewHeight();
                if (tile.getY() < top || tile.getBottom() > top + room)
                    viewport.setViewPosition (0, juce::jmax (0, tile.getY() - (tile.getY() < top ? 0 : room - tile.getHeight())));
                return;
            }
    }

    void playNote()
    {
        const auto generation = ++noteGeneration;
        noteOn = true;
        processorRef.triggerPreviewNote (60, true, 0.7f);
        juce::Component::SafePointer<TableBrowser> safeThis (this);
        juce::Timer::callAfterDelay (700, [safeThis, generation]
        {
            if (safeThis != nullptr && safeThis->noteGeneration == generation)
                safeThis->stopNote();
        });
    }

    void stopNote()
    {
        ++noteGeneration;
        if (noteOn)
            processorRef.triggerPreviewNote (60, false);
        noteOn = false;
    }

    // (An undo, a host or the arrows on the page can change the table while the window is open.)
    void timerCallback() override
    {
        if (const auto now = current(); now != shown)
        {
            shown = now;
            content.repaint();
        }
    }

    // ---------------------------------------------------------------- closing

    // Escape clears the search first, then closes.
    void escape()
    {
        if (! search.isEmpty())
            search.setText ({}, true);
        else
            close();
    }

    void closeThen (const std::function<void()>& action)
    {
        const auto then = action;
        close();
        if (then != nullptr)
            juce::MessageManager::callAsync (then);
    }

    void openLibrary()
    {
        const auto anchor = libraryButton.getScreenBounds();
        const auto pickFile = onLibraryPick;
        juce::Component::SafePointer<juce::Component> host (IlanaTheme::calloutParent (*this));
        closeThen ([pickFile, anchor, host]
        {
            if (host == nullptr || pickFile == nullptr)
                return;
            auto files = std::make_shared<std::vector<juce::File>>();
            juce::PopupMenu menu;
            buildLibraryMenu (WavetableDoc::getLibraryFolder(), menu, *files);
            if (files->empty())
                menu.addItem (-1, "The library is empty: save tables from the wavetable editor to fill it", false);
            MenuLook::show (menu, IlanaTheme::menuOptions (host.getComponent()).withTargetScreenArea (anchor), [pickFile, files, host] (int result)
            {
                if (host != nullptr && result >= libraryItemBase && (size_t) (result - libraryItemBase) < files->size())
                    pickFile ((*files)[(size_t) (result - libraryItemBase)]);
            });
        });
    }

    // The library as nested menus, folders first; every file gets the next id
    // from libraryItemBase, in the order of files.
    static constexpr int libraryItemBase = 1000;

    static void buildLibraryMenu (const juce::File& folder, juce::PopupMenu& menu, std::vector<juce::File>& files)
    {
        juce::Array<juce::File> folders (folder.findChildFiles (juce::File::findDirectories, false));
        folders.sort();
        for (const auto& sub : folders)
        {
            // The synth carries these itself now (the built-in packs).
            if (sub.getFileName() == "Surge Packs" && BuiltInTables::count() > 0)
                continue;

            juce::PopupMenu inner;
            const auto before = files.size();
            buildLibraryMenu (sub, inner, files);
            if (files.size() > before)
                menu.addSubMenu (sub.getFileName(), inner);
        }

        juce::Array<juce::File> tables (folder.findChildFiles (juce::File::findFiles, false, "*.wav"));
        tables.sort();
        for (const auto& file : tables)
        {
            menu.addItem (libraryItemBase + (int) files.size(), file.getFileNameWithoutExtension());
            files.push_back (file);
        }
    }

    IlanaSynthAudioProcessor& processorRef;
    juce::String parameterId;
    juce::Colour colour;
    juce::TextEditor search;
    WindowParts::WordSwitch hearSwitch { "Hear on click" };
    WindowParts::GlyphButton closeButton { WindowParts::GlyphButton::Glyph::cross, "Close" };
    WindowParts::TextAction loadButton { "Load a sound as a table..." }, editButton { "Edit this table..." }, libraryButton { "Your library..." };
    WindowParts::CategoryList groups;
    juce::Viewport viewport;
    Content content;
    std::function<void()> onLoad, onEdit;
    std::function<void (const juce::File&)> onLibraryPick;
    juce::Rectangle<int> searchBox;
    juce::String group;
    std::vector<Item> items;
    int hovered = -1, shown = 0, noteGeneration = 0;
    bool overStar = false, noteOn = false;
    std::map<std::pair<int, int>, juce::Image> pictures;
    float cachedScale = 0.0f;
};
