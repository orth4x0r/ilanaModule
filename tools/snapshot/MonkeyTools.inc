// Included by Snapshot.cpp: the random hand on the whole editor (tools/MonkeyHand.h).
//   ilanaSnapshot --monkey [actions] [seed]
// Clicks, drags, wheel turns, menus and keys everywhere while notes play. Checked on the way: the sound stays finite,
// undo then redo puts the patch back, a saved patch opens as it was, and nothing crashes. Exits 1 on a failure.

#include "../MonkeyHand.h"

namespace
{
// A patch as saved, each line one parameter or piece of data, to say what differs.
juce::StringArray stateLines (IlanaSynthAudioProcessor& processor)
{
    juce::MemoryBlock block;
    processor.getStateInformation (block);
    juce::StringArray lines;
    // (JUCE's own wrapping: two ints, then the text.)
    if (const auto xml = block.getSize() > 8 ? juce::parseXML (juce::String::fromUTF8 (static_cast<const char*> (block.getData()) + 8, (int) block.getSize() - 8)) : nullptr)
        lines.addLines (xml->toString (juce::XmlElement::TextFormat().withoutHeader()));
    return lines;
}

int compareStates (juce::StringArray a, juce::StringArray b, const juce::String& what, int step)
{
    // (An effect box's label is written from its type by whoever stored it last, the PATCH page
    // or the processor, and PATCH names the boxes itself when it draws them: not compared.)
    for (auto* lines : { &a, &b })
        for (auto& line : *lines)
            if (line.contains (" label=\""))
                line = line.upToFirstOccurrenceOf (" label=\"", false, false) + line.fromFirstOccurrenceOf (" label=\"", false, false).fromFirstOccurrenceOf ("\"", false, false);
    // (A value through its 0..1 form and back can round in the last digit.)
    const auto nearly = [] (const juce::String& x, const juce::String& y)
    {
        const auto cut = [] (const juce::String& line) { return line.upToLastOccurrenceOf (" value=", false, false); };
        const auto number = [] (const juce::String& line) { return line.fromLastOccurrenceOf (" value=\"", false, false).getDoubleValue(); };
        return x.contains ("<PARAM ") && cut (x) == cut (y) && std::abs (number (x) - number (y)) <= 1.0e-5 * juce::jmax (1.0e-3, std::abs (number (x)));
    };
    auto same = a.size() == b.size();
    for (int i = 0; same && i < a.size(); ++i)
        same = a[i] == b[i] || nearly (a[i], b[i]);
    if (same)
        return 0;
    std::cout << "FAIL: step " << step << ": " << what << " (" << a.size() << " lines, " << b.size() << ")" << std::endl;
    auto shown = 0;
    for (int i = 0; i < juce::jmax (a.size(), b.size()) && shown < 6; ++i)
        if (a[i] != b[i] && ! nearly (a[i], b[i]))
        {
            std::cout << "    - " << a[i].trim().substring (0, 220) << "\n    + " << b[i].trim().substring (0, 220) << std::endl;
            ++shown;
        }
    return 1;
}
}

int runMonkey (int actions, juce::int64 seed)
{
   #if JUCE_LINUX
    // Drawn without OpenGL: JUCE's X11 code for it can deadlock or crash on its own render
    // thread when windows come and go this fast (seeds 22-24), which hides what this looks for.
    setenv ("ILANA_NO_GPU", "1", 1);
    setenv ("ILANA_NO_VULKAN", "1", 1);
   #endif
    // A crash says where, and what the hand did just before.
    juce::SystemStats::setApplicationCrashHandler ([] (void*)
    {
        std::cout << "FAIL: crashed" << std::endl << juce::SystemStats::getStackBacktrace() << std::endl;
        MonkeyHand::printLast();
        std::cout.flush();
        std::_Exit (3);
    });
    IlanaSynthAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);
    juce::Random random (seed ^ 0x5eed);
    const auto presets = (int) processor.getFactoryPresetNames().size();
    processor.loadFactoryPreset (random.nextInt (presets));
    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
    editor->setSize (1060, 720);
    auto* pages = dynamic_cast<IlanaSynthAudioProcessorEditor*> (editor.get());
    pages->setAsksBeforeReplacingEdits (false);
    HostWindow window (*editor);
    MonkeyHand::settle (400);
    if (auto* tutorial = findChild<TutorialOverlay> (*editor))
        tutorial->setVisible (false);

    auto failures = 0;
    auto loudest = 0.0f;
    juce::AudioBuffer<float> buffer (2, 512);
    std::vector<int> held;
    const auto render = [&] (int step)
    {
        juce::MidiBuffer midi;
        if (random.nextInt (6) == 0)
        {
            held.push_back (30 + random.nextInt (60));
            midi.addEvent (juce::MidiMessage::noteOn (1, held.back(), 0.8f), random.nextInt (512));
        }
        else if (! held.empty() && random.nextInt (5) == 0)
        {
            midi.addEvent (juce::MidiMessage::noteOff (1, held.front()), random.nextInt (512));
            held.erase (held.begin());
        }
        buffer.clear();
        processor.processBlock (buffer, midi);
        auto fine = true;
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < 512; ++i)
                fine = fine && std::isfinite (buffer.getSample (c, i));
        const auto peak = buffer.getMagnitude (0, 512);
        if (! fine || peak > juce::jmax (8.0f, loudest * 1.5f))
        {
            std::cout << (fine ? "loud: step " : "FAIL: not finite: step ") << step << " peak " << peak << " (" << processor.getCurrentPresetName() << ")" << std::endl;
            MonkeyHand::printLast();
            failures += fine ? 0 : 1;
        }
        loudest = juce::jmax (loudest, fine ? peak : 0.0f);
    };

    MonkeyHand hand (window, seed);
    const auto ids = pages->getPageIds();
    std::map<juce::String, int> visits;
    for (int i = 0; i < actions; ++i)
    {
        if (i % 25 == 0)
        {
            const auto id = ids[random.nextInt (ids.size())];
            MonkeyHand::note ("page " + id.toStdString());
            pages->showPage (id);
            ++visits[id];
        }
        if (i % 150 == 149)
        {
            const auto preset = random.nextInt (presets);
            MonkeyHand::note ("preset " + std::to_string (preset));
            // Every other time from a file, as ilana's own presets load.
            juce::File file;
            if (i % 300 == 299)
            {
                IlanaSynthAudioProcessor writer;
                writer.loadPresetByIndex (preset);
                file = juce::File::createTempFile ("ilanapreset");
                writer.writePresetCopy (file);
            }
            processor.performEdit ("Load preset", [&] { file == juce::File() ? processor.loadPresetByIndex (preset) : processor.loadUserPreset (file); }); // (one undo step, as the header does it)
            file.deleteFile();
        }
        if (i % 400 == 399)
        {
            MonkeyHand::note ("window size");
            const auto wide = 800 + random.nextInt (900);
            editor->setSize (wide, wide * 720 / 1060);
            window.setSize (editor->getWidth(), editor->getHeight());
        }
        hand.step();
        render (i);

        if (i % 60 == 59)
        {
            // Back a few steps and forward again: the same patch.
            juce::ModalComponentManager::getInstance()->cancelAllModalComponents();
            MonkeyHand::settle (700); // (parameter changes reach the history on a timer)
            const auto before = stateLines (processor);
            auto& undo = processor.getUndoManager();
            const auto back = 1 + random.nextInt (6);
            juce::StringArray names;
            auto done = 0;
            for (; done < back && undo.canUndo(); ++done)
            {
                names.add (undo.getUndoDescription());
                undo.undo();
                if (random.nextBool())
                    render (i);
            }
            for (int k = 0; k < done; ++k)
                undo.redo();
            MonkeyHand::settle (30);
            if (const auto bad = compareStates (before, stateLines (processor), "undo x" + juce::String (done) + " and redo change the patch [" + names.joinIntoString (", ") + "]", i))
            {
                MonkeyHand::printLast();
                failures += bad;
            }
        }
        if (i % 120 == 119)
        {
            juce::MemoryBlock block;
            processor.getStateInformation (block);
            const auto before = stateLines (processor);
            IlanaSynthAudioProcessor other;
            other.prepareToPlay (48000.0, 512);
            other.setStateInformation (block.getData(), (int) block.getSize());
            if (const auto bad = compareStates (before, stateLines (other), "a saved patch opens changed", i))
            {
                MonkeyHand::printLast();
                failures += bad;
            }
        }
        if (random.nextInt (500) == 0)
        {
            // The window closed and opened again, in the middle of whatever it was doing.
            MonkeyHand::note ("editor reopened");
            // (closed while still in its window: taken out first, JUCE's Linux OpenGL code
            // keeps a pointer to the closed editor and the next redraw crashes)
            editor.reset();
            editor.reset (processor.createEditor());
            editor->setSize (1060, 720);
            pages = dynamic_cast<IlanaSynthAudioProcessorEditor*> (editor.get());
            window.addAndMakeVisible (*editor);
            window.setSize (1060, 720);
            if (auto* tutorial = findChild<TutorialOverlay> (*editor))
                tutorial->setVisible (false);
        }
    }
    std::cout << "MONKEY " << (failures == 0 ? "PASSED" : "FAILED") << ": seed " << seed << ", " << actions << " actions, " << failures << " failures, loudest " << loudest << std::endl;
    window.removeChildComponent (editor.get());
    editor.reset();
    return failures == 0 ? 0 : 1;
}
