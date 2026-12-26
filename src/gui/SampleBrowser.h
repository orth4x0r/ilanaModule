#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <vector>

#include "../PluginProcessor.h"
#include "ConfirmOverlay.h"
#include "../dsp/OscillatorIds.h"
#include "IlanaLookAndFeel.h"
#include "SampleBrowserModel.h"
#include "WindowParts.h"

// Roadmap step 42: the sample browser. A modal overlay (shown like the zone
// map and the wavetable editor) for one oscillator. The left column holds the
// places: Favourites, Recent, the Music, Documents and Desktop folders and any
// folder added with ADD FOLDER. The main list is the folder shown (subfolders
// first, then the audio files) or the favourites or recent files; the search
// box narrows it, the star on a row toggles its favourite, a click previews
// the file (level matched, see IlanaSynthAudioProcessor::startSamplePreview)
// and a double click or Return loads it into the oscillator and adds it to
// RECENT. Favourites, recent files and added folders are kept in the editor's
// settings as portable paths (SampleBrowserModel).
//
// Wiring: construct with the processor, the oscillator's index, its colour, the
// editor's settings file (may be null) and a function that loads a file into the
// oscillator and returns whether it worked; size it like the zone map, add it as
// a child, set onClose to remove it (called asynchronously from CLOSE, Escape
// and after a load) and give it keyboard focus.
class SampleBrowser : public juce::Component,
                      public juce::ListBoxModel,
                      public juce::KeyListener,
                      private juce::Timer
{
public:
    using LoadFunction = std::function<bool (const juce::File&)>;

    SampleBrowser (IlanaSynthAudioProcessor& p, int oscIndex, juce::Colour colourIn, juce::PropertiesFile* settingsIn,
                   LoadFunction loadIn)
        : processorRef (p),
          osc (juce::jlimit (0, OscillatorIds::count - 1, oscIndex)),
          colour (colourIn),
          settings (settingsIn),
          loadFile (std::move (loadIn))
    {
        if (settings != nullptr)
        {
            favourites = SampleBrowserModel::parseList (settings->getValue ("sampleFavourites"));
            recent = SampleBrowserModel::parseList (settings->getValue ("sampleRecent"));
            addedFolders = SampleBrowserModel::parseList (settings->getValue ("sampleFolders"));
            previewOn = settings->getBoolValue ("sampleBrowserPreview", true);
            const juce::File last (settings->getValue ("sampleBrowserFolder"));
            if (last.isDirectory())
                folder = last;
        }

        if (! folder.isDirectory())
            folder = juce::File::getSpecialLocation (juce::File::userMusicDirectory);
        if (! folder.isDirectory())
            folder = juce::File::getSpecialLocation (juce::File::userHomeDirectory);

        if (SampleBrowserModel::dropMissing (recent))
            saveList ("sampleRecent", recent);

        WindowParts::styleSearch (search, "Search this list", colour);
        search.onTextChange = [this] { refresh(); };
        search.onEscapeKey = [this] { escape(); };
        search.addKeyListener (this);
        addAndMakeVisible (search);

        list.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
        list.setColour (juce::ListBox::outlineColourId, juce::Colours::transparentBlack);
        list.setOutlineThickness (0);
        list.setRowHeight (rowHeight);
        list.setModel (this);
        list.addKeyListener (this);
        list.addMouseListener (this, true);
        addAndMakeVisible (list);
        places.marks = false;
        places.onSelect = [this] (const juce::String& key) { showPlace (key.getIntValue()); };
        places.onMenu = [this] (const juce::String& key) { removePlaceMenu (key.getIntValue()); };
        addAndMakeVisible (places);

        for (auto* button : std::initializer_list<juce::Component*> { &closeButton, &upButton, &addFolderButton, &previewButton, &loadButton })
            addAndMakeVisible (*button);
        previewButton.onColour = colour;

        closeButton.onClick = [this] { close(); };
        upButton.onClick = [this] { goUp(); };
        addFolderButton.onClick = [this] { chooseFolder(); };
        loadButton.onClick = [this] { activate (list.getSelectedRow()); };
        previewButton.setToggleState (previewOn, juce::dontSendNotification);
        previewButton.onClick = [this]
        {
            previewOn = previewButton.getToggleState();
            if (settings != nullptr)
            {
                settings->setValue ("sampleBrowserPreview", previewOn);
                settings->saveIfNeeded();
            }
            if (previewOn)
                previewSelected();
            else
                stopPreview();
        };

        closeButton.setTooltip ("Close (Esc)");
        upButton.setTooltip ("Go to the folder that holds this one (Backspace)");
        addFolderButton.setTooltip ("Add a folder to the places on the left");
        previewButton.setTooltip ("Hear on click\nSelecting a sample plays it, matched to the same level as every other preview.");
        loadButton.setTooltip ("Load the selected sample into this oscillator (double click or Return)");

        setWantsKeyboardFocus (true);
        rebuildPlaces();
        showFolder (folder);
    }

    ~SampleBrowser() override
    {
        stopTimer();
        processorRef.stopSamplePreview();
    }

    std::function<void()> onClose;

    // ---------------------------------------------------------------- for the tests

    enum class View { folder, favourites, recent };

    View getView() const { return view; }
    void setSearchText (const juce::String& text) { search.setText (text, true); }
    int getNumShown() const { return (int) rows.size(); }

    // ---------------------------------------------------------------- paint

    void paint (juce::Graphics& g) override
    {
        using namespace WindowParts;
        paintCard (g, getLocalBounds().toFloat(), false);
        const juce::Rectangle<int> title (Space::s12, 0, 180, 36);
        words (g, "SAMPLES", title, titleSize, colour, true);
        words (g, "for OSC " + juce::String (osc + 1), title.withTrimmedLeft (textWidth ("SAMPLES", titleSize, true) + Space::s8), 14.2f, IlanaTheme::Ui::text3);
        paintSearch (g, searchBox.toFloat());

        paintWell (g, listWell.toFloat());

        // Where we are: the path as links to each folder, or the list's name.
        if (view != View::folder)
            words (g, view == View::favourites ? "Favourites" : "Recent", crumbArea, textSize, IlanaTheme::Ui::text);
        else
        {
            g.setFont (IlanaTheme::font (textSize));
            for (size_t i = 0; i < crumbs.size(); ++i)
            {
                g.setColour (i + 1 == crumbs.size() || hoveredCrumb == (int) i ? IlanaTheme::Ui::text : IlanaTheme::Ui::text2);
                g.drawText (crumbs[i].text, crumbs[i].bounds, juce::Justification::centredLeft);
            }
        }

        paintRule (g, { Space::s12, getHeight() - footHeight, getWidth() - 2 * Space::s12, 1 });
        words (g, levelNote.isNotEmpty() ? levelNote : juce::String ("Double click or Enter loads a sample"), noteArea, noteSize, IlanaTheme::Ui::text3, false, juce::Justification::centredRight);

        if (! rows.empty())
            return;
        const auto wanted = search.getText().trim();
        words (g, wanted.isNotEmpty() ? "Nothing here matches \"" + wanted + "\"."
                  : view == View::favourites ? juce::String ("No favourites yet. Click the star on a sample to add it.")
                  : view == View::recent ? juce::String ("No recent samples yet. Samples you load from here appear in this list.")
                                         : juce::String ("This folder holds no folders or audio files."),
               listWell.withHeight (80), textSize, IlanaTheme::Ui::text3, false, juce::Justification::centred);
    }

    void resized() override
    {
        // (The wavetable browser's columns. off-grid: the picture's own numbers)
        const auto side = 196, right = getWidth() - Space::s12;
        closeButton.setBounds (getWidth() - 32, 5, 24, 24);
        const auto hearWidth = previewButton.preferredWidth();
        previewButton.setBounds (closeButton.getX() - Space::s12 - hearWidth, 6, hearWidth, 22);
        searchBox = { side + 4, 6, juce::jmin (420, previewButton.getX() - side - Space::s16), 24 };
        search.setBounds (searchBox.withTrimmedLeft (28).withTrimmedRight (Space::s4));

        const auto foot = getHeight() - footHeight;
        places.setBounds (Space::s6, 34, 178, foot - 34 - Space::s8);

        upButton.setBounds (right - upButton.preferredWidth(), 36, upButton.preferredWidth(), 24);
        crumbArea = { side + 4, 36, upButton.getX() - side - Space::s16, 24 };
        listWell = { side, 64, right - side, foot - 64 - Space::s8 };
        list.setBounds (listWell.reduced (Space::s4));

        addFolderButton.setBounds (Space::s12, foot + 1, addFolderButton.preferredWidth(), footHeight - 1);
        loadButton.setBounds (right - 76, foot + 6, 76, footHeight - 12);
        noteArea = juce::Rectangle<int> (side, foot + 1, loadButton.getX() - Space::s16 - side, footHeight - 1);
        layoutCrumbs();
    }

    // ---------------------------------------------------------------- keys and mouse

    bool keyPressed (const juce::KeyPress& key) override
    {
        return handleKey (key);
    }

    bool keyPressed (const juce::KeyPress& key, juce::Component*) override
    {
        return handleKey (key);
    }

    void mouseMove (const juce::MouseEvent& event) override
    {
        if (event.eventComponent == this)
        {
            auto crumb = -1;
            for (size_t i = 0; view == View::folder && i < crumbs.size(); ++i)
                if (crumbs[i].bounds.contains (event.getPosition()))
                    crumb = (int) i;
            if (crumb != hoveredCrumb)
            {
                hoveredCrumb = crumb;
                setMouseCursor (crumb >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
                repaint (crumbArea);
            }
            return;
        }

        const auto position = event.getEventRelativeTo (&list).getPosition();
        const auto row = list.getRowContainingPosition (position.x, position.y);
        const auto starNow = position.x < 30;
        const auto starWas = hoveredX < 30;
        if (row != hoveredRow || starNow != starWas)
        {
            hoveredRow = row;
            hoveredX = position.x;
            list.repaint();
        }
    }

    void mouseExit (const juce::MouseEvent& event) override
    {
        if (event.eventComponent == this)
        {
            hoveredCrumb = -1;
            repaint (crumbArea);
        }
        else if (hoveredRow != -1)
        {
            hoveredRow = -1;
            list.repaint();
        }
    }

    void mouseUp (const juce::MouseEvent& event) override
    {
        if (event.eventComponent != this || view != View::folder)
            return;

        for (const auto& crumb : crumbs)
            if (crumb.bounds.contains (event.getPosition()))
            {
                showFolder (crumb.file);
                return;
            }
    }

    // ---------------------------------------------------------------- list model

    int getNumRows() override { return (int) rows.size(); }

    void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected) override
    {
        if (! juce::isPositiveAndBelow (row, (int) rows.size()))
            return;

        const auto& entry = rows[(size_t) row];
        const auto over = row == hoveredRow;

        if (selected || over)
        {
            g.setColour (IlanaTheme::Ui::hover.withAlpha (selected ? 0.85f : 0.4f));
            g.fillRoundedRectangle (juce::Rectangle<int> (width, height).reduced (0, 1).toFloat(), 6.5f);
        }

        const auto mark = juce::Rectangle<float> (13.0f, 13.0f).withCentre ({ 16.0f, (float) height * 0.5f });
        if (entry.isFolder)
            drawFolder (g, mark.getCentre(), 6.0f, IlanaTheme::Ui::text2); // (where a file has its star)
        else
        {
            const auto starred = favourites.contains (SampleBrowserModel::toPortablePath (entry.file));
            g.setColour (starred ? WindowParts::favourite : IlanaTheme::Ui::text3.withAlpha (over && hoveredX < 30 ? 1.0f : over ? 0.8f : 0.45f));
            g.fillPath (IlanaIcons::make (starred ? IlanaIcons::Icon::Star : IlanaIcons::Icon::StarOutline, mark));
        }

        auto line = juce::Rectangle<int> (width, height).withTrimmedLeft (32).withTrimmedRight (Space::s12);
        if (! entry.isFolder)
        {
            WindowParts::words (g, entry.file.getFileExtension().removeCharacters (".").toUpperCase(), line.removeFromRight (44),
                                WindowParts::noteSize, IlanaTheme::Ui::text3, false, juce::Justification::centredRight);
            // Favourites and recent files say which folder they are in.
            if (view != View::folder)
                WindowParts::words (g, entry.file.getParentDirectory().getFileName(), line.removeFromRight (juce::jmin (line.getWidth() / 3, 220)),
                                    WindowParts::noteSize, IlanaTheme::Ui::text3);
        }
        WindowParts::words (g, entry.isFolder ? entry.file.getFileName() : entry.file.getFileNameWithoutExtension(), line, 15.3f,
                            entry.missing ? IlanaTheme::Ui::text3 : selected ? IlanaTheme::Ui::text : IlanaTheme::Ui::text2, selected);
    }

    void listBoxItemClicked (int row, const juce::MouseEvent& event) override
    {
        if (! juce::isPositiveAndBelow (row, (int) rows.size()))
            return;

        if (event.x < 30 && ! rows[(size_t) row].isFolder)
        {
            stopTimer();
            toggleFavourite (row);
        }
    }

    void listBoxItemDoubleClicked (int row, const juce::MouseEvent& event) override
    {
        if (event.x >= 30)
            activate (row);
    }

    void returnKeyPressed (int row) override { activate (row); }
    void deleteKeyPressed (int) override {}
    void selectedRowsChanged (int) override { schedulePreview(); }

    juce::String getTooltipForRow (int row) override
    {
        return juce::isPositiveAndBelow (row, (int) rows.size()) ? rows[(size_t) row].file.getFullPathName() : juce::String();
    }

private:
    static constexpr int rowHeight = 26, footHeight = 36; // off-grid

    struct Place
    {
        View kind = View::folder;
        juce::String label;
        juce::File folder;
        bool removable = false;
        juce::String stored; // an added folder's entry in the list
    };

    struct Crumb
    {
        juce::String text;
        juce::File file;
        juce::Rectangle<int> bounds;
    };

    struct Row
    {
        juce::File file;
        bool isFolder = false;
        bool missing = false;
    };

    static void drawFolder (juce::Graphics& g, juce::Point<float> centre, float radius, juce::Colour colour)
    {
        const auto body = juce::Rectangle<float> (radius * 2.0f, radius * 1.5f).withCentre (centre.translated (0.0f, radius * 0.1f));
        g.setColour (colour.withAlpha (0.85f));
        g.fillRoundedRectangle (body.withTrimmedTop (radius * 0.3f), 1.5f);
        g.fillRoundedRectangle (body.withWidth (radius * 0.9f).withHeight (radius * 0.6f), 1.0f);
    }

    bool isCurrentPlace (const Place& place) const
    {
        if (place.kind != View::folder)
            return place.kind == view;

        return view == View::folder && place.folder == folder;
    }

    void rebuildPlaces()
    {
        placeList.clear();
        placeList.push_back ({ View::favourites, "Favourites", {}, false, {} });
        placeList.push_back ({ View::recent, "Recent", {}, false, {} });

        const std::pair<const char*, juce::File::SpecialLocationType> systemFolders[] {
            { "Music", juce::File::userMusicDirectory },
            { "Documents", juce::File::userDocumentsDirectory },
            { "Desktop", juce::File::userDesktopDirectory } };

        for (const auto& [label, type] : systemFolders)
        {
            const auto directory = juce::File::getSpecialLocation (type);
            if (directory.isDirectory())
                placeList.push_back ({ View::folder, label, directory, false, {} });
        }

        for (const auto& stored : addedFolders)
        {
            const auto directory = SampleBrowserModel::fromPortablePath (stored);
            if (directory.isDirectory())
                placeList.push_back ({ View::folder, directory.getFileName(), directory, true, stored });
        }

        places.entries.clear();
        for (size_t i = 0; i < placeList.size(); ++i)
        {
            const auto& place = placeList[i];
            places.entries.push_back ({ juce::String (i), place.label, -1, {}, i == 2, false,
                                        place.folder.getFullPathName() + (place.removable ? "\nRight-click to remove this folder from the places" : "") });
        }
        markPlace();
    }

    void markPlace()
    {
        places.selected = "-";
        for (size_t i = 0; i < placeList.size(); ++i)
            if (isCurrentPlace (placeList[i]))
                places.selected = juce::String (i);
        places.repaint();
    }

    void showPlace (int index)
    {
        if (! juce::isPositiveAndBelow (index, (int) placeList.size()))
            return;

        const auto place = placeList[(size_t) index];

        if (place.kind == View::folder)
        {
            showFolder (place.folder);
            return;
        }

        view = place.kind;
        search.setText ({}, false);
        refresh();
    }

    void removePlaceMenu (int index)
    {
        if (! juce::isPositiveAndBelow (index, (int) placeList.size()) || ! placeList[(size_t) index].removable)
            return;

        juce::PopupMenu menu;
        menu.addItem (1, "Remove this folder from the places");
        const auto stored = placeList[(size_t) index].stored;
        MenuLook::show (menu, IlanaTheme::menuOptions (&places),
                            [safe = juce::Component::SafePointer<SampleBrowser> (this), stored] (int result)
                            {
                                if (safe == nullptr || result != 1)
                                    return;

                                safe->addedFolders.removeString (stored);
                                safe->saveList ("sampleFolders", safe->addedFolders);
                                safe->rebuildPlaces();
                            });
    }

    void chooseFolder()
    {
        folderChooser = std::make_unique<juce::FileChooser> ("Add a folder of samples", folder);
        folderChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                                    [safe = juce::Component::SafePointer<SampleBrowser> (this)] (const juce::FileChooser& chooser)
                                    {
                                        if (safe == nullptr || ! chooser.getResult().isDirectory())
                                            return;

                                        safe->addFolder (chooser.getResult());
                                    });
    }

    void addFolder (const juce::File& directory)
    {
        const auto stored = SampleBrowserModel::toPortablePath (directory);

        if (! addedFolders.contains (stored))
        {
            addedFolders.add (stored);
            saveList ("sampleFolders", addedFolders);
        }

        rebuildPlaces();
        showFolder (directory);
    }

    void showFolder (const juce::File& target)
    {
        if (! target.isDirectory())
            return;

        folder = target;
        view = View::folder;
        search.setText ({}, false);

        if (settings != nullptr)
        {
            settings->setValue ("sampleBrowserFolder", folder.getFullPathName());
            settings->saveIfNeeded();
        }

        refresh();
    }

    void goUp()
    {
        if (view != View::folder)
            return;

        const auto parent = folder.getParentDirectory();
        if (parent != folder)
            showFolder (parent);
    }

    void refresh()
    {
        stopTimer();
        stopPreview();
        rows.clear();

        if (view == View::folder)
        {
            for (const auto& entry : SampleBrowserModel::listFolder (folder, search.getText()))
                rows.push_back ({ entry.file, entry.isFolder, false });
        }
        else
        {
            if (view == View::recent && SampleBrowserModel::dropMissing (recent))
                saveList ("sampleRecent", recent);

            const auto words = juce::StringArray::fromTokens (search.getText().trim().toLowerCase(), " ", "");

            for (const auto& stored : view == View::favourites ? favourites : recent)
            {
                const auto file = SampleBrowserModel::fromPortablePath (stored);
                const auto name = file.getFileName().toLowerCase();
                auto matches = true;

                for (const auto& word : words)
                    matches = matches && name.contains (word);

                if (matches)
                    rows.push_back ({ file, false, ! file.exists() });
            }

            if (view == View::favourites)
                std::sort (rows.begin(), rows.end(), [] (const Row& a, const Row& b)
                           { return a.file.getFileName().compareNatural (b.file.getFileName()) < 0; });
        }

        list.updateContent();
        list.deselectAllRows();
        list.scrollToEnsureRowIsOnscreen (0);
        list.repaint();
        upButton.setEnabled (view == View::folder && folder.getParentDirectory() != folder);
        loadButton.setEnabled (false);
        setLevelNote ({});
        layoutCrumbs();
        markPlace();
        repaint();
    }

    // The path as clickable pieces; the front ones are dropped (and shown as
    // dots) when it is too long for the bar.
    void layoutCrumbs()
    {
        crumbs.clear();

        if (view != View::folder)
            return;

        const juce::Font font (IlanaTheme::font (WindowParts::textSize));
        const auto separator = juce::String (juce::CharPointer_UTF8 (" \xe2\x80\xba "));
        std::vector<Crumb> chain;

        for (auto file = folder;; file = file.getParentDirectory())
        {
            auto name = file.getFileName();
            if (name.isEmpty())
                name = file.getFullPathName();
            chain.insert (chain.begin(), { name, file, {} });

            if (file.getParentDirectory() == file)
                break;
        }

        const auto widthOf = [&font] (const juce::String& text) { return juce::GlyphArrangement::getStringWidthInt (font, text); };
        auto first = 0;
        const auto total = [&]
        {
            auto width = first > 0 ? widthOf ("..." + separator) : 0;
            for (size_t i = (size_t) first; i < chain.size(); ++i)
                width += widthOf (chain[i].text) + (i + 1 < chain.size() ? widthOf (separator) : 0);
            return width;
        };

        while (first < (int) chain.size() - 1 && total() > crumbArea.getWidth())
            ++first;

        auto x = crumbArea.getX();
        if (first > 0)
        {
            const auto dots = "..." + separator;
            crumbs.push_back ({ dots, chain[(size_t) first - 1].file, { x, crumbArea.getY(), widthOf (dots), crumbArea.getHeight() } });
            x += widthOf (dots);
        }

        for (size_t i = (size_t) first; i < chain.size(); ++i)
        {
            const auto text = chain[i].text + (i + 1 < chain.size() ? separator : juce::String());
            crumbs.push_back ({ text, chain[i].file, { x, crumbArea.getY(), widthOf (text), crumbArea.getHeight() } });
            x += widthOf (text);
        }

        repaint (crumbArea);
    }

    // ---------------------------------------------------------------- favourites, recent, load

    void saveList (const char* key, const juce::StringArray& values)
    {
        if (settings == nullptr)
            return;

        settings->setValue (key, SampleBrowserModel::serialiseList (values));
        settings->saveIfNeeded();
    }

    void toggleFavourite (int row)
    {
        if (! juce::isPositiveAndBelow (row, (int) rows.size()) || rows[(size_t) row].isFolder)
            return;

        SampleBrowserModel::toggleEntry (favourites, SampleBrowserModel::toPortablePath (rows[(size_t) row].file));
        saveList ("sampleFavourites", favourites);

        // A file un-starred in the favourites list leaves it.
        if (view == View::favourites)
        {
            const auto selected = list.getSelectedRow();
            const auto file = rows[(size_t) row].file;
            if (! favourites.contains (SampleBrowserModel::toPortablePath (file)))
            {
                rows.erase (rows.begin() + row);
                list.updateContent();
                list.selectRow (selected == row ? -1 : (selected > row ? selected - 1 : selected));
            }
        }

        list.repaint();
    }

    void activate (int row)
    {
        if (! juce::isPositiveAndBelow (row, (int) rows.size()))
            return;

        const auto entry = rows[(size_t) row];

        if (entry.isFolder)
        {
            showFolder (entry.file);
            return;
        }

        stopTimer();
        stopPreview();

        if (! entry.file.existsAsFile() || loadFile == nullptr || ! loadFile (entry.file))
        {
            const auto why = processorRef.getLastSampleError();
            ConfirmOverlay::tell (this, "Load sample", why.isNotEmpty() ? why : "Could not load \"" + entry.file.getFileName() + "\".");
            return;
        }

        SampleBrowserModel::addRecent (recent, SampleBrowserModel::toPortablePath (entry.file));
        saveList ("sampleRecent", recent);
        close();
    }

    // ---------------------------------------------------------------- preview

    void schedulePreview()
    {
        const auto row = list.getSelectedRow();
        const auto selected = juce::isPositiveAndBelow (row, (int) rows.size()) && ! rows[(size_t) row].isFolder;
        loadButton.setEnabled (selected);
        stopTimer();

        if (! selected)
        {
            stopPreview();
            setLevelNote ({});
            return;
        }

        if (previewOn)
            startTimer (120);
        else
            setLevelNote ("Preview is off");
    }

    void timerCallback() override
    {
        stopTimer();
        previewSelected();
    }

    void previewSelected()
    {
        const auto row = list.getSelectedRow();

        if (! juce::isPositiveAndBelow (row, (int) rows.size()) || rows[(size_t) row].isFolder)
        {
            setLevelNote ({});
            return;
        }

        const auto& file = rows[(size_t) row].file;
        stopPreview();

        if (! previewOn)
            setLevelNote ("Preview is off");
        else if (! SampleBrowserModel::isPreviewable (file))
            setLevelNote ("SoundFonts and SFZ instruments have no preview");
        else if (processorRef.startSamplePreview (file))
            setLevelNote (SampleBrowserModel::levelNote (processorRef.getSamplePreviewGain()));
        else
            setLevelNote ("This file cannot be previewed");
    }

    void stopPreview() { processorRef.stopSamplePreview(); }

    void setLevelNote (const juce::String& text)
    {
        levelNote = text;
        repaint (noteArea);
    }

    // ---------------------------------------------------------------- keys

    bool handleKey (const juce::KeyPress& key)
    {
        if (key == juce::KeyPress::escapeKey)
        {
            escape();
            return true;
        }

        if (key == juce::KeyPress::upKey || key == juce::KeyPress::downKey)
        {
            const auto count = (int) rows.size();
            if (count > 0)
            {
                const auto row = list.getSelectedRow();
                const auto next = row < 0 ? (key == juce::KeyPress::downKey ? 0 : count - 1)
                                          : juce::jlimit (0, count - 1, row + (key == juce::KeyPress::downKey ? 1 : -1));
                list.selectRow (next);
            }
            return true;
        }

        if (key == juce::KeyPress::returnKey)
        {
            activate (juce::jmax (0, list.getSelectedRow()));
            return true;
        }

        if (key == juce::KeyPress::spaceKey && ! search.hasKeyboardFocus (false))
        {
            if (previewOn)
                previewSelected();
            return true;
        }

        if (key == juce::KeyPress::backspaceKey && ! search.hasKeyboardFocus (false))
        {
            goUp();
            return true;
        }

        return false;
    }

    // Escape clears the search first, then closes.
    void escape()
    {
        if (search.getText().isNotEmpty())
            search.setText ({}, true);
        else
            close();
    }

    void close()
    {
        stopTimer();
        stopPreview();

        if (onClose != nullptr)
        {
            auto callback = onClose;
            juce::MessageManager::callAsync (callback);
        }
    }

    void parentHierarchyChanged() override
    {
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<SampleBrowser> (this)]
        {
            if (safe != nullptr && safe->isShowing())
            {
                safe->search.grabKeyboardFocus();
            }
        });
    }

    IlanaSynthAudioProcessor& processorRef;
    int osc = 0;
    juce::Colour colour;
    juce::PropertiesFile* settings = nullptr;
    LoadFunction loadFile;

    juce::StringArray favourites, recent, addedFolders;
    View view = View::folder;
    juce::File folder;
    std::vector<Row> rows;
    std::vector<Place> placeList;
    std::vector<Crumb> crumbs;
    bool previewOn = true;
    int hoveredRow = -1, hoveredX = 0, hoveredCrumb = -1;
    juce::String levelNote;

    WindowParts::CategoryList places;
    juce::ListBox list { "samples", this };
    juce::TextEditor search;
    WindowParts::GlyphButton closeButton { WindowParts::GlyphButton::Glyph::cross, "Close" };
    WindowParts::TextAction upButton { "Folder up" }, addFolderButton { "Add a folder..." };
    WindowParts::WordSwitch previewButton { "Hear on click" };
    WindowParts::ActionButton loadButton { "Load", true };
    std::unique_ptr<juce::FileChooser> folderChooser;
    juce::Rectangle<int> searchBox, crumbArea, noteArea, listWell;
};
