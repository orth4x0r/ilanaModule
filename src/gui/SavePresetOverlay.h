#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <map>

#include "../PluginProcessor.h"
#include "WindowParts.h"
#include "pages/PageLook.h"

// Preset names and the files they live in (UI review 4, V3).
namespace PresetFiles
{
// The name as a file can hold it: every character but / \ : * ? " < > |
// and control characters, trimmed of spaces and of trailing dots (Windows
// drops those). removed gets the characters left out, once each.
inline juce::String legalName (const juce::String& typed, juce::String* removed = nullptr)
{
    static const juce::String forbidden ("/\\:*?\"<>|");
    juce::String kept, dropped;

    for (auto pointer = typed.getCharPointer(); ! pointer.isEmpty();)
    {
        const auto c = pointer.getAndAdvance();

        if (c < 0x20 || c == 0x7f || forbidden.containsChar (c))
        {
            if (c >= 0x20 && c != 0x7f && ! dropped.containsChar (c))
                dropped << juce::String::charToString (c);

            continue;
        }

        kept << juce::String::charToString (c);
    }

    if (removed != nullptr)
        *removed = dropped;

    // Cut first, then trimmed: a name cut at 120 must not end in a space or dot.
    auto name = kept.trim().substring (0, 120).trimCharactersAtEnd (". ").trimEnd();

    // Windows keeps CON, PRN, AUX, NUL, COM1-9 and LPT1-9 for devices, with
    // any extension ("CON.ilanapreset" included).
    const auto stem = name.upToFirstOccurrenceOf (".", false, false).trimEnd().toUpperCase();

    if (stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL"
        || ((stem.startsWith ("COM") || stem.startsWith ("LPT")) && stem.length() == 4 && stem[3] >= '1' && stem[3] <= '9'))
        name = "_" + name;

    return name;
}

// The user preset called name (in any folder, any case), or File(). Two
// folders may hold one name (imported DX7 banks do): the loaded patch's own
// file wins, then the first.
inline juce::File findUserPreset (const IlanaSynthAudioProcessor& processor, const juce::String& name)
{
    const auto own = processor.getLoadedPresetFile();

    if (own.existsAsFile() && own.getFileNameWithoutExtension().equalsIgnoreCase (name))
        return own;

    for (const auto& file : processor.getUserPresetFiles())
        if (file.getFileNameWithoutExtension().equalsIgnoreCase (name))
            return file;

    return {};
}

// The loaded patch's own user preset file, or File() when it is a factory
// preset or was never saved. The file is the one the patch was loaded from
// or saved to (not the first of that name); a session that came back from
// the host knows only the name, and finds it when just one file has it.
inline juce::File loadedUserPreset (const IlanaSynthAudioProcessor& processor)
{
    const auto name = processor.getCurrentPresetName();

    if (name.isEmpty() || processor.getFactoryPresetNames().contains (name, true))
        return {};

    if (const auto own = processor.getLoadedPresetFile();
        own.existsAsFile() && own.getFileNameWithoutExtension() == name)
        return own;

    juce::File found;
    auto matches = 0;

    for (const auto& file : processor.getUserPresetFiles())
        if (file.getFileNameWithoutExtension() == name)
        {
            found = file;
            ++matches;
        }

    return matches == 1 ? found : juce::File();
}
} // namespace PresetFiles

// SAVE AS, in the theme: name, category, author, tags and a comment over
// the whole window (the browser shows them). Tags already in use are offered
// as words: a click adds or removes one. A name already
// used by a user preset asks before overwriting it; a factory preset's name
// can't be taken (favourites and the browser find presets by name).
// Characters a file name can't hold will be left out, and a note says which
// while the name is typed. Return saves, Esc or a click outside cancels.
class SavePresetOverlay : public juce::Component
{
public:
    explicit SavePresetOverlay (IlanaSynthAudioProcessor& p) : processorRef (p)
    {
        for (auto* field : { &nameField, &tagsField, &authorField, &commentField })
        {
            for (const auto id : { juce::TextEditor::backgroundColourId, juce::TextEditor::outlineColourId, juce::TextEditor::focusedOutlineColourId, juce::TextEditor::shadowColourId })
                field->setColour (id, juce::Colours::transparentBlack); // (the wells are the sheet's)
            field->setColour (juce::TextEditor::textColourId, IlanaTheme::Ui::text);
            field->setFont (juce::Font (IlanaTheme::font (field == &nameField ? 20.6f : WindowParts::textSize, field == &nameField)));
            field->setIndents (field == &authorField ? 0 : Space::s12, field == &nameField ? 7 : field == &commentField ? Space::s8 : 4);
            field->onReturnKey = [this] { save(); };
            field->onEscapeKey = [this] { cancel(); };
            addAndMakeVisible (field);
        }

        // Characters a file name can't hold are dropped as they are typed, with
        // a quiet hint (review 10, S10-15).
        nameFilter.onRemoved = [this] (const juce::String& removed) { showRemoved (removed); };
        nameField.setInputFilter (&nameFilter, false);
        nameField.onTextChange = [this] { updateNote(); };
        tagsField.setTextToShowWhenEmpty ("Your own tags, separated by commas", IlanaTheme::Ui::text3);
        tagsField.onTextChange = [this] { repaint(); };
        authorField.setTextToShowWhenEmpty ("your name", IlanaTheme::Ui::text3);
        commentField.setTextToShowWhenEmpty ("A note: what it is for, what the macros do",
                                             IlanaTheme::Ui::text3);
        commentField.setMultiLine (true, true);
        commentField.setReturnKeyStartsNewLine (false);

        categoryBox.addItemList (IlanaSynthAudioProcessor::getPresetCategoryChoices(), 1);
        PageLook::styleMenu (categoryBox);
        addAndMakeVisible (categoryBox);

        saveButton.onClick = [this] { asking ? finishOverwrite (true) : save(); };
        cancelButton.onClick = [this] { asking ? finishOverwrite (false) : cancel(); };
        addAndMakeVisible (saveButton);
        addAndMakeVisible (cancelButton);
        crossButton.onClick = cancelButton.onClick;
        crossButton.setTooltip ("Cancel (Esc)");
        crossButton.setWantsKeyboardFocus (false); // (Tab reaches Cancel, which is the same)
        addAndMakeVisible (crossButton);

        setWantsKeyboardFocus (true);
        setFocusContainerType (FocusContainerType::keyboardFocusContainer);
        setVisible (false);
    }

    // Called with the saved preset's file once it is written.
    std::function<void (const juce::File&)> onSaved;
    // Called when the panel closes without saving.
    std::function<void()> onCancelled;

    // Where the last author typed is kept, to fill the field next time.
    void setSettings (juce::PropertiesFile* settingsIn) { settings = settingsIn; }

    // Opens over the parent, filled in from the loaded patch.
    void show()
    {
        auto name = processorRef.getCurrentPresetName();

        if (name.isEmpty() || name == "Init")
            name = "My Preset";

        const auto choices = IlanaSynthAudioProcessor::getPresetCategoryChoices();
        auto category = choices.indexOf (processorRef.getPresetCategory());

        categoryBox.setSelectedItemIndex (category >= 0 ? category : choices.size() - 1, juce::dontSendNotification);
        tagsField.setText (processorRef.getPresetTags(), false);
        // (A name carried over from a patch that holds a character a file name
        // can't, such as a colon, is cleaned as it is filled in: the field is
        // never opened with a warning about text the user did not type: V11-26.)
        nameField.setText (PresetFiles::legalName (name), false);

        // Your own preset keeps its author and comment; anything else starts
        // with the last author you typed and no comment.
        const auto own = PresetFiles::loadedUserPreset (processorRef).existsAsFile();
        authorField.setText (own && processorRef.getPresetAuthor().isNotEmpty()
                                 ? processorRef.getPresetAuthor()
                                 : (settings != nullptr ? settings->getValue ("presetAuthor") : juce::String()),
                             false);
        commentField.setText (own ? processorRef.getPresetComment() : juce::String(), false);
        suggestions = suggestedTags();
        // (The ones it has come first.)
        const auto has = currentTags();
        std::stable_partition (suggestions.begin(), suggestions.end(), [&has] (const juce::String& tag) { return has.contains (tag, true); });
        // One way to enter tags: the chips; the text field only behind
        // "type your own" (review 9, V9-30), open already for tags typed
        // before that no chip offers.
        auto custom = false;
        for (const auto& tag : currentTags())
            custom = custom || ! suggestions.contains (tag, true);
        setTagsFieldOpen (custom);
        setAsking (false);
        updateNote();

        if (auto* parent = getParentComponent())
            setBounds (parent->getLocalBounds());

        setVisible (true);
        toFront (true);
        nameField.grabKeyboardFocus();
        nameField.selectAll();
    }

    // RENAME OR EDIT INFO on your own preset (the browser's row menu, once
    // it is loaded): the same sheet, named after its file; SAVE rewrites that
    // file, and a new name renames it (its favourite star goes with it).
    void showForEdit (const juce::File& own)
    {
        show();
        editing = own;
        nameField.setText (own.getFileNameWithoutExtension(), false);
        authorField.setText (processorRef.getPresetAuthor(), false);
        commentField.setText (processorRef.getPresetComment(), false);
        nameField.selectAll();
        updateNote();
        repaint();
    }

    bool isEditing() const { return editing != juce::File(); }

    void cancel()
    {
        editing = juce::File();
        const auto wasShowing = isVisible();
        setAsking (false);
        setVisible (false);

        if (wasShowing && onCancelled != nullptr)
            onCancelled();
    }

    bool isShowing() const { return isVisible(); }
    bool isAskingOverwrite() const { return isVisible() && asking; }
    juce::String getNote() const { return note; }
    juce::TextEditor& getNameField() { return nameField; }
    juce::TextEditor& getTagsField() { return tagsField; }
    juce::TextEditor& getAuthorField() { return authorField; }
    juce::TextEditor& getCommentField() { return commentField; }
    // The tag chips offered under the field, and a click on one.
    juce::StringArray getSuggestedTags() const { return suggestions; }

    // Where the chips sit (the UI test checks they clear the field above).
    std::vector<std::pair<juce::Rectangle<int>, juce::String>> getChipBoxes() const { return chipBoxes(); }

    // The chip that opens the text field, and whether the field shows.
    static juce::String typeYourOwnLabel() { return "+ your own"; }

    void setTagsFieldOpen (bool open)
    {
        tagsFieldOpen = open;
        tagsField.setVisible (open && ! asking);
        resized();
        repaint();

        if (open && ! asking && isShowing())
            tagsField.grabKeyboardFocus();
    }

    void toggleSuggestedTag (const juce::String& tag)
    {
        if (tag == typeYourOwnLabel())
        {
            setTagsFieldOpen (true);
            return;
        }

        auto current = currentTags();

        if (current.contains (tag, true))
            current.removeString (tag, true);
        else
            current.add (tag);

        tagsField.setText (current.joinIntoString (", "), true);
        repaint();
    }

    // SAVE: writes a new preset, or asks first when the name is taken.
    void save()
    {
        auto name = PresetFiles::legalName (nameField.getText());

        if (name.isEmpty())
        {
            setNote ("Type a name first.", true);
            return;
        }

        if (processorRef.getFactoryPresetNames().contains (name, true))
        {
            setNote ("A factory preset is called '" + name + "'. Pick another name.", true);
            return;
        }

        if (editing.existsAsFile())
        {
            // Its own name (in any case) rewrites the file where it is.
            if (name.equalsIgnoreCase (editing.getFileNameWithoutExtension()))
            {
                write (editing.getSiblingFile (name + ".ilanapreset"), editing);
                return;
            }

            if (PresetFiles::findUserPreset (processorRef, name).existsAsFile())
            {
                setNote ("You already have a preset called '" + name + "'. Pick another name.", true);
                return;
            }

            write (editing.getSiblingFile (name + ".ilanapreset"), editing);
            return;
        }

        if (const auto existing = PresetFiles::findUserPreset (processorRef, name); existing.existsAsFile())
        {
            target = existing;
            setAsking (true);
            return;
        }

        const auto directory = processorRef.getUserPresetDirectory();
        directory.createDirectory();
        write (directory.getChildFile (name + ".ilanapreset"));
    }

    // The overwrite question's answer.
    void finishOverwrite (bool overwrite)
    {
        setAsking (false);

        // The file keeps its folder (an imported DX7 bank's, say) and, on a
        // case-blind file system, its spelling.
        if (overwrite && target != juce::File())
            write (target);
        else
            nameField.grabKeyboardFocus();
    }

    void resized() override
    {
        // The picture's rows (off-grid: its own numbers).
        const auto panel = panelBounds();
        auto area = panel.reduced (pad, 0).withTrimmedTop (44);
        crossButton.setBounds (panel.getRight() - 34, panel.getY() + 9, 24, 24);
        nameField.setBounds (area.removeFromTop (36));
        // The note's line under the name only while there is a note (UI review 31,
        // item 10: the empty line left a 28 px hole); the panel grows by it.
        noteArea = note.isNotEmpty() ? area.removeFromTop (noteHeight).withTrimmedTop (Space::s4) : juce::Rectangle<int>();
        area.removeFromTop (Space::s8);
        auto row = area.removeFromTop (24);
        row.removeFromLeft (categoryWord);
        categoryBox.setBounds (row.removeFromLeft (112));
        authorLabel = row.removeFromLeft (20);
        authorField.setBounds (row);
        area.removeFromTop (4);
        tagsLabel = area.removeFromTop (22);
        chipArea = area.removeFromTop (chipRows * chipPitch);
        area.removeFromTop (Space::s8);
        if (tagsField.isVisible())
        {
            tagsField.setBounds (area.removeFromTop (26));
            area.removeFromTop (Space::s8);
        }
        commentField.setBounds (area.removeFromTop (46));

        auto keys = panel.reduced (pad, 13).removeFromBottom (28);
        saveButton.setBounds (keys.removeFromRight (asking ? 104 : 92));
        keys.removeFromRight (Space::s8);
        cancelButton.setBounds (keys.removeFromRight (82));
    }

    void paint (juce::Graphics& g) override
    {
        using WindowParts::words;
        g.fillAll (juce::Colours::black.withAlpha (0.55f));

        const auto panel = panelBounds();
        FloatShadow::paintUnder (g, panel.toFloat(), WindowParts::radius);
        WindowParts::paintCard (g, panel.toFloat());
        auto area = panel.reduced (pad, 0).withTrimmedTop (Space::s8);
        words (g, asking ? "Overwrite '" + target.getFileNameWithoutExtension() + "'?" : isEditing() ? juce::String ("Rename or edit info") : juce::String ("Save preset"),
               area.removeFromTop (28).withTrimmedRight (Space::s24), 19.7f, IlanaTheme::Ui::text, true); // off-grid

        if (asking)
        {
            area.removeFromTop (Space::s4);
            g.setColour (IlanaTheme::Ui::text2);
            g.setFont (IlanaTheme::font (WindowParts::textSize));
            IlanaTheme::drawFitted (g, "You already have a preset with this name. Overwrite replaces it with the sound you hear now.",
                              area.removeFromTop (overwriteMessageHeight), juce::Justification::topLeft, 2);
            return;
        }

        g.setColour (IlanaTheme::Ui::well);
        for (auto* field : std::initializer_list<juce::Component*> { &nameField, &tagsField, &commentField })
            if (field->isVisible())
                g.fillRoundedRectangle (field->getBounds().toFloat(), 8.0f);

        words (g, "Category", categoryBox.getBounds().withX (area.getX()).withWidth (categoryWord), WindowParts::capsSize, IlanaTheme::Ui::text3);
        words (g, "By", authorLabel, WindowParts::capsSize, IlanaTheme::Ui::text3);
        words (g, "Tags", tagsLabel, WindowParts::capsSize, IlanaTheme::Ui::text3);
        // (The preset's own level goes with it: review 7.)
        words (g, "Goes to your preset folder", saveButton.getBounds().withLeft (area.getX()).withRight (cancelButton.getX() - Space::s8), 13.7f, IlanaTheme::Ui::text3);

        if (note.isNotEmpty())
            words (g, note, noteArea, WindowParts::noteSize, noteIsWarning ? juce::Colour (0xffffb35c) : IlanaTheme::Ui::text2);

        // The tags in use, as words to click: filled where the preset has them.
        const auto current = currentTags();
        for (const auto& [box, tag] : chipBoxes())
        {
            const auto on = tag != typeYourOwnLabel() && current.contains (tag, true);
            if (on || box == hoveredChip)
            {
                g.setColour (on ? IlanaTheme::Ui::hover.brighter (0.05f) : IlanaTheme::Ui::hover.withAlpha (0.5f));
                g.fillRoundedRectangle (box.toFloat(), 6.0f);
            }
            words (g, tag, box, WindowParts::textSize, on || box == hoveredChip ? IlanaTheme::Ui::text : IlanaTheme::Ui::text2, on, juce::Justification::centred);
        }
    }

    void mouseMove (const juce::MouseEvent& event) override
    {
        juce::Rectangle<int> hovered;

        for (const auto& [box, tag] : chipBoxes())
            if (box.contains (event.getPosition()))
                hovered = box;

        if (hovered != hoveredChip)
        {
            hoveredChip = hovered;
            setMouseCursor (hovered.isEmpty() ? juce::MouseCursor::NormalCursor : juce::MouseCursor::PointingHandCursor);
            repaint (chipArea);
        }
    }

    void mouseDown (const juce::MouseEvent& event) override
    {
        if (! panelBounds().contains (event.getPosition()))
        {
            asking ? finishOverwrite (false) : cancel();
            return;
        }

        if (! asking)
            for (const auto& [box, tag] : chipBoxes())
                if (box.contains (event.getPosition()))
                    toggleSuggestedTag (tag);
    }

    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key.getKeyCode() == juce::KeyPress::tabKey)
        {
            // Traverse only the visible fields and actions in this sheet;
            // the overwrite question has just its two buttons.
            if (auto* focused = getCurrentlyFocusedComponent(); focused != nullptr && isParentOf (focused))
                focused->moveKeyboardFocusToSibling (! key.getModifiers().isShiftDown());
            else
            {
                const auto controls = createKeyboardFocusTraverser()->getAllComponents (this);
                if (! controls.empty())
                    (key.getModifiers().isShiftDown() ? controls.back() : controls.front())->grabKeyboardFocus();
            }
            return true;
        }

        if (key == juce::KeyPress::escapeKey)
            asking ? finishOverwrite (false) : cancel();
        else if (key == juce::KeyPress::returnKey)
            asking ? finishOverwrite (true) : save();

        return true; // nothing reaches the page underneath
    }

private:
    // (off-grid: the picture's numbers)
    static constexpr int pad = Space::s16, categoryWord = 56, chipRows = 3, chipPitch = 25, chipHeight = 21;

    juce::Rectangle<int> panelBounds() const
    {
        return getLocalBounds().withSizeKeepingCentre (juce::jmin (470, getWidth() - 32), panelHeight());
    }

    // The rows' height (resized), so no band is held for a line that is not showing.
    static constexpr int noteHeight = 20, overwriteMessageHeight = 40;
    int panelHeight() const
    {
        if (asking)
            return Space::s8 + 28 + Space::s4 + overwriteMessageHeight + Space::s12 + 28 + 13;
        return 44 + 36 + (note.isNotEmpty() ? noteHeight : 0) + Space::s8 + 24 + 4 + 22 + chipRows * chipPitch + Space::s8
               + (tagsFieldOpen ? 26 + Space::s8 : 0) + 46 + Space::s12 + 28 + 13;
    }

    juce::StringArray currentTags() const
    {
        auto tagList = juce::StringArray::fromTokens (tagsField.getText(), ",", "");
        tagList.trim();
        tagList.removeEmptyStrings();
        tagList.removeDuplicates (true);
        return tagList;
    }

    // The most used tags across every preset (yours first), as many as two
    // rows of chips hold.
    juce::StringArray suggestedTags() const
    {
        std::map<juce::String, int> counts;
        std::map<juce::String, juce::String> spelling;
        const auto all = processorRef.getAllPresetTags();
        const auto factoryCount = processorRef.getFactoryPresetNames().size();

        for (int i = 0; i < all.size(); ++i)
            for (auto tag : juce::StringArray::fromTokens (all[i], ",", ""))
            {
                tag = tag.trim();

                if (tag.isEmpty())
                    continue;

                const auto key = tag.toLowerCase();
                counts[key] += i >= factoryCount ? 1000 : 1;

                if (spelling.find (key) == spelling.end())
                    spelling[key] = tag;
            }

        std::vector<std::pair<juce::String, int>> ranked;

        for (const auto& [key, count] : counts)
            ranked.push_back ({ spelling[key], count });

        std::stable_sort (ranked.begin(), ranked.end(), [] (const auto& a, const auto& b) { return a.second > b.second; });
        juce::StringArray result;

        for (const auto& entry : ranked)
            result.add (entry.first);

        return result;
    }

    std::vector<std::pair<juce::Rectangle<int>, juce::String>> chipBoxes() const
    {
        std::vector<std::pair<juce::Rectangle<int>, juce::String>> boxes;

        if (asking || chipArea.isEmpty())
            return boxes;

        auto x = chipArea.getX(), y = chipArea.getY();
        auto offered = suggestions;
        if (! tagsField.isVisible())
            offered.add (typeYourOwnLabel());

        for (const auto& tag : offered)
        {
            const auto w = WindowParts::textWidth (tag, WindowParts::textSize, true) + Space::s12;
            const auto last = y + chipPitch >= chipArea.getBottom();
            // (The last line keeps room for "type your own".)
            const auto room = last && ! tagsField.isVisible() && tag != typeYourOwnLabel()
                                  ? WindowParts::textWidth (typeYourOwnLabel(), WindowParts::textSize, true) + Space::s16 : 0;

            if (x + w + room > chipArea.getRight())
            {
                if (last)
                {
                    if (room == 0)
                        break;
                    continue;
                }
                x = chipArea.getX();
                y += chipPitch;
            }

            boxes.push_back ({ { x, y, w, chipHeight }, tag });
            x += w + 5;
        }

        return boxes;
    }

    // replacing: the file a rename or edit leaves behind (deleted once the
    // new one is written; the favourite moves to the new name).
    void write (const juce::File& file, const juce::File& replacing = {})
    {
        processorRef.setPresetMeta (categoryBox.getText(), currentTags().joinIntoString (", "));
        processorRef.setPresetInfo (authorField.getText().trim(), commentField.getText().trim());

        if (settings != nullptr && authorField.getText().trim().isNotEmpty())
        {
            settings->setValue ("presetAuthor", authorField.getText().trim());
            settings->saveIfNeeded();
        }

        if (! processorRef.savePresetToFile (file))
        {
            setNote ("Couldn't write " + file.getFullPathName() + ".", true);
            return;
        }

        if (replacing.existsAsFile() && replacing != file)
        {
            // (A case-only rename on a case-blind disk is the same file: kept.)
            if (! file.getFullPathName().equalsIgnoreCase (replacing.getFullPathName()))
                replacing.deleteFile();

            const auto oldName = replacing.getFileNameWithoutExtension(), newName = file.getFileNameWithoutExtension();

            if (settings != nullptr && settings->getValue ("fav_" + oldName) == "1")
            {
                settings->removeValue ("fav_" + oldName);
                settings->setValue ("fav_" + newName, "1");
                settings->saveIfNeeded();
            }
        }

        setVisible (false);

        if (onSaved != nullptr)
            onSaved (file); // (isEditing() still tells an edit from a new preset here)

        editing = juce::File();
    }

    void setAsking (bool shouldAsk)
    {
        asking = shouldAsk;
        for (auto* component : std::initializer_list<juce::Component*> { &nameField, &categoryBox, &authorField, &commentField })
            component->setVisible (! asking);
        tagsField.setVisible (! asking && tagsFieldOpen);
        saveButton.setButtonText (asking ? "Overwrite" : "Save");

        if (asking)
            grabKeyboardFocus();

        resized();
        repaint();
    }

    bool tagsFieldOpen = false;

    void setNote (const juce::String& text, bool warning)
    {
        const auto lineChanges = note.isEmpty() != text.isEmpty();
        note = text;
        noteIsWarning = warning;
        if (lineChanges)
            resized();
        repaint();
    }

    // The name field's filter: what the file name can't hold never gets in.
    struct NameFilter : public juce::TextEditor::InputFilter
    {
        juce::String filterNewText (juce::TextEditor&, const juce::String& newInput) override
        {
            juce::String removed;
            PresetFiles::legalName ("a" + newInput + "a", &removed);

            if (removed.isEmpty())
                return newInput;

            juce::String kept, dropped;
            for (auto pointer = newInput.getCharPointer(); ! pointer.isEmpty();)
            {
                const auto c = pointer.getAndAdvance();
                (removed.containsChar (c) ? dropped : kept) += juce::String::charToString (c);
            }

            if (onRemoved != nullptr)
                onRemoved (dropped);
            return kept;
        }

        std::function<void (const juce::String&)> onRemoved;
    };

    void showRemoved (const juce::String& removed)
    {
        if (removed.isEmpty())
            return;

        juce::String shown;
        for (auto pointer = removed.getCharPointer(); ! pointer.isEmpty();)
            shown << juce::String (juce::CharPointer_UTF8 ("\xe2\x80\x9c")) << juce::String::charToString (pointer.getAndAdvance())
                  << juce::String (juce::CharPointer_UTF8 ("\xe2\x80\x9d")) << " ";
        removedHint = shown.trim() + " can't be used in a name.";
        setNote (removedHint, false);
    }

    // Says which characters the name will lose, as it is typed.
    void updateNote()
    {
        juce::String removed;
        PresetFiles::legalName (nameField.getText(), &removed);

        if (removed.isEmpty())
        {
            setNote (removedHint, false);
            removedHint = {};
            return;
        }

        // Text that arrives by any way but typing (a paste past the filter, a
        // name set by code) is cleaned in place, quietly: nothing is left
        // to warn about after the fact (V12-20).
        const auto caret = nameField.getCaretPosition();
        nameField.setText (PresetFiles::legalName (nameField.getText()), false);
        nameField.setCaretPosition (juce::jmin (caret, nameField.getText().length()));
        setNote (removedHint, false);
        removedHint = {};
    }

    IlanaSynthAudioProcessor& processorRef;
    juce::PropertiesFile* settings = nullptr;
    juce::TextEditor nameField, tagsField, authorField, commentField;
    NameFilter nameFilter;
    juce::String removedHint;
    juce::StringArray suggestions;
    juce::Rectangle<int> noteArea, chipArea, tagsLabel, authorLabel, hoveredChip;
    juce::ComboBox categoryBox;
    WindowParts::ActionButton saveButton { "Save", true }, cancelButton { "Cancel" };
    WindowParts::GlyphButton crossButton { WindowParts::GlyphButton::Glyph::cross, juce::String (juce::CharPointer_UTF8 ("\xc3\x97")) };
    juce::File editing; // the preset showForEdit opened on, until it saves or cancels
    juce::File target;
    juce::String note;
    bool noteIsWarning = false;
    bool asking = false;
};
