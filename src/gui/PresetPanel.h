#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <map>

#include "../PluginProcessor.h"
#include "../PresetNames.h"
#include "AnimationUtils.h"
#include "IlanaLookAndFeel.h"
#include "PresetDetails.h"
#include "WindowParts.h"

// The preset browser (ilana 2026-12-26, ui-rethink-windows-2026-12-26/1-preset-picker.png): one card over the page area,
// or (the window key at its top right) a drop-down under the preset name. Categories with their counts on the left,
// a search and the list in the middle, the preset itself on the right.
//   click        load the preset and keep browsing
//   double-click load it (and close, as a drop-down)
//   up / down    step through the list, loading as you go
//   Space        play C3
//   Enter        keep the selected preset and close
//   Esc closes; so does a click outside the drop-down
// Clicking the star on a row makes it a favourite. SORT orders the list; BANK shows only the DX7 voices, all of
// them or one cartridge's (ROM1A, ROM1B..., Dexed's and imported ones): they sit in the categories of what they
// sound like. Each preset carries 3-6 descriptive tags (factory ones from tools/tag_presets.py), as words on its
// row and above the list, where a click filters by them (several narrow it); a tag under the pointer on a row
// filters too. A row's tooltip names its macros. A voice a later DX7 cartridge repeats is listed once ("also in
// ROM4A"), and under its own bank.
class PresetPanel : public juce::Component,
                    private juce::ListBoxModel,
                    private juce::KeyListener,
                    private IlanaAnim::FrameTimer
{
public:
    explicit PresetPanel (IlanaSynthAudioProcessor& processor, juce::PropertiesFile* settingsIn)
        : processorRef (processor),
          settings (settingsIn)
    {
        Presets::migrateRenamedPresetSettings (settings);
        setWantsKeyboardFocus (true);

        WindowParts::styleSearch (search, "Search names, tags and banks", IlanaTheme::accent());
        search.onTextChange = [this] { rebuild(); };
        search.onReturnKey = [this] { loadRow (juce::jmax (0, list.getSelectedRow()), true); };
        search.onEscapeKey = [this] { close(); };
        search.addKeyListener (this);
        addAndMakeVisible (search);

        sidebar.onSelect = [this] (const juce::String& key)
        {
            filterKey = key;
            rebuild();
        };
        addAndMakeVisible (sidebar);

        list.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
        list.setColour (juce::ListBox::outlineColourId, juce::Colours::transparentBlack);
        list.setOutlineThickness (0);
        list.setRowHeight (rowHeight);
        list.setModel (this);
        list.addKeyListener (this);
        addAndMakeVisible (list);

        saveAsButton.onClick = [this]
        {
            if (onSaveAs != nullptr)
                onSaveAs();
        };
        deleteButton.onClick = [this] { deleteSelected(); };
        folderButton.onClick = [this] { processorRef.getUserPresetDirectory().revealToUser(); };
        folderButton.setTooltip ("Open your user preset folder");
        surpriseButton.onClick = [this] { loadRandom(); };
        surpriseButton.setTooltip ("Random preset\nLoads a random preset from the list shown.");
        importButton.onClick = [this]
        {
            if (onImportSyx != nullptr)
                onImportSyx();
        };
        importButton.setTooltip ("Import a DX7 or Dexed bank (.syx): its voices become your presets, under the DX7 chip");

        for (auto* button : { &surpriseButton, &saveAsButton, &importButton, &folderButton, &deleteButton })
            addAndMakeVisible (button);

        surpriseButton.ink = IlanaTheme::Ui::text;
        surpriseButton.glyph = [] (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour colour)
        {
            g.setColour (colour);
            g.fillPath (IlanaIcons::make (IlanaIcons::Icon::Dice, box));
        };
        updateDeleteButton();

        sortMode = settings != nullptr ? juce::jlimit (0, 3, settings->getIntValue ("presetSort", 0)) : 0;
        sortButton.setTooltip ("Sort the list by name, by category, with favourites first, or with the ones you loaded last first");
        sortButton.onClick = [this] { showSortMenu(); };
        addAndMakeVisible (sortButton);
        updateSortButton();
        bankButton.setTooltip ("Every preset, or only the DX7 voices (all of them, or one cartridge's)");
        bankButton.onClick = [this] { showBankMenu(); };
        addAndMakeVisible (bankButton);
        starButton.setTooltip ("Favourite (Ctrl+L)");
        starButton.onClick = [this] { toggleFavourite (shownInDetails()); };
        addAndMakeVisible (starButton);

        chips.onClick = [this] (const juce::String& key) { chipClicked (key); };
        addChildComponent (chips);

        dockButton.setTooltip ("Open the browser over the page, with each preset's details, and keep it open while you load");
        dockButton.onClick = [this]
        {
            if (onDockRequest != nullptr)
                onDockRequest (! docked);
        };
        addAndMakeVisible (dockButton);

        // Audition (S15-1): PLAY sounds C3 through the loaded preset (a
        // click about a second, held for as long as it is down); AUTO-PLAY
        // does it after every pick. Space does the same in the list.
        playButton.setTooltip ("Play C3\nHolds the note while pressed, about a second on a click. Space does the same in the list.");
        playButton.onStateChange = [this]
        {
            if (playButton.isDown())
                startAudition();
            else if (auditioning && juce::Time::getMillisecondCounter() - auditionStarted >= auditionMs)
                stopAudition();
        };
        playButton.glyph = [] (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour colour)
        {
            juce::Path triangle;
            triangle.addTriangle (box.getX() + 1.0f, box.getY(), box.getX() + 1.0f, box.getBottom(), box.getRight(), box.getCentreY());
            g.setColour (colour);
            g.fillPath (triangle);
        };
        addChildComponent (playButton);
        autoPlayButton.setToggleState (settings != nullptr && settings->getBoolValue ("presetAutoPlay", false), juce::dontSendNotification);
        autoPlayButton.setTooltip ("Auto-play\nPlay C3 each time you pick a preset.");
        autoPlayButton.onClick = [this]
        {
            if (! autoPlayButton.getToggleState())
                stopAudition();
            if (settings != nullptr)
                settings->setValue ("presetAutoPlay", autoPlayButton.getToggleState());
        };
        addChildComponent (autoPlayButton);

        closeDockButton.setTooltip ("Close the browser");
        closeDockButton.onClick = [this] { close(); };
        addAndMakeVisible (closeDockButton);
    }

    ~PresetPanel() override
    {
        stopAudition();
        stopWatchingClicks();

        if (auto* parent = scrim.getParentComponent())
            parent->removeChildComponent (&scrim);
    }

    // The area dimmed behind the open browser (in the parent's coordinates),
    // so it reads as on top; a click there closes it.
    void setScrimArea (juce::Rectangle<int> area) { scrimArea = area; }

    // The editor completes the request after any confirmation over an edited patch.
    std::function<void (int, std::function<void (bool loaded)>)> onLoad;
    std::function<void()> onFavouriteChanged;
    // SAVE AS pressed (the editor opens its save panel).
    std::function<void()> onSaveAs;
    // A user preset's "Rename or edit info..." (its index).
    std::function<void (int)> onEditInfo;
    // IMPORT .SYX pressed (the editor asks for the file and imports it).
    std::function<void()> onImportSyx;
    // DOCK / FLOAT pressed (true: dock over the page), and the docked cross.
    std::function<void (bool)> onDockRequest;
    std::function<void()> onDockedClose;
    // The drop-down finished closing (a browsing session ended).
    std::function<void()> onClosed;

    // Docked: a panel over the page area that stays open (no scrim, outside
    // clicks and Esc leave it alone). Undocked: the drop-down.
    void setDocked (bool shouldDock)
    {
        if (docked == shouldDock)
            return;

        docked = shouldDock;
        dockButton.setButtonText (docked ? "FLOAT" : "DOCK");
        dockButton.setTooltip (docked ? "Back to the drop-down under the preset name"
                                      : "Open the browser over the page, with each preset's details, and keep it open while you load");

        if (docked)
        {
            stopWatchingClicks();
            scrim.setVisible (false);
            closing = false;
            appear = 1.0f;
            setAlpha (1.0f);
            setTransform ({});
        }

        resized();
        repaint();
    }

    bool isDocked() const { return docked; }

    // The preset name box: clicks on it are left to it (it toggles us).
    void setAnchor (juce::Component* anchorComponent) { anchor = anchorComponent; }

    // Back to the preset that is loaded (a load the user cancelled).
    void selectLoadedPreset() { showCurrentPreset(); list.repaint(); }

    void refresh()
    {
        // The selection follows its preset, not its old place in the list (a
        // save or import moves the others; DELETE named a neighbour).
        const auto selectedName = juce::isPositiveAndBelow (selectedPreset, names.size()) ? names[selectedPreset] : juce::String();
        names = processorRef.getAllPresetNames();
        if (selectedPreset >= 0)
            selectedPreset = selectedName.isNotEmpty() ? names.indexOf (selectedName) : -1;
        macroTextCache.clear();
        infoCache.clear();
        categories = processorRef.getAllPresetCategories();
        tags = processorRef.getAllPresetTags();
        banks = processorRef.getAllPresetBanks();
        repeats = processorRef.getPresetRepeats();
        shownNames.clear();
        tagLists.clear();
        alsoIn.assign ((size_t) names.size(), {});

        for (int i = 0; i < names.size(); ++i)
        {
            shownNames.add (banks[i].isNotEmpty() ? Presets::dx7DisplayName (names[i]) : names[i]);
            auto tagList = tagsOf (tags[i]);

            // Every DX7 voice is FM: the tag would tell nothing (review 7).
            if (banks[i].isNotEmpty())
            {
                tagList.removeString ("FM", true);
                tagList.removeString ("DX7", true);
            }

            tagLists.push_back (tagList);
        }

        // A voice a later cartridge repeats lists that bank ("also in ROM4A").
        for (int i = 0; i < names.size(); ++i)
            if (const auto original = repeats[i]; juce::isPositiveAndBelow (original, names.size()))
                alsoIn[(size_t) original].add (banks[i] + (shownNames[i] != shownNames[original] ? " (as " + shownNames[i] + ")" : juce::String()));

        rebuildSidebar();
        rebuild();
    }

    void open()
    {
        refresh();

        if (docked)
        {
            closing = false;
            appear = 1.0f;
            setAlpha (1.0f);
            setTransform ({});
            setVisible (true);
            toFront (false);
            showCurrentPreset();
            startTimerHz (20);
            return;
        }

        if (! isVisible())
        {
            appear = 0.0f;
            setAlpha (0.0f);

            if (auto* parent = getParentComponent(); parent != nullptr && ! scrimArea.isEmpty())
            {
                if (scrim.getParentComponent() != parent)
                {
                    parent->addChildComponent (scrim);
                    scrim.onClick = [this] { close(); };
                }

                scrim.setBounds (scrimArea);
                scrim.setLevel (0.0f);
                scrim.setVisible (true);
                scrim.toFront (false);
            }

            setVisible (true);
            toFront (false);
        }

        closing = false;
        watchClicks();
        showCurrentPreset();
        search.grabKeyboardFocus();
        startTimerHz (60);
    }

    // Docked, closing is the editor's (it gives the page back).
    void close()
    {
        ++loadGeneration;
        stopAudition();
        if (docked)
        {
            if (isVisible() && onDockedClose != nullptr)
                onDockedClose();

            return;
        }

        if (! isVisible())
            return;

        closing = true;
        stopWatchingClicks();
        startTimerHz (60);
    }

    bool isOpen() const { return isVisible() && ! closing; }

    void visibilityChanged() override
    {
        if (! isVisible())
        {
            ++loadGeneration;
            stopAudition();
        }
    }

    // Sort orders (kept in the settings).
    enum SortMode { sortByName = 0, sortByCategory, sortFavouritesFirst, sortRecentFirst };

    void setSortMode (int mode)
    {
        sortMode = juce::jlimit (0, 3, mode);

        if (settings != nullptr)
        {
            settings->setValue ("presetSort", sortMode);
            settings->saveIfNeeded();
        }

        updateSortButton();
        rebuild();
    }

    int getSortMode() const { return sortMode; }

    // Shows only the DX7 voices, of one bank ("" for every bank); after an
    // import, the editor opens the browser on the new bank this way.
    void showDx7Bank (const juce::String& bank)
    {
        filterKey = {};
        sidebar.selected = {};
        sidebar.repaint();
        dx7Only = true;
        bankFilter = bank;
        rebuild();
    }

    // For the tests: the sidebar's choice ("" is All, a category's name,
    // or "*fav" / "*user"), the search, the names listed (as saved, and as
    // shown), the chips, and a click on a row at x (the star is the first
    // 30 px; tag chips on the row filter).
    void selectFilter (const juce::String& key)
    {
        filterKey = key;
        sidebar.selected = key;
        sidebar.repaint();
        rebuild();
    }

    void setSearchText (const juce::String& text) { search.setText (text, true); }

    juce::StringArray getListedNames() const
    {
        juce::StringArray shown;

        for (auto index : filtered)
            shown.add (names[index]);

        return shown;
    }

    juce::StringArray getListedDisplayNames() const
    {
        juce::StringArray shown;

        for (auto index : filtered)
            shown.add (shownNames[index]);

        return shown;
    }

    juce::StringArray getSidebarKeys() const
    {
        juce::StringArray keys;

        for (const auto& entry : sidebar.entries)
            keys.add (entry.key);

        return keys;
    }

    juce::StringArray getChipKeys() const
    {
        juce::StringArray keys;

        for (const auto& chip : chips.entries)
            keys.add (chip.key);

        return keys;
    }

    // The tag chips drawn on a preset's row (in the list shown).
    juce::StringArray getRowTags (int row) const
    {
        juce::StringArray shown;

        if (juce::isPositiveAndBelow (row, filtered.size()))
            for (const auto& box : rowTagBoxes (filtered[row], list.getVisibleRowWidth(), list.getRowHeight()))
                shown.add (box.second);

        return shown;
    }

    juce::String getRowTooltip (int row) { return getTooltipForRow (row); }
    bool isDeleteEnabled() const { return deleteButton.isEnabled(); }
    juce::String getDeleteTooltip() { return deleteButton.getTooltip(); }
    juce::Rectangle<int> getListBounds() const { return list.getBounds(); }
    int getListRowHeight() const { return list.getRowHeight(); }

    void clickChip (const juce::String& key) { chipClicked (key); }
    juce::Rectangle<int> getChipBounds (const juce::String& key) const { return chips.getChipBounds (key); }
    int getChipRowWidth() const { return chips.getWidth(); }

    juce::String getChipLabel (const juce::String& key) const
    {
        for (const auto& chip : chips.entries)
            if (chip.key == key)
                return chip.label;

        return {};
    }

    void clickRow (int row, int x)
    {
        const juce::MouseEvent event (juce::Desktop::getInstance().getMainMouseSource(), { (float) x, (float) rowHeight * 0.5f },
                                      {}, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &list, &list, juce::Time::getCurrentTime(),
                                      { (float) x, (float) rowHeight * 0.5f }, juce::Time::getCurrentTime(), 1, false);
        listBoxItemClicked (row, event);
    }

    void paint (juce::Graphics& g) override
    {
        using namespace WindowParts;
        if (! docked)
            FloatShadow::paintUnder (g, cardBounds().toFloat(), radius);
        paintCard (g, cardBounds().toFloat(), false);

        const auto card = cardBounds();
        auto title = card.withHeight (34).withTrimmedLeft (Space::s12); // off-grid
        words (g, "PRESETS", title, titleSize, IlanaTheme::Ui::text, true);
        words (g, juce::String (filtered.size()) + " of " + juce::String (names.size() - repeatCount()),
               title.withTrimmedLeft (textWidth ("PRESETS", titleSize, true) + Space::s8), 14.2f, IlanaTheme::Ui::text3);

        paintSearch (g, searchBox.toFloat());

        if (filtered.isEmpty())
        {
            g.setColour (IlanaTheme::Ui::text3);
            g.setFont (IlanaTheme::font (textSize));
            IlanaTheme::drawFitted (g, filterKey == favouritesKey && search.isEmpty() && selectedTags.isEmpty()
                                  ? juce::String ("No favourites yet. Click the star on a preset to add it.")
                                  : filterKey == recentKey && search.isEmpty() && selectedTags.isEmpty()
                                  ? juce::String ("Nothing loaded from this browser yet.")
                                  : juce::String ("No presets match. Clear the search or a tag to see more."),
                              list.getBounds().reduced (Space::s16, 0).withHeight (80), juce::Justification::centred, 2); // off-grid
        }

        paintDetails (g);

        paintRule (g, { card.getX() + Space::s12, card.getBottom() - footHeight, card.getWidth() - 2 * Space::s12, 1 });
        const auto keys = juce::String::fromUTF8 ("\xe2\x86\x91 \xe2\x86\x93 browse    Space play    Enter keep    Esc close");
        const auto foot = card.withTop (card.getBottom() - footHeight).withTrimmedRight (Space::s12).withLeft (footWordsRight + Space::s16);
        if (textWidth (keys, noteSize) <= foot.getWidth())
            words (g, keys, foot, noteSize, IlanaTheme::Ui::text3, false, juce::Justification::centredRight);
    }

    void lookAndFeelChanged() override
    {
        search.setColour (juce::TextEditor::highlightColourId, IlanaTheme::accent().withAlpha (0.35f));
        repaint();
    }

    // The card: the whole panel over the page; as a drop-down it leaves room for its shadow.
    juce::Rectangle<int> cardBounds() const { return docked ? getLocalBounds() : getLocalBounds().reduced (FloatShadow::reach); }

    void resized() override
    {
        // The picture's columns; a drop-down is narrower and gives them a little less. (off-grid: the picture's own numbers)
        const auto card = cardBounds();
        const auto wide = card.getWidth() >= 1000;
        const auto listLeft = card.getX() + (wide ? 200 : 178);
        const auto detailsWidth = wide ? 258 : 238;
        detailsArea = card.withLeft (card.getRight() - detailsWidth);
        const auto listRight = detailsArea.getX() - Space::s8;

        auto keys = juce::Rectangle<int> (card.getRight() - Space::s8 - 24, card.getY() + 5, 24, 24);
        closeDockButton.setBounds (keys);
        dockButton.setBounds (keys.translated (-24, 0));
        starButton.setBounds (card.getRight() - Space::s8 - 24, card.getY() + PresetDetails::nameTop, 24, 24);

        searchBox = { listLeft, card.getY() + 6, juce::roundToInt ((float) (listRight - listLeft) * 0.745f), 24 };
        search.setBounds (searchBox.withTrimmedLeft (28).withTrimmedRight (Space::s4));
        layoutMenus();

        sidebar.setBounds (card.getX() + Space::s6, card.getY() + 36, listLeft - card.getX() - 24, card.getHeight() - 36 - footHeight - Space::s8);

        auto area = juce::Rectangle<int> (listLeft, card.getY() + 38, listRight - listLeft, card.getHeight() - 38 - footHeight - Space::s4);
        layoutChips (area);
        area.setLeft (listLeft - Space::s6);
        // (Whole rows only, so the last one is never cut in half.)
        list.setBounds (area.withHeight (juce::jmax (1, area.getHeight() / rowHeight) * rowHeight));

        layoutAudition();
        layoutFooter();
    }

    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress::escapeKey)
        {
            close();
            return true;
        }

        if (key == juce::KeyPress::upKey || key == juce::KeyPress::downKey)
        {
            stepSelection (key == juce::KeyPress::downKey ? 1 : -1);
            return true;
        }

        if (key == juce::KeyPress::spaceKey)
        {
            startAudition();
            return true;
        }

        return false;
    }

    // Audition: C3 (60) through the loaded preset, by the processor's
    // preview-note path (the keyboard's: a lock-free hand-over to the audio
    // thread). Public for the UI test.
    void startAudition()
    {
        if (auditioning)
            processorRef.triggerPreviewNote (auditionNote, false);

        processorRef.triggerPreviewNote (auditionNote, true, 0.7f);
        auditioning = true;
        auditionStarted = juce::Time::getMillisecondCounter();
        const auto generation = ++auditionGeneration;
        playButton.setToggleState (true, juce::dontSendNotification); // (lit while the note sounds; the look-and-feel fades it)

        juce::Timer::callAfterDelay (auditionMs, [safeThis = juce::Component::SafePointer<PresetPanel> (this), generation]
        {
            if (safeThis != nullptr && safeThis->auditionGeneration == generation && ! safeThis->playButton.isDown())
                safeThis->stopAudition();
        });
        repaint (playButton.getBounds());
    }

    void stopAudition()
    {
        ++auditionGeneration; // Cancels pending auto-play even before its note has started.
        if (! auditioning)
            return;

        auditioning = false;
        playButton.setToggleState (false, juce::dontSendNotification);
        processorRef.triggerPreviewNote (auditionNote, false);
        repaint (playButton.getBounds());
    }

    bool isAuditioning() const { return auditioning; }
    bool isPlayLit() const { return playButton.getToggleState(); } // (PLAY lights while the note sounds; the UI test reads it)
    juce::Rectangle<int> getPlayBounds() const { return playButton.isVisible() ? playButton.getBounds() : juce::Rectangle<int>(); }
    juce::Rectangle<int> getDockBounds() const { return dockButton.getBounds(); }
    juce::Rectangle<int> getFooterButtonBounds() const { return surpriseButton.getBounds(); }
    juce::Rectangle<int> getBankMenuBounds() const { return bankButton.getBounds(); }
    juce::String getBankChoice() const { return bankButton.getChoice(); }

    // Loads the next (1) or previous (-1) preset of the list shown, leaving
    // the browser open. Also what the arrow keys do wherever focus is.
    void stepSelection (int delta)
    {
        if (filtered.isEmpty())
            return;

        const auto current = list.getSelectedRow();
        const auto next = current < 0 ? (delta > 0 ? 0 : filtered.size() - 1)
                                      : juce::jlimit (0, filtered.size() - 1, current + delta);
        list.selectRow (next);
    }

    // The preset before (-1) or after (1) `current` in the list the browser
    // shows (its category, search, tags and sort), wrapping at the ends: the
    // header arrows step through it, as Vital's and Serum 2's do. A preset
    // that isn't listed steps to the first or last; -1 when the list is empty.
    int presetBeside (int current, int delta)
    {
        if (names.isEmpty())
            refresh(); // never opened yet: list it as it would show

        if (filtered.isEmpty())
            return -1;

        const auto row = filtered.indexOf (current);

        if (row < 0)
            return delta > 0 ? filtered.getFirst() : filtered.getLast();

        return filtered[(row + delta + filtered.size()) % filtered.size()];
    }

    // Clicks anywhere in the window outside the browser close it.
    void mouseDown (const juce::MouseEvent& event) override
    {
        auto* clicked = event.originalComponent;

        if (clicked == this || isParentOf (clicked))
            return;

        if (anchor != nullptr && (clicked == anchor.getComponent() || anchor->isParentOf (clicked)))
            return;

        close();
    }

private:
    // What the OS calls the place deleted files go to.
    static juce::String binName()
    {
       #if JUCE_MAC
        return "Trash";
       #else
        return "recycle bin";
       #endif
    }

    static constexpr int rowHeight = 25, footHeight = 28;

    void layoutFooter()
    {
        const auto card = cardBounds();
        const auto foot = card.withTop (card.getBottom() - footHeight);
        surpriseButton.setBounds (foot.getX() + Space::s12, foot.getY() + 2, surpriseButton.preferredWidth(), 24); // off-grid
        auto x = searchBox.getX();
        for (auto* button : { &saveAsButton, &importButton, &folderButton, &deleteButton })
        {
            button->setBounds (x, foot.getY() + 2, button->preferredWidth(), 24); // off-grid
            if (button != &deleteButton || button->isVisible())
                x = button->getRight() + 20; // off-grid
        }
        footWordsRight = x - 20; // off-grid
    }

    // SORT and BANK stand after the search and move with their words.
    void layoutMenus()
    {
        auto x = searchBox.getRight() + Space::s24;
        for (auto* menu : { &sortButton, &bankButton })
        {
            menu->setBounds (x, searchBox.getY(), menu->preferredWidth(), searchBox.getHeight());
            x = menu->getRight() + Space::s16;
        }
    }

    // The preset the right side shows: the selected one, or the one playing.
    int shownInDetails() const
    {
        return juce::isPositiveAndBelow (selectedPreset, names.size()) ? selectedPreset : names.indexOf (processorRef.getCurrentPresetName());
    }

    void paintDetails (juce::Graphics& g)
    {
        const auto index = shownInDetails();
        if (! juce::isPositiveAndBelow (index, names.size()))
        {
            g.setColour (IlanaTheme::Ui::text3);
            g.setFont (IlanaTheme::font (WindowParts::textSize));
            IlanaTheme::drawFitted (g, "Pick a preset to see who made it, what it runs through and what its macros do.",
                                    detailsArea.reduced (Space::s16).withTrimmedTop (PresetDetails::nameTop).withHeight (80), juce::Justification::centredTop, 3); // off-grid
            return;
        }

        PresetDetails::Facts facts;
        const auto& info = infoFor (index);
        facts.name = shownNames[index];
        facts.loaded = names[index] == processorRef.getCurrentPresetName();
        // (A preset named for its own category, like Init, doesn't say it twice.)
        facts.category = categories[index] == "User" ? juce::String ("Mine") : categories[index].equalsIgnoreCase (shownNames[index]) ? juce::String() : categories[index];
        facts.colour = categories[index] == "User" ? IlanaTheme::Ui::text : categoryColour (categories[index]);
        facts.author = info.author;
        facts.comment = info.comment;
        facts.bank = banks[index];
        facts.alsoIn = alsoIn[(size_t) index].joinIntoString (", ");
        facts.tags = tagLists[(size_t) index];
        facts.macros = macroListFor (index, facts.loaded);
        PresetDetails::paint (g, processorRef, facts, detailsArea, playButton.getY() - Space::s8);
    }

    // PLAY C3 and Auto-play sit at the foot of the details (S15-1).
    void layoutAudition()
    {
        playButton.setVisible (true);
        autoPlayButton.setVisible (true);
        auto foot = juce::Rectangle<int> (detailsArea.getX() + PresetDetails::inset, detailsArea.getBottom() - footHeight - 50, // off-grid
                                          detailsArea.getWidth() - PresetDetails::inset - PresetDetails::right, 30); // off-grid
        autoPlayButton.setBounds (foot.removeFromRight (autoPlayButton.preferredWidth()));
        playButton.setBounds (foot.withWidth (juce::jmin (122, foot.getWidth() - Space::s12))); // off-grid
    }

    static constexpr int auditionNote = 60, auditionMs = 1000;
    bool auditioning = false;
    juce::uint32 auditionStarted = 0;
    int auditionGeneration = 0;
    unsigned loadGeneration = 0;
    WindowParts::ActionButton playButton { "Play C3", true };
    WindowParts::WordSwitch autoPlayButton { "Auto-play" };

    bool docked = false;
    WindowParts::GlyphButton dockButton { WindowParts::GlyphButton::Glyph::window, "DOCK" };
    WindowParts::GlyphButton closeDockButton { WindowParts::GlyphButton::Glyph::cross, juce::String (juce::CharPointer_UTF8 ("\xc3\x97")) };
    WindowParts::GlyphButton starButton { WindowParts::GlyphButton::Glyph::star, "Favourite" };

    static constexpr const char* favouritesKey = "*fav";
    static constexpr const char* recentKey = "*recent";
    static constexpr const char* userKey = "*user";

    // The tags of the presets shown, most used first, as words above the list: a click filters by one (the grey
    // key with a cross; another click lets go). They keep to one line; "+ N" opens the rest, "Fewer" folds them
    // again. The entries also hold the DX7 pack and its banks, which the BANK menu shows.
    class ChipRow : public juce::Component
    {
    public:
        enum Kind { source, bank, tag };

        struct Entry
        {
            juce::String key, label;
            bool selected = false;
            Kind kind = tag;
        };

        std::vector<Entry> entries;
        bool expanded = false;
        std::function<void (const juce::String&)> onClick;
        static constexpr const char* moreKey = "*more";

        bool hasTags() const
        {
            return std::any_of (entries.begin(), entries.end(), [] (const auto& entry) { return entry.kind == tag; });
        }

        int getPreferredHeight (int width) const
        {
            auto bottom = 0;
            for (const auto& box : layout (width))
                bottom = juce::jmax (bottom, box.bounds.getBottom());
            return bottom;
        }

        // Where a tag is drawn (empty when it isn't), for the UI test.
        juce::Rectangle<int> getChipBounds (const juce::String& key) const
        {
            for (const auto& box : layout (getWidth()))
                if (box.key == key)
                    return box.bounds;
            return {};
        }

        void paint (juce::Graphics& g) override
        {
            const auto boxes = layout (getWidth());
            for (size_t i = 0; i < boxes.size(); ++i)
            {
                const auto& box = boxes[i];
                const auto over = (int) i == hovered;
                if (box.selected || over)
                {
                    g.setColour (IlanaTheme::Ui::hover.withAlpha (box.selected ? 0.85f : 0.4f));
                    g.fillRoundedRectangle (box.bounds.toFloat(), 6.0f);
                }
                WindowParts::words (g, box.label, box.bounds.withTrimmedLeft (pad), textSize,
                                    box.selected || over ? IlanaTheme::Ui::text : box.key == moreKey ? IlanaTheme::Ui::text3 : IlanaTheme::Ui::text2, box.selected);
                if (box.selected)
                {
                    const auto c = juce::Point<float> ((float) box.bounds.getRight() - 10.5f, (float) box.bounds.getCentreY());
                    g.setColour (IlanaTheme::Ui::text2);
                    g.drawLine ({ c.translated (-3.0f, -3.0f), c.translated (3.0f, 3.0f) }, 1.4f);
                    g.drawLine ({ c.translated (-3.0f, 3.0f), c.translated (3.0f, -3.0f) }, 1.4f);
                }
            }
        }

        void mouseMove (const juce::MouseEvent& event) override { setHovered (chipAt (event.getPosition())); }
        void mouseExit (const juce::MouseEvent&) override { setHovered (-1); }

        void mouseDown (const juce::MouseEvent& event) override
        {
            const auto boxes = layout (getWidth());
            if (const auto chip = chipAt (event.getPosition()); chip >= 0 && onClick != nullptr)
                onClick (boxes[(size_t) chip].key);
        }

    private:
        static constexpr int height = 20, gap = 3, pad = 7; // off-grid
        static constexpr float textSize = 14.2f;

        struct Box
        {
            juce::Rectangle<int> bounds;
            juce::String key, label;
            bool selected = false;
        };

        // (The first word starts on the list's edge: its box may stand out to the left of it.)
        std::vector<Box> layout (int width) const
        {
            std::vector<Box> boxes;
            const auto widthOf = [width] (const juce::String& text, bool selected)
            {
                return juce::jmin (width, WindowParts::textWidth (text, textSize, selected) + (selected ? 2 * pad + 14 : 2 * pad)); // off-grid
            };
            auto left = (int) std::count_if (entries.begin(), entries.end(), [] (const auto& entry) { return entry.kind == tag; });
            auto x = 0, y = 0;
            const auto place = [&] (const juce::String& key, const juce::String& label, bool selected)
            {
                const auto w = widthOf (label, selected);
                if (x > 0 && x + w > width)
                {
                    x = 0;
                    y += height + gap;
                }
                boxes.push_back ({ { x, y, w, height }, key, label, selected });
                x += w + gap;
            };

            for (const auto& entry : entries)
            {
                if (entry.kind != tag)
                    continue;
                const auto more = "+ " + juce::String (left);
                if (! expanded && ! entry.selected && x + widthOf (entry.label, false) + (left > 1 ? gap + widthOf (more, false) : 0) > width)
                {
                    place (moreKey, more, false);
                    return boxes;
                }
                place (entry.key, entry.label, entry.selected);
                --left;
            }
            if (expanded && ! boxes.empty())
                place (moreKey, "Fewer", false);
            return boxes;
        }

        int chipAt (juce::Point<int> position) const
        {
            const auto boxes = layout (getWidth());
            for (size_t i = 0; i < boxes.size(); ++i)
                if (boxes[i].bounds.contains (position))
                    return (int) i;
            return -1;
        }

        void setHovered (int chip)
        {
            if (chip != hovered)
            {
                hovered = chip;
                repaint();
            }
        }

        int hovered = -1;
    };

    static juce::Colour categoryColour (const juce::String& category)
    {
        if (category == "Bass") return juce::Colour (0xffff5a4a);
        if (category == "Lead") return juce::Colour (0xff5b8cff);
        if (category == "Brass") return juce::Colour (0xffe0a040);
        if (category == "Wind") return juce::Colour (0xff58b8d0);
        if (category == "Pluck") return juce::Colour (0xfff2c83d);
        if (category == "Pad") return juce::Colour (0xffb46bff);
        if (category == "Keys") return juce::Colour (0xff8fcf4f);
        if (category == "Chords") return juce::Colour (0xff3ecf9a);
        if (category == "Arp") return juce::Colour (0xffff5fa2);
        if (category == "Drone") return juce::Colour (0xff5fe0b8);
        if (category == "Drums") return juce::Colour (0xffb8bec8);
        if (category == "FX") return juce::Colour (0xffd99058);
        if (category == "Generative") return juce::Colour (0xff45a8e8);
        return IlanaTheme::Ui::text3;
    }

    static bool isFavouriteName (juce::PropertiesFile* settingsFile, const juce::String& name)
    {
        return settingsFile != nullptr && settingsFile->getValue ("fav_" + name, "0") == "1";
    }

    static void drawStar (juce::Graphics& g, juce::Point<float> centre, juce::Colour colour, bool filled)
    {
        g.setColour (colour);
        g.fillPath (IlanaIcons::make (filled ? IlanaIcons::Icon::Star : IlanaIcons::Icon::StarOutline, juce::Rectangle<float> (13.0f, 13.0f).withCentre (centre)));
    }

    void rebuildSidebar()
    {
        static const juce::StringArray order { "Bass", "Lead", "Brass", "Wind", "Pluck", "Pad", "Keys", "Chords", "Arp",
                                               "Drone", "Drums", "FX", "FX Input", "Generative", "Other" };
        juce::StringArray present;

        // "User" has its own entry; the Init patch lives under All.
        for (const auto& category : categories)
            if (category.isNotEmpty() && category != "User" && category != "Init" && ! present.contains (category))
                present.add (category);

        juce::StringArray shownCategories;

        for (const auto& category : order)
            if (present.contains (category))
                shownCategories.add (category);

        present.sort (true);

        for (const auto& category : present)
            if (! shownCategories.contains (category))
                shownCategories.add (category);

        auto favourites = 0, users = 0;

        for (int i = 0; i < names.size(); ++i)
        {
            favourites += isFavouriteName (settings, names[i]) ? 1 : 0;
            users += isUserPreset (i) ? 1 : 0;
        }

        std::vector<WindowParts::CategoryList::Entry> entries;
        entries.push_back ({ "", "All", names.size() - repeatCount(), {}, false });
        entries.push_back ({ favouritesKey, "Favourites", favourites, WindowParts::favourite, false, true });
        entries.push_back ({ userKey, "Mine", users, IlanaTheme::Ui::text, false });
        {
            // The last presets loaded from this browser (review 11, S11-8).
            auto recent = 0;
            const auto list = recentNames();
            for (int i = 0; i < names.size(); ++i)
                recent += list.contains (names[i]) ? 1 : 0;
            entries.push_back ({ recentKey, "Recent", recent, IlanaTheme::Ui::text3, false });
        }

        auto first = true;

        for (const auto& category : shownCategories)
        {
            entries.push_back ({ category, category, countOf (category),
                                 categoryColour (category), first });
            first = false;
        }

        if (! filterKey.isEmpty() && filterKey != favouritesKey && filterKey != userKey && filterKey != recentKey && ! shownCategories.contains (filterKey))
            filterKey = {};

        sidebar.entries = std::move (entries);
        sidebar.selected = filterKey;
        sidebar.repaint();
    }

    int countOf (const juce::String& category) const
    {
        auto count = 0;

        for (int i = 0; i < categories.size(); ++i)
            count += categories[i] == category && repeats[i] < 0 ? 1 : 0;

        return count;
    }

    // The voices a cartridge repeats, left out of the counts.
    int repeatCount() const
    {
        auto count = 0;

        for (auto original : repeats)
            count += original >= 0 ? 1 : 0;

        return count;
    }

    // A repeated voice is listed only under its own bank's chip, or when
    // its first copy is filtered away.
    bool isHiddenRepeat (int i) const
    {
        return bankFilter.isEmpty() && repeatsACandidate (i);
    }

    // A voice whose first copy is among the candidates: the DX7 chip never
    // counts it, with or without a bank picked (review 8, S8-27 / V8-25: the
    // chip read 270 in one view and 288 in the other).
    bool repeatsACandidate (int i) const
    {
        const auto original = repeats[i];
        return original >= 0 && (size_t) original < candidateMask.size() && candidateMask[(size_t) original];
    }

    // The preset's macro names. The loaded one reads them from the patch
    // (so an automatic mapping shows too); the others from the factory
    // table. Cached until the list is rebuilt.
    juce::StringArray macroListFor (int presetIndex, bool loaded)
    {
        if (loaded)
        {
            juce::StringArray live;

            for (int macro = 0; macro < Mod::numMacros; ++macro)
                live.add (processorRef.apvts.state.getProperty ("macroName" + juce::String (macro + 1)).toString());

            return live;
        }

        if (isUserPreset (presetIndex))
            return {};

        if (const auto found = macroTextCache.find (presetIndex); found != macroTextCache.end())
            return found->second;

        const auto names4 = processorRef.getFactoryMacroNames (presetIndex);
        macroTextCache[presetIndex] = names4;
        return names4;
    }

    const IlanaSynthAudioProcessor::PresetInfo& infoFor (int presetIndex)
    {
        if (const auto found = infoCache.find (presetIndex); found != infoCache.end())
            return found->second;

        return infoCache[presetIndex] = processorRef.getPresetInfo (presetIndex);
    }

    int getNumRows() override { return filtered.size(); }

    // A row's columns, on the picture's edges: the star, the name (and a DX7 voice's bank, or "mine"), the tags, then
    // the category with its dot. (off-grid: the picture's own numbers)
    static constexpr int nameLeft = 32, categoryWidth = 74;
    static constexpr float nameSize = 17.0f, tagSize = 13.7f;

    // A DX7 voice's bank beside its name: only while the name is shared by
    // voices of several banks, and no bank is picked. Your own say so.
    juce::String noteFor (int presetIndex) const
    {
        if (banks[presetIndex].isNotEmpty() && bankFilter.isEmpty() && sharedNames.contains (shownNames[presetIndex].toLowerCase()))
            return banks[presetIndex];
        return isUserPreset (presetIndex) && filterKey != userKey && categories[presetIndex] != "User" ? juce::String ("mine") : juce::String();
    }

    struct RowLayout { int nameRight = 0, noteRight = 0, tagsLeft = 0, tagsRight = 0; };

    RowLayout rowLayout (int presetIndex, int width) const
    {
        RowLayout layout;
        layout.tagsRight = width - categoryWidth - Space::s8;
        const auto note = noteFor (presetIndex);
        const auto noteWidth = note.isEmpty() ? 0 : WindowParts::textWidth (note, tagSize) + Space::s8;
        layout.nameRight = juce::jmin (nameLeft + WindowParts::textWidth (shownNames[presetIndex], nameSize, true), layout.tagsRight - noteWidth);
        layout.noteRight = layout.nameRight + noteWidth;
        // Names share one column so the tags line up (long names push them).
        layout.tagsLeft = juce::jmax (layout.noteRight + Space::s12, juce::roundToInt ((float) width * 0.375f));
        return layout;
    }

    // Where a row's tags go: as many as fit before the category.
    std::vector<std::pair<juce::Rectangle<float>, juce::String>> rowTagBoxes (int presetIndex, int width, int height) const
    {
        std::vector<std::pair<juce::Rectangle<float>, juce::String>> boxes;
        if (! juce::isPositiveAndBelow (presetIndex, names.size()))
            return boxes;

        const auto layout = rowLayout (presetIndex, width);
        auto x = layout.tagsLeft;
        // (The tags being filtered by come first: they are why the row is here.)
        auto ordered = selectedTags;
        ordered.addArray (tagLists[(size_t) presetIndex]);
        ordered.removeDuplicates (true);
        for (const auto& tag : ordered)
        {
            const auto w = WindowParts::textWidth (tag, tagSize);
            if (x + w > layout.tagsRight)
                break;
            boxes.push_back ({ juce::Rectangle<int> (x, 0, w, height).toFloat(), tag });
            x += w + 7;
        }
        return boxes;
    }

    void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected) override
    {
        if (! juce::isPositiveAndBelow (row, filtered.size()))
            return;

        using WindowParts::words;
        const auto presetIndex = filtered[row];
        const auto name = names[presetIndex];
        const auto isCurrent = name == processorRef.getCurrentPresetName();
        const auto lit = selected || isCurrent;

        if (lit || row == hoveredRow)
        {
            g.setColour (IlanaTheme::Ui::hover.withAlpha (lit ? 0.85f : 0.4f));
            g.fillRoundedRectangle (juce::Rectangle<int> (width, height).toFloat().reduced (0.0f, 0.7f), 7.0f);
        }

        // The star: yours always, an empty one where a click would add it.
        if (isFavouriteName (settings, name))
            drawStar (g, { 14.5f, (float) height * 0.5f }, WindowParts::favourite, true);
        else if (lit || row == hoveredRow)
            drawStar (g, { 14.5f, (float) height * 0.5f }, row == hoveredRow && hoveredX < 30 ? IlanaTheme::Ui::text : IlanaTheme::Ui::text3, false);
        else
            drawStar (g, { 14.5f, (float) height * 0.5f }, juce::Colours::white.withAlpha (0.12f), false);

        const auto layout = rowLayout (presetIndex, width);
        words (g, shownNames[presetIndex], { nameLeft, 0, layout.nameRight - nameLeft, height }, nameSize, IlanaTheme::Ui::text, lit);
        if (const auto note = noteFor (presetIndex); note.isNotEmpty())
            words (g, note, { layout.nameRight + Space::s8, 1, layout.noteRight - layout.nameRight - Space::s8, height }, tagSize, IlanaTheme::Ui::text3);

        const auto overTag = row == hoveredRow ? tagAt (row, hoveredX) : juce::String();
        for (const auto& [box, tag] : rowTagBoxes (presetIndex, width, height))
        {
            if (tag == overTag)
            {
                g.setColour (IlanaTheme::Ui::text.withAlpha (0.12f));
                g.fillRoundedRectangle (box.withSizeKeepingCentre (box.getWidth() + 8.0f, 18.0f), 5.0f);
            }
            words (g, tag, box.toNearestInt(), tagSize, tag == overTag ? IlanaTheme::Ui::text : lit ? IlanaTheme::Ui::text2 : IlanaTheme::Ui::text3);
        }

        const auto own = categories[presetIndex] == "User";
        auto category = juce::Rectangle<int> (width - categoryWidth, 0, categoryWidth, height);
        g.setColour (own ? IlanaTheme::Ui::text : categoryColour (categories[presetIndex]));
        g.fillEllipse (category.removeFromLeft (13).toFloat().withTrimmedRight (6.0f).withSizeKeepingCentre (6.4f, 6.4f));
        words (g, own ? juce::String ("Mine") : categories[presetIndex], category, 14.2f, IlanaTheme::Ui::text2);
    }

    // Hovering a row names its macros (and its author's comment).
    juce::String getTooltipForRow (int row) override
    {
        if (! juce::isPositiveAndBelow (row, filtered.size()))
            return {};

        const auto presetIndex = filtered[row];
        auto macros = macroListFor (presetIndex, names[presetIndex] == processorRef.getCurrentPresetName());
        macros.removeEmptyStrings();
        juce::String text = shownNames[presetIndex];

        if (! macros.isEmpty())
            text << "\nMacros: " << macros.joinIntoString (juce::String (juce::CharPointer_UTF8 (" \xc2\xb7 ")));

        if (banks[presetIndex].isNotEmpty())
            text << "\nDX7 bank " << banks[presetIndex];

        if (! alsoIn[(size_t) presetIndex].isEmpty())
            text << "\nAlso in " << alsoIn[(size_t) presetIndex].joinIntoString (", ");

        const auto& info = infoFor (presetIndex);

        if (info.comment.isNotEmpty())
            text << "\n" << info.comment;
        else if (info.author.isNotEmpty() && isUserPreset (presetIndex))
            text << "\nby " << info.author;

        return text;
    }

    void selectedRowsChanged (int lastRowSelected) override
    {
        if (suppressLoad || ! juce::isPositiveAndBelow (lastRowSelected, filtered.size()))
            return;

        // A click on a row's star or on one of its tag chips doesn't load:
        // the selection goes back to the preset that is loaded.
        if (juce::ModifierKeys::currentModifiers.isLeftButtonDown())
        {
            const auto mouse = list.getMouseXYRelative();

            if (mouse.x < 30 || tagAt (lastRowSelected, mouse.x).isNotEmpty())
            {
                juce::Component::SafePointer<PresetPanel> safeThis (this);
                juce::MessageManager::callAsync ([safeThis]
                {
                    if (safeThis != nullptr)
                        safeThis->showCurrentPreset();
                });
                return;
            }
        }

        loadedBySelection = true;
        loadRow (lastRowSelected, false, true);
    }

    juce::String tagAt (int row, int x) const
    {
        if (! juce::isPositiveAndBelow (row, filtered.size()))
            return {};

        const auto presetIndex = filtered[row];
        for (const auto& [box, tag] : rowTagBoxes (presetIndex, list.getVisibleRowWidth(), list.getRowHeight()))
            if (box.getX() <= (float) x && (float) x < box.getRight())
                return tag;

        return {};
    }

    void listBoxItemClicked (int row, const juce::MouseEvent& event) override
    {
        const auto justLoaded = std::exchange (loadedBySelection, false);

        if (! juce::isPositiveAndBelow (row, filtered.size()))
            return;

        const auto presetIndex = filtered[row];

        if (event.mods.isPopupMenu())
        {
            showRowMenu (presetIndex);
            return;
        }

        // The star toggles the favourite.
        if (event.x < 30)
        {
            toggleFavourite (presetIndex);
            return;
        }

        // A tag chip on the row filters by that tag.
        if (const auto tag = tagAt (row, event.x); tag.isNotEmpty())
        {
            chipClicked ("tag:" + tag);
            return;
        }

        if (! justLoaded)
            loadRow (row, false);
    }

    void listBoxItemDoubleClicked (int row, const juce::MouseEvent& event) override
    {
        // Docked, a double-click only loads: the panel is there to stay.
        if (event.x >= 30 && tagAt (row, event.x).isEmpty())
            loadRow (row, ! docked);
    }

    void returnKeyPressed (int lastRowSelected) override { loadRow (lastRowSelected, true); }

    // Up/down in the search box move through the list.
    bool keyPressed (const juce::KeyPress& key, juce::Component* origin) override
    {
        if (origin == &search && (key == juce::KeyPress::upKey || key == juce::KeyPress::downKey))
        {
            stepSelection (key == juce::KeyPress::downKey ? 1 : -1);
            return true;
        }

        if (key.getModifiers().isCommandDown() && ! key.getModifiers().isShiftDown() && key.getKeyCode() == 'L')
        {
            const auto row = list.getSelectedRow();

            if (juce::isPositiveAndBelow (row, filtered.size()))
                toggleFavourite (filtered[row]);

            return true;
        }

        if (key == juce::KeyPress::spaceKey && (origin == &list || (origin == &search && search.isEmpty())))
        {
            startAudition();
            return true;
        }

        if (key == juce::KeyPress::escapeKey)
        {
            close();
            return true;
        }

        return false;
    }

    void loadRow (int row, bool closeAfter, bool preview = false)
    {
        if (! juce::isPositiveAndBelow (row, filtered.size()))
        {
            if (closeAfter)
                close();

            return;
        }

        // The list was scanned when the panel opened: if a file came or went
        // since (a second instance saving), the row may name another preset
        // now. Rescan and let the player click again, rather than load that.
        if (processorRef.getAllPresetNames() != names)
        {
            refresh();
            return;
        }

        stopAudition();
        selectedPreset = filtered[row];
        updateDeleteButton();
        noteRecent (names[selectedPreset]);

        if (onLoad != nullptr)
        {
            const auto request = ++loadGeneration;
            const auto autoPlay = preview && autoPlayButton.getToggleState();
            onLoad (selectedPreset, [safeThis = juce::Component::SafePointer<PresetPanel> (this),
                                     name = names[selectedPreset], closeAfter, autoPlay, request, generation = auditionGeneration] (bool loaded)
            {
                if (safeThis == nullptr || safeThis->loadGeneration != request)
                    return;
                if (! loaded)
                    safeThis->selectLoadedPreset();
                else if (closeAfter)
                    safeThis->close();
                else if (autoPlay && safeThis->auditionGeneration == generation)
                    safeThis->scheduleAutoPlay (name);
            });
        }

        list.repaint();
        repaint (detailsArea);
    }

    // The presets loaded from the browser, newest first (kept in the settings).
    juce::StringArray recentNames() const
    {
        return settings != nullptr ? juce::StringArray::fromLines (settings->getValue ("presetRecent")) : juce::StringArray();
    }

    void noteRecent (const juce::String& name)
    {
        if (settings == nullptr || name.isEmpty())
            return;

        auto list = recentNames();
        list.removeString (name);
        list.insert (0, name);
        while (list.size() > 24)
            list.remove (list.size() - 1);
        settings->setValue ("presetRecent", list.joinIntoString ("\n"));
        settings->saveIfNeeded();
    }

    void loadRandom()
    {
        if (filtered.isEmpty())
            return;

        auto row = juce::Random::getSystemRandom().nextInt (filtered.size());

        if (filtered.size() > 1 && row == list.getSelectedRow())
            row = (row + 1 + juce::Random::getSystemRandom().nextInt (filtered.size() - 1)) % filtered.size();

        const juce::ScopedValueSetter<bool> quiet (suppressLoad, true);
        list.selectRow (row);
        loadRow (row, false, true);
    }

    void scheduleAutoPlay (const juce::String& name)
    {
        if (! autoPlayButton.getToggleState())
            return;
        const auto generation = auditionGeneration;
        juce::Timer::callAfterDelay (80, [safeThis = juce::Component::SafePointer<PresetPanel> (this), name, generation]
        {
            if (safeThis != nullptr && safeThis->auditionGeneration == generation && safeThis->isOpen()
                && safeThis->autoPlayButton.getToggleState() && safeThis->processorRef.getCurrentPresetName() == name)
                safeThis->startAudition();
        });
    }

    // Selects and scrolls to the loaded preset, without reloading it.
    void showCurrentPreset()
    {
        const auto current = names.indexOf (processorRef.getCurrentPresetName());
        const auto row = filtered.indexOf (current);
        const juce::ScopedValueSetter<bool> quiet (suppressLoad, true);

        if (row >= 0)
        {
            list.selectRow (row);
            list.scrollToEnsureRowIsOnscreen (row);
        }
        else
        {
            list.deselectAllRows();
        }

        selectedPreset = current;
        updateDeleteButton();
        shownCurrentName = processorRef.getCurrentPresetName();
        repaint (detailsArea);
    }

    void toggleFavourite (int presetIndex)
    {
        if (settings == nullptr || ! juce::isPositiveAndBelow (presetIndex, names.size()))
            return;

        const auto name = names[presetIndex];
        settings->setValue ("fav_" + name, isFavouriteName (settings, name) ? "0" : "1");
        settings->saveIfNeeded();

        if (onFavouriteChanged != nullptr)
            onFavouriteChanged();

        updateDeleteButton(); // (and the details' star)
        rebuildSidebar();

        if (filterKey == favouritesKey)
            rebuild();
        else
            list.repaint();
    }

    void showRowMenu (int presetIndex)
    {
        if (! juce::isPositiveAndBelow (presetIndex, names.size()))
            return;

        const auto name = names[presetIndex];
        const auto isUser = isUserPreset (presetIndex);
        const auto favourite = isFavouriteName (settings, name);

        juce::PopupMenu menu;
        MenuLook::addTitle (menu, name, categoryColour (categories[presetIndex]));
        menu.addItem (1, "Load");
        menu.addItem (2, favourite ? "Remove from favourites" : "Add to favourites");

        if (isUser)
        {
            menu.addItem (4, juce::String (juce::CharPointer_UTF8 ("Rename or edit info\xe2\x80\xa6")), onEditInfo != nullptr);
            menu.addItem (3, "Delete");
        }

        juce::Component::SafePointer<PresetPanel> safeThis (this);

        MenuLook::show (menu, IlanaTheme::menuOptions (&list),
                            [safeThis, presetIndex] (int result)
                            {
                                if (safeThis == nullptr || result == 0)
                                    return;

                                if (result == 1)
                                {
                                    const auto row = safeThis->filtered.indexOf (presetIndex);
                                    safeThis->loadRow (row, true);
                                }
                                else if (result == 2)
                                {
                                    safeThis->toggleFavourite (presetIndex);
                                }
                                else if (result == 3)
                                {
                                    safeThis->deletePresetByIndex (presetIndex);
                                }
                                else if (result == 4 && safeThis->onEditInfo != nullptr)
                                {
                                    safeThis->onEditInfo (presetIndex);
                                }
                            });
    }

    void deletePresetByIndex (int presetIndex)
    {
        if (! juce::isPositiveAndBelow (presetIndex, names.size()) || ! isUserPreset (presetIndex))
            return;

        const auto name = names[presetIndex];
        // The file is found again by name: the folder may have changed since
        // the list was read (another window saved, a file was copied in), and
        // an index into a fresh scan could name the neighbour.
        const auto files = processorRef.getUserPresetFiles();
        auto file = juce::isPositiveAndBelow (presetIndex - factoryCount, files.size()) ? files[presetIndex - factoryCount] : juce::File();
        if (file.getFileNameWithoutExtension() != name)
        {
            file = juce::File();
            for (const auto& candidate : files)
                if (candidate.getFileNameWithoutExtension() == name)
                {
                    file = candidate;
                    break;
                }
        }

        if (! file.existsAsFile())
        {
            refresh();
            return;
        }

        juce::Component::SafePointer<PresetPanel> safeThis (this);

        juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::WarningIcon,
                                            "Delete preset",
                                            "Move '" + name + "' to the " + binName() + "?",
                                            "DELETE", "CANCEL", this,
                                            juce::ModalCallbackFunction::create ([safeThis, file] (int result)
                                            {
                                                if (result == 1 && safeThis != nullptr)
                                                {
                                                    // No bin (or it refused): ask before deleting for good; the
                                                    // first question promised the bin.
                                                    if (! file.moveToTrash())
                                                    {
                                                        juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::WarningIcon, "Delete preset",
                                                                                            "The " + binName() + " can't take '" + file.getFileNameWithoutExtension() + "'. Delete it for good?",
                                                                                            "DELETE", "CANCEL", safeThis.getComponent(),
                                                                                            juce::ModalCallbackFunction::create ([safeThis, file] (int again)
                                                                                            {
                                                                                                if (again == 1)
                                                                                                    file.deleteFile();
                                                                                                if (safeThis != nullptr)
                                                                                                {
                                                                                                    safeThis->selectedPreset = -1;
                                                                                                    safeThis->refresh();
                                                                                                }
                                                                                            }));
                                                        return;
                                                    }

                                                    safeThis->selectedPreset = -1;
                                                    safeThis->refresh();
                                                }
                                            }));
    }

    // The category filter (the sidebar), before search, chips and tags.
    bool passesCategory (int i) const
    {
        if (filterKey == favouritesKey)
            return isFavouriteName (settings, names[i]);

        if (filterKey == userKey)
            return isUserPreset (i);

        if (filterKey == recentKey)
            return recentNames().contains (names[i]);

        if (filterKey.isNotEmpty())
            return categories[i] == filterKey;

        return true;
    }

    static juce::StringArray tagsOf (const juce::String& text)
    {
        auto tagList = juce::StringArray::fromTokens (text, ",", "");
        tagList.trim();
        tagList.removeEmptyStrings();
        tagList.removeDuplicates (true);
        return tagList;
    }

    bool matchesSearch (int i, const juce::StringArray& words) const
    {
        // Every word must match the name (as saved or shown), category,
        // tags or bank.
        const auto haystack = (names[i] + " " + shownNames[i] + " " + categories[i] + " " + tags[i] + " " + banks[i]
                               + (banks[i].isNotEmpty() ? " dx7" : ""))
                                  .toLowerCase();

        for (const auto& word : words)
            if (! haystack.contains (word))
                return false;

        return true;
    }

    // The chips for what the sidebar and search leave: DX7 (when any DX7
    // voice is among them) and its banks, then the tags by how many of the
    // presets carry them.
    void rebuildChips (const juce::Array<int>& candidates)
    {
        std::vector<ChipRow::Entry> entries;
        auto dx7Count = 0;
        juce::StringArray seenBanks;

        for (auto i : candidates)
            if (banks[i].isNotEmpty())
            {
                dx7Count += repeatsACandidate (i) ? 0 : 1;

                if (! seenBanks.contains (banks[i]))
                    seenBanks.add (banks[i]);
            }

        if (dx7Count == 0)
            dx7Only = false;

        if (! seenBanks.contains (bankFilter))
            bankFilter = {};

        if (dx7Count > 0)
        {
            entries.push_back ({ "pack:dx7", "DX7  " + juce::String (dx7Count), dx7Only, ChipRow::source });

            if (dx7Only)
                for (const auto& bank : seenBanks)
                    entries.push_back ({ "bank:" + bank, bank, bank == bankFilter, ChipRow::bank });
        }

        std::map<juce::String, int> counts;
        std::map<juce::String, juce::String> spelling;

        for (auto i : candidates)
            if (! dx7Only || banks[i].isNotEmpty())
                for (const auto& tag : tagLists[(size_t) i])
                {
                    const auto key = tag.toLowerCase();

                    if (key == "dx7") // the DX7 chip already
                        continue;

                    ++counts[key];

                    if (spelling.find (key) == spelling.end())
                        spelling[key] = tag;
                }

        for (int i = selectedTags.size(); --i >= 0;)
            if (counts.find (selectedTags[i].toLowerCase()) == counts.end())
                selectedTags.remove (i);

        std::vector<std::pair<juce::String, int>> ranked;

        for (const auto& [key, count] : counts)
            ranked.push_back ({ spelling[key], count });

        // A tag on most of the list ("Warm", "Sustained") filters little, so
        // those go after the ones that narrow it down.
        auto shownCount = 0;

        for (auto i : candidates)
            shownCount += ! dx7Only || banks[i].isNotEmpty() ? 1 : 0;

        const auto broad = [shownCount] (int count) { return count * 4 > shownCount; };

        std::stable_sort (ranked.begin(), ranked.end(), [this, &broad] (const auto& a, const auto& b)
        {
            const auto selectedA = selectedTags.contains (a.first, true), selectedB = selectedTags.contains (b.first, true);

            if (selectedA != selectedB)
                return selectedA;

            if (broad (a.second) != broad (b.second))
                return ! broad (a.second);

            if (a.second != b.second)
                return a.second > b.second;

            return a.first.compareNatural (b.first, false) < 0;
        });

        for (const auto& [tag, count] : ranked)
            entries.push_back ({ "tag:" + tag, tag, selectedTags.contains (tag, true), ChipRow::tag });

        const auto oldHeight = chips.isVisible() ? chips.getHeight() : -1;
        chips.entries = std::move (entries);
        chips.setVisible (chips.hasTags());
        updateBankButton();
        chips.repaint();

        if (oldHeight != (chips.isVisible() ? chips.getPreferredHeight (chips.getWidth()) : -1))
            resized();
    }

    void chipClicked (const juce::String& key)
    {
        if (key == ChipRow::moreKey)
        {
            chips.expanded = ! chips.expanded;
            resized();
            chips.repaint();
            return;
        }

        if (key == "pack:dx7")
        {
            dx7Only = ! dx7Only;
            bankFilter = {};
        }
        else if (key.startsWith ("bank:"))
        {
            const auto bank = key.fromFirstOccurrenceOf ("bank:", false, false);
            bankFilter = bankFilter == bank ? juce::String() : bank;
        }
        else if (key.startsWith ("tag:"))
        {
            const auto tag = key.fromFirstOccurrenceOf ("tag:", false, false);

            if (selectedTags.contains (tag, true))
                selectedTags.removeString (tag, true);
            else
                selectedTags.add (tag);
        }

        rebuild();
    }

    // BANK: every preset, the DX7 voices, or one cartridge's.
    void showBankMenu()
    {
        juce::StringArray listed;
        for (const auto& bank : banks)
            if (bank.isNotEmpty())
                listed.addIfNotAlreadyThere (bank);
        listed.sortNatural();

        juce::PopupMenu menu;
        MenuLook::addTitle (menu, "Bank", IlanaTheme::Ui::text);
        menu.addItem (1, "All presets", true, ! dx7Only);
        menu.addItem (2, "DX7 voices", ! listed.isEmpty(), dx7Only && bankFilter.isEmpty());
        if (! listed.isEmpty())
            menu.addSeparator();
        for (int i = 0; i < listed.size(); ++i)
            menu.addItem (3 + i, listed[i], true, dx7Only && bankFilter == listed[i]);

        MenuLook::show (menu, IlanaTheme::menuOptions (&bankButton),
                        [safeThis = juce::Component::SafePointer<PresetPanel> (this), listed] (int result)
                        {
                            if (safeThis == nullptr || result <= 0)
                                return;
                            safeThis->dx7Only = result > 1;
                            safeThis->bankFilter = result > 2 ? listed[result - 3] : juce::String();
                            safeThis->rebuild();
                        });
    }

    void updateBankButton()
    {
        bankButton.setChoice (! dx7Only ? juce::String ("All") : bankFilter.isEmpty() ? juce::String ("DX7") : bankFilter);
        layoutMenus();
    }

    // The chips above the list, wrapping onto more lines when they need to.
    void layoutChips (juce::Rectangle<int>& area)
    {
        if (! chips.isVisible())
            return;

        const auto height = chips.getPreferredHeight (area.getWidth());
        chips.setBounds (area.removeFromTop (height));
        area.removeFromTop (Space::s6);
        chips.setBounds (chips.getBounds().translated (0, 1));
    }

    void sortFiltered()
    {
        static const juce::StringArray categoryOrder { "Init", "Bass", "Lead", "Brass", "Wind", "Pluck", "Pad", "Keys", "Chords", "Arp",
                                                       "Drone", "Drums", "FX", "FX Input", "Generative", "Other", "User" };
        const auto rank = [] (const juce::String& category)
        {
            const auto index = categoryOrder.indexOf (category);
            return index >= 0 ? index : categoryOrder.size();
        };

        std::vector<int> order (filtered.begin(), filtered.end());
        const auto recentList = sortMode == sortRecentFirst ? recentNames() : juce::StringArray();

        std::stable_sort (order.begin(), order.end(), [&] (int a, int b)
        {
            if (sortMode == sortByCategory && categories[a] != categories[b])
            {
                const auto rankA = rank (categories[a]), rankB = rank (categories[b]);
                return rankA != rankB ? rankA < rankB : categories[a].compareNatural (categories[b], false) < 0;
            }

            if (sortMode == sortRecentFirst)
            {
                const auto rankA = recentList.indexOf (names[a]), rankB = recentList.indexOf (names[b]);

                if (rankA != rankB)
                    return rankA >= 0 && (rankB < 0 || rankA < rankB);
            }

            if (sortMode == sortFavouritesFirst)
            {
                const auto favA = isFavouriteName (settings, names[a]), favB = isFavouriteName (settings, names[b]);

                if (favA != favB)
                    return favA;
            }

            // By the name shown; same names (a DX7 voice in two banks) by bank.
            const auto byName = shownNames[a].compareNatural (shownNames[b], false);
            return byName != 0 ? byName < 0 : banks[a].compareNatural (banks[b], false) < 0;
        });

        filtered.clearQuick();

        for (auto index : order)
            filtered.add (index);
    }

    void updateSortButton()
    {
        static const char* labels[] { "Name", "Category", "Favourites", "Recent" };
        sortButton.setChoice (labels[sortMode]);
        layoutMenus();
    }

    void showSortMenu()
    {
        juce::PopupMenu menu;
        MenuLook::addTitle (menu, "Sort", IlanaTheme::Ui::text);
        menu.addItem (1, "Name (A-Z)", true, sortMode == sortByName);
        menu.addItem (2, "Category, then name", true, sortMode == sortByCategory);
        menu.addItem (3, "Favourites first", true, sortMode == sortFavouritesFirst);
        menu.addItem (4, "Recently loaded first", true, sortMode == sortRecentFirst);

        MenuLook::show (menu, IlanaTheme::menuOptions (&sortButton),
                            [safeThis = juce::Component::SafePointer<PresetPanel> (this)] (int result)
                            {
                                if (safeThis != nullptr && result > 0)
                                    safeThis->setSortMode (result - 1);
                            });
    }

    void rebuild()
    {
        filtered.clear();

        const auto query = search.getText().trim().toLowerCase();
        const auto words = juce::StringArray::fromTokens (query, " ", "");
        juce::Array<int> candidates;

        candidateMask.assign ((size_t) names.size(), false);

        for (int i = 0; i < names.size(); ++i)
            if (passesCategory (i) && matchesSearch (i, words))
            {
                candidates.add (i);
                candidateMask[(size_t) i] = true;
            }

        rebuildChips (candidates);

        for (auto i : candidates)
        {
            if (dx7Only && banks[i].isEmpty())
                continue;

            if (isHiddenRepeat (i))
                continue;

            if (bankFilter.isNotEmpty() && banks[i] != bankFilter)
                continue;

            auto hasTags = true;

            for (const auto& tag : selectedTags)
                hasTags = hasTags && tagLists[(size_t) i].contains (tag, true);

            if (hasTags)
                filtered.add (i);
        }

        sortFiltered();

        // Names listed more than once (different DX7 voices with one name,
        // "Oboe" in ROM2A and ROM4A): their rows show the bank brighter, so
        // they read apart (review 8, V8-25).
        {
            std::map<juce::String, int> seen;
            for (auto i : filtered)
                ++seen[shownNames[i].toLowerCase()];
            sharedNames.clear();
            for (const auto& [name, count] : seen)
                if (count > 1)
                    sharedNames.add (name);
        }

        {
            const juce::ScopedValueSetter<bool> quiet (suppressLoad, true);
            list.updateContent();
            list.deselectAllRows();

            const auto row = filtered.indexOf (selectedPreset >= 0 ? selectedPreset
                                                                   : names.indexOf (processorRef.getCurrentPresetName()));
            if (row >= 0)
            {
                list.selectRow (row);
                list.scrollToEnsureRowIsOnscreen (row);
            }
            else
                list.scrollToEnsureRowIsOnscreen (0); // a new filter starts at the top
        }

        list.repaint();
        updateDeleteButton();
        repaint();
    }

    void timerCallback() override
    {
        const auto target = closing ? 0.0f : 1.0f;

        if (std::abs (appear - target) > 0.005f)
        {
            appear = IlanaAnim::approach (appear, target, 0.2f, frameTicks());
            const auto eased = IlanaAnim::easeOutCubic (appear);

            setAlpha (eased);
            setTransform (juce::AffineTransform::translation (0.0f, std::round ((1.0f - eased) * -10.0f)));
            scrim.setLevel (eased);
        }
        else if (appear != target)
        {
            appear = target;
            setAlpha (appear);
            setTransform ({});
            scrim.setLevel (appear);

            if (closing)
            {
                closing = false;
                setVisible (false);
                scrim.setVisible (false);
                stopTimer();

                if (onClosed != nullptr)
                    onClosed();

                return;
            }
        }

        const auto relative = list.getMouseXYRelative();
        const auto hovered = list.isMouseOver (true)
                                 ? list.getRowContainingPosition (relative.x, relative.y)
                                 : -1;

        if (hovered != hoveredRow || (hovered >= 0 && ((relative.x < 30) != (hoveredX < 30) || tagAt (hovered, relative.x) != tagAt (hovered, hoveredX))))
        {
            hoveredRow = hovered;
            hoveredX = relative.x;
            list.repaint();
        }

        // The header's next/previous buttons can change the preset meanwhile.
        if (processorRef.getCurrentPresetName() != shownCurrentName)
        {
            shownCurrentName = processorRef.getCurrentPresetName();
            list.repaint();
            repaint (detailsArea);
        }

        if (! closing && appear >= 0.999f && getTimerInterval() != 50)
            startTimerHz (20);
    }

    void watchClicks()
    {
        if (auto* top = getTopLevelComponent(); top != nullptr && top != this && watched == nullptr)
        {
            watched = top;
            top->addMouseListener (this, true);
        }
    }

    void stopWatchingClicks()
    {
        if (watched != nullptr)
            watched->removeMouseListener (this);

        watched = nullptr;
    }

    // DELETE works on your own presets; the tooltip says why it is off.
    void updateDeleteButton()
    {
        const auto canDelete = juce::isPositiveAndBelow (selectedPreset, names.size()) && isUserPreset (selectedPreset);
        deleteButton.setEnabled (canDelete);
        deleteButton.setVisible (canDelete); // (only your own presets have it)
        layoutFooter();
        starButton.setToggleState (juce::isPositiveAndBelow (shownInDetails(), names.size()) && isFavouriteName (settings, names[shownInDetails()]), juce::dontSendNotification);
        deleteButton.setTooltip (canDelete ? "Move '" + names[selectedPreset] + "' to the " + binName()
                                           : juce::String ("Delete\nDelete is for your own presets; factory presets can't be deleted. Select one of your own (User) to delete it."));
        repaint (detailsArea);
    }

    void deleteSelected()
    {
        if (juce::isPositiveAndBelow (selectedPreset, names.size()) && isUserPreset (selectedPreset))
            deletePresetByIndex (selectedPreset);
    }

    IlanaSynthAudioProcessor& processorRef;
    juce::PropertiesFile* settings = nullptr;
    bool isUserPreset (int index) const { return index >= factoryCount; }

    juce::StringArray names, shownNames, categories, tags, banks;
    std::vector<juce::StringArray> tagLists, alsoIn;
    juce::Array<int> repeats;
    std::vector<bool> candidateMask;
    juce::StringArray sharedNames;
    const int factoryCount = processorRef.getFactoryPresetNames().size();
    std::map<int, juce::StringArray> macroTextCache;
    std::map<int, IlanaSynthAudioProcessor::PresetInfo> infoCache;
    juce::Array<int> filtered;
    juce::TextEditor search;
    WindowParts::CategoryList sidebar;
    juce::ListBox list { "presets", this };
    juce::Rectangle<int> searchBox, detailsArea;
    int footWordsRight = 0;
    WindowParts::TextAction surpriseButton { "Random" }, saveAsButton { "Save as..." }, importButton { "Import .syx..." }, folderButton { "Open folder" }, deleteButton { "Delete..." };
    WindowParts::QuietMenu sortButton { "Sort" }, bankButton { "Bank" };
    ChipRow chips;
    int sortMode = sortByName;
    bool dx7Only = false;
    juce::String bankFilter;
    juce::StringArray selectedTags;
    int hoveredX = -1;
    juce::Component::SafePointer<juce::Component> anchor;
    juce::Component::SafePointer<juce::Component> watched;
    juce::String filterKey;
    juce::String shownCurrentName;
    int selectedPreset = -1;
    int hoveredRow = -1;
    float appear = 0.0f;
    bool closing = false;

    struct Scrim : juce::Component
    {
        std::function<void()> onClick;
        float level = 0.0f;

        void setLevel (float newLevel)
        {
            if (std::abs (newLevel - level) > 0.001f)
            {
                level = newLevel;
                repaint();
            }
        }

        void paint (juce::Graphics& g) override { g.fillAll (juce::Colours::black.withAlpha (0.6f * level)); }
        void mouseDown (const juce::MouseEvent&) override { if (onClick != nullptr) onClick(); }
    };

    Scrim scrim;
    juce::Rectangle<int> scrimArea;
    bool suppressLoad = false;
    bool loadedBySelection = false;
};
