// K3: the Modal Engine's edited parts (src/processor/ModalParts.h): part
// files (write, read, clamp, refuse), the handle knobs, a copy playing as its
// part, the patch state carrying the copies, undo, and the defaults. Included
// by TableTest.cpp after ModalEngineTests.inc; ILANA_TEST_ONLY=modalengine
// runs these with the K1 / K2 ones.

namespace ModalPartsLab
{
using namespace ModalEngineLab;

inline bool sameModes (const ModalPart& a, const ModalPart& b, double freqTolerance, double dbTolerance)
{
    if (a.modes.size() != b.modes.size() || a.fixedPitch != b.fixedPitch || a.kind != b.kind)
        return false;
    for (size_t i = 0; i < a.modes.size(); ++i)
    {
        const auto& x = a.modes[i];
        const auto& y = b.modes[i];
        if (std::abs (x.freq - y.freq) > freqTolerance * std::max (1.0f, x.freq) || std::abs (x.db - y.db) > dbTolerance
            || std::abs (x.ring - y.ring) > 0.002f * std::max (1.0f, x.ring) || std::abs (x.pan - y.pan) > 0.01f)
            return false;
    }
    return true;
}

// One note through the engine on these parts (exciter, string, body).
inline std::vector<float> renderParts (const ModalPart& exciter, const ModalPart& string, const ModalPart& body, double seconds = 0.5)
{
    ModalEngine engine;
    engine.prepare (rate);
    engine.setParts (exciter, string, body);
    engine.setParams (0.75f, 0.35f, 0.2f, 0.0f, 0.5f, 0.6f, 0.0f, 0.5f, 0.0f, false);
    engine.setShape (1.0f, 1.0f);
    engine.setNote (220.0);
    engine.trigger (0.8f, 0.37f);
    std::vector<float> audio;
    const auto total = (int) (seconds * rate);
    for (int i = 0; i < total; ++i)
        audio.push_back (engine.process (0.0f, i < total / 2));
    return audio;
}
} // namespace ModalPartsLab

void runModalPartsTests()
{
    using namespace ModalPartsLab;
    std::cout << "--- Modal Engine parts (K3) ---" << std::endl;

    // Every run works in a folder of its own (never the user's Documents).
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getChildFile ("ilanaModalParts-" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt64()));
    struct Restore { juce::File old, made; ~Restore() { ModalParts::folderOverride() = old; made.deleteRecursively(); } } restore { ModalParts::folderOverride(), folder };
    ModalParts::folderOverride() = folder;
    check (ModalParts::folder (ModalPart::Kind::body).isAChildOf (folder), "modal parts: the tests' part folder is a temporary one");

    // Files: a body, a string and an exciter written and read back.
    {
        const auto& cello = ModalEngineParts::body (2);
        const auto& gut = ModalEngineParts::string (0);
        const auto& mallet = ModalEngineParts::exciter (3);
        juce::String error;
        const auto body = ModalParts::fromJson (ModalParts::toJson (cello), ModalPart::Kind::body, error);
        check (body.has_value() && sameModes (*body, cello, 1.0e-4, 0.006) && body->name == cello.name && body->fixedPitch,
               "modal parts: a body's JSON reads back as written (" + error + ")");
        check (body.has_value() && std::abs (body->levelDb - cello.levelDb) < 0.05f,
               "modal parts: a read body's level is worked out again (" + juce::String (body.has_value() ? body->levelDb - cello.levelDb : 99.0f, 4) + " dB)");
        const auto string = ModalParts::fromJson (ModalParts::toJson (gut), ModalPart::Kind::string, error);
        check (string.has_value() && sameModes (*string, gut, 1.0e-5, 0.006) && ! string->fixedPitch, "modal parts: a string's JSON reads back as written (ratios)");
        const auto exciter = ModalParts::fromJson (ModalParts::toJson (mallet), ModalPart::Kind::exciter, error);
        check (exciter.has_value() && exciter->type == ModalPart::Exciter::mallet && exciter->values == mallet.values,
               "modal parts: an exciter's JSON reads back with its type and values");
        const auto text = ModalParts::toJson (cello);
        check (text.contains ("\"kind\": \"ilanaSynth body\"") && text.contains ("\"pitch\": \"fixed\"") && text.contains ("\"hz\""),
               "modal parts: a body file says its kind and fixed pitch");
        check (ModalParts::toJson (gut).contains ("\"ratio\""), "modal parts: a string file holds ratios");

        // Save and load in the (temporary) folder; the file joins the USER list.
        const auto file = ModalParts::folder (ModalPart::Kind::body).getChildFile ("My Cello.json");
        check (ModalParts::save (cello, file, error) && file.existsAsFile(), "modal parts: SAVE writes the file");
        const auto loaded = ModalParts::load (file, ModalPart::Kind::body, error);
        check (loaded.has_value() && sameModes (*loaded, cello, 1.0e-4, 0.006), "modal parts: LOAD reads it back");
        const auto users = ModalParts::userFiles (ModalPart::Kind::body);
        check (users.size() == 1 && users[0] == file, "modal parts: a saved body is listed among the USER bodies");
        check (ModalParts::userFiles (ModalPart::Kind::string).isEmpty(), "modal parts: the strings' folder is apart");
    }

    // Clamping: every number held to range, at most 64 modes, sorted.
    {
        juce::String text = "{\"kind\": \"ilanaSynth body\", \"version\": 1, \"name\": \"Wild\", \"pitch\": \"fixed\", \"modes\": [";
        for (int i = 0; i < 70; ++i)
            text << (i > 0 ? "," : "") << "{\"hz\": " << (i == 0 ? 5.0 : i == 1 ? 90000.0 : 3000.0 - 10.0 * i)
                 << ", \"db\": " << (i == 2 ? 99.0 : -6.0) << ", \"ring\": " << (i == 3 ? 1000.0 : i == 4 ? 0.0 : 0.5)
                 << ", \"pan\": " << (i == 5 ? 7.0 : 0.0) << "}";
        text << "]}";
        juce::String error;
        const auto part = ModalParts::fromJson (text, ModalPart::Kind::body, error);
        auto inRange = part.has_value() && part->modes.size() == 64;
        for (size_t i = 0; inRange && i < part->modes.size(); ++i)
        {
            const auto& m = part->modes[i];
            inRange = m.freq >= 20.0f && m.freq <= 20000.0f && m.db <= 24.0f && m.ring >= 0.005f && m.ring <= 60.0f && std::abs (m.pan) <= 1.0f
                      && (i == 0 || part->modes[i - 1].freq <= m.freq);
        }
        check (inRange, "modal parts: a file's 70 modes are cut to 64, every number held to range and sorted");
        check (part.has_value() && part->modes.front().freq == 20.0f, "modal parts: a mode under 20 Hz is held at 20 Hz");
        const auto exciter = ModalParts::fromJson ("{\"kind\": \"ilanaSynth exciter\", \"version\": 1, \"type\": \"hammer\", \"force\": 50, \"contactMs\": -3, \"noise\": 0.5}",
                                                   ModalPart::Kind::exciter, error);
        check (exciter.has_value() && exciter->type == ModalPart::Exciter::hammer && exciter->values[0] == 4.0f && exciter->values[1] == 0.0f
                   && exciter->values[3] == 0.5f && exciter->values[2] == ModalEngineParts::exciter (2).values[2],
               "modal parts: an exciter file's values are held to range (a missing one is its type's)");
    }

    // Bad files are refused, each with a reason.
    {
        const std::pair<const char*, ModalPart::Kind> bad[] {
            { "not json at all", ModalPart::Kind::body },
            { "{\"kind\": \"something else\", \"version\": 1}", ModalPart::Kind::body },
            { "{\"kind\": \"ilanaSynth string\", \"version\": 1, \"pitch\": \"ratio\", \"modes\": [{\"ratio\": 1}]}", ModalPart::Kind::body },
            { "{\"kind\": \"ilanaSynth body\", \"version\": 2, \"pitch\": \"fixed\", \"modes\": [{\"hz\": 100}]}", ModalPart::Kind::body },
            { "{\"kind\": \"ilanaSynth body\", \"version\": 1, \"pitch\": \"fixed\", \"modes\": []}", ModalPart::Kind::body },
            { "{\"kind\": \"ilanaSynth body\", \"version\": 1, \"pitch\": \"fixed\", \"modes\": [{\"ratio\": 2}]}", ModalPart::Kind::body },
            { "{\"kind\": \"ilanaSynth body\", \"version\": 1, \"modes\": [{\"hz\": 100}]}", ModalPart::Kind::body },
            { "{\"kind\": \"ilanaSynth exciter\", \"version\": 1, \"type\": \"Kazoo\"}", ModalPart::Kind::exciter },
        };
        auto refused = 0;
        for (const auto& [text, kind] : bad)
        {
            juce::String error;
            if (! ModalParts::fromJson (text, kind, error).has_value() && error.isNotEmpty())
                ++refused;
        }
        check (refused == (int) std::size (bad), "modal parts: " + juce::String (refused) + " of " + juce::String ((int) std::size (bad)) + " bad files refused with a reason");
        juce::String error;
        const auto file = folder.getChildFile ("broken.json");
        file.replaceWithText ("{\"kind\": \"ilanaSynth body\"");
        check (! ModalParts::load (file, ModalPart::Kind::body, error).has_value() && error.isNotEmpty(), "modal parts: a broken file is refused: " + error);
    }

    // The handle knobs.
    {
        const auto& cello = ModalEngineParts::body (2);
        ModalParts::Handles neutral;
        const auto same = ModalParts::render (cello, neutral);
        auto exact = same.modes.size() == cello.modes.size() && same.levelDb == cello.levelDb;
        for (size_t i = 0; exact && i < cello.modes.size(); ++i)
            exact = same.modes[i].freq == cello.modes[i].freq && same.modes[i].db == cello.modes[i].db && same.modes[i].ring == cello.modes[i].ring;
        check (exact, "modal parts: neutral handles play the drawn modes exactly");
        check (same.revision != 0 && ModalParts::render (cello, neutral).revision != same.revision, "modal parts: each render takes a new revision");

        ModalParts::Handles turned;
        turned.stretch = 0.6f, turned.tilt = -3.0f, turned.spread = 0.5f, turned.ring = 2.0f, turned.pan = 0.4f, turned.modes = 10;
        const auto moved = ModalParts::render (cello, turned);
        check (moved.modes.size() == 10, "modal parts: MODES keeps the lowest ten");
        ModalParts::Handles stretched;
        stretched.stretch = 0.6f;
        const auto wider = ModalParts::render (cello, stretched);
        check (wider.modes[9].freq > cello.modes[9].freq * 1.05f && std::abs (wider.modes[0].freq - cello.modes[0].freq) < 0.01f,
               "modal parts: STRETCH widens the spacing over the lowest mode");
        check (std::abs (moved.modes[3].ring - 2.0f * cello.modes[3].ring) < 1.0e-4f, "modal parts: RING doubles every ring time");
        check (moved.modes[9].db < cello.modes[9].db - 3.0f, "modal parts: TILT -3 dB per octave pulls the upper modes down");
        auto back = true;
        for (int i = 0; i < 10; ++i)
        {
            const auto shown = ModalParts::renderMode (cello, turned, i);
            const auto drawn = ModalParts::unrenderMode (cello, turned, i, shown);
            back = back && std::abs (drawn.freq - cello.modes[(size_t) i].freq) < 0.01f * cello.modes[(size_t) i].freq
                   && std::abs (drawn.db - cello.modes[(size_t) i].db) < 0.05f && std::abs (drawn.ring - cello.modes[(size_t) i].ring) < 0.001f;
        }
        check (back, "modal parts: a played mode maps back to the drawn one (the editor's drags)");
        ModalParts::Handles odd;
        odd.oddEven = 1.0f;
        const auto& gut = ModalEngineParts::string (0);
        const auto balanced = ModalParts::render (gut, odd);
        check (std::abs (balanced.modes[0].db - gut.modes[0].db - 6.0f) < 1.0e-4f && std::abs (balanced.modes[1].db - gut.modes[1].db + 6.0f) < 1.0e-4f,
               "modal parts: ODD/EVEN lifts the odd modes and lowers the even ones");
    }

    // The engine plays a copy: a neutral copy as its part, sample for sample; an edited one differently;
    // a new revision at the same address is copied in again.
    {
        const auto& bow = ModalEngineParts::exciter (0);
        const auto& gut = ModalEngineParts::string (0);
        const auto& cello = ModalEngineParts::body (2);
        const auto reference = renderParts (bow, gut, cello);
        const auto copy = ModalParts::makePart (cello, {}, true);
        check (renderParts (bow, gut, copy->played) == reference, "modal parts: a copy with neutral handles plays as its part, sample for sample");
        auto edited = cello;
        for (auto& mode : edited.modes)
            mode.freq *= 1.3f;
        const auto shifted = ModalParts::makePart (edited, {}, true);
        check (differenceRms (renderParts (bow, gut, shifted->played), reference) > 0.05 * rmsOfVector (reference),
               "modal parts: an edited copy changes the sound");

        ModalEngine engine;
        engine.prepare (rate);
        ModalPart slot = cello;
        slot.revision = 1;
        engine.setParts (bow, gut, slot);
        engine.setParams (0.75f, 0.35f, 0.2f, 0.0f, 0.5f, 0.6f, 0.0f, 0.5f, 0.0f, false);
        engine.setNote (220.0);
        engine.trigger (0.8f, 0.37f);
        for (int i = 0; i < 2000; ++i)
            engine.process (0.0f, true);
        slot.modes.resize (3);
        slot.revision = 2;
        engine.setParts (bow, gut, slot);   // (the same address, a new revision)
        for (int i = 0; i < 2 * ModalEngine::blockSize; ++i)
            engine.process (0.0f, true);
        check (engine.bodyCount() == 3, "modal parts: a new revision at the same address is copied in (" + juce::String (engine.bodyCount()) + " body modes)");
    }

    // The patch: defaults, state round trip, undo, a swap of cards, and the audio thread's copy.
    {
        IlanaSynthAudioProcessor p;
        auto none = true;
        for (int osc = 0; osc < OscillatorIds::count; ++osc)
            none = none && p.getModalState (osc) == nullptr && ! p.isModalAdvanced (osc);
        check (none, "modal parts: a new patch has no edits and ADVANCED off");
        juce::MemoryBlock plain;
        p.getStateInformation (plain);
        check (! p.captureWholePatch().getChildWithName (ModalParts::stateTag).isValid(), "modal parts: a patch without edits saves no ModalEngine child");

        ModalParts::Handles h;
        h.tilt = -2.0f, h.ring = 1.5f, h.modes = 20;
        auto edited = ModalEngineParts::body (2);
        edited.modes[4].db += 6.0f;
        p.performEdit ("test edit", [&]
        {
            p.setModalPart (1, ModalParts::bodyA, ModalParts::makePart (edited, h, true));
            p.setModalPart (1, ModalParts::string, ModalParts::makePart (ModalEngineParts::string (3), {}, false));
            p.setModalAdvanced (1, true);
        });
        check (p.isModalAdvanced (1) && p.getModalState (1)->parts[ModalParts::bodyA] != nullptr, "modal parts: the edit is in");
        check (p.modalPartPlaying (1, ModalParts::bodyA).modes.size() == 20 && p.modalPartPlaying (1, ModalParts::bodyB).name == "Violin",
               "modal parts: an edited slot plays its copy, the others their menu's part");

        juce::MemoryBlock saved;
        p.getStateInformation (saved);
        IlanaSynthAudioProcessor q;
        q.setStateInformation (saved.getData(), (int) saved.getSize());
        const auto state = q.getModalState (1);
        const auto body = state != nullptr ? state->parts[ModalParts::bodyA] : nullptr;
        const auto string = state != nullptr ? state->parts[ModalParts::string] : nullptr;
        check (state != nullptr && state->advanced, "modal parts: ADVANCED comes back with the patch");
        check (body != nullptr && body->handles == h && body->isCopy && sameModes (body->edited, p.getModalState (1)->parts[ModalParts::bodyA]->edited, 1.0e-4, 0.006)
                   && body->displayName() == "Cello (copy)",
               "modal parts: an edited body comes back from the patch, handles and all (embedded)");
        check (body != nullptr && std::abs (body->played.levelDb - p.getModalState (1)->parts[ModalParts::bodyA]->played.levelDb) < 1.0e-5f,
               "modal parts: the patch keeps a copy's numbers exact (its level the same)");
        check (string != nullptr && ! string->isCopy && string->edited.name == "Bar", "modal parts: a string from a part file comes back by its name");
        check (q.getModalState (0) == nullptr, "modal parts: the other oscillators load none");

        // Undo puts the patch back as it was, redo brings the edit again.
        p.getUndoManager().undo();
        check (p.getModalState (1) == nullptr, "modal parts: undo takes the edit back");
        p.getUndoManager().redo();
        check (p.getModalState (1) != nullptr && p.getModalState (1)->parts[ModalParts::bodyA] != nullptr, "modal parts: redo brings it again");

        // Loading a patch without edits drops them.
        q.setStateInformation (plain.getData(), (int) plain.getSize());
        check (q.getModalState (1) == nullptr, "modal parts: a patch without edits loads none");

        // A card moved to another slot takes its edits with it.
        p.addOscillator (1);
        p.swapOscillators (0, 1);
        check (p.getModalState (0) != nullptr && p.getModalState (1) == nullptr, "modal parts: swapping two cards swaps their edits");
    }

    // The audio thread plays the copy: a held note on OSC 1 changes when its body is edited.
    {
        IlanaSynthAudioProcessor p;
        setUpPatch (p, 14, 0, 0, 2);
        const auto before = renderPatch (p, { { 0.0, { 57 } } }, 0.6);
        IlanaSynthAudioProcessor q;
        setUpPatch (q, 14, 0, 0, 2);
        auto edited = ModalEngineParts::body (2);
        for (auto& mode : edited.modes)
            mode.freq *= 1.5f;
        q.setModalPart (0, ModalParts::bodyA, ModalParts::makePart (edited, {}, true));
        const auto after = renderPatch (q, { { 0.0, { 57 } } }, 0.6);
        IlanaSynthAudioProcessor r;
        setUpPatch (r, 14, 0, 0, 2);
        r.setModalPart (0, ModalParts::bodyA, ModalParts::makePart (ModalEngineParts::body (2), {}, true));
        const auto copy = renderPatch (r, { { 0.0, { 57 } } }, 0.6);
        auto diff = 0.0, energy = 0.0, copyDiff = 0.0;
        for (int i = 0; i < before.getNumSamples(); ++i)
        {
            const auto a = (double) before.getSample (0, i);
            diff += std::pow (a - (double) after.getSample (0, i), 2.0);
            copyDiff += std::pow (a - (double) copy.getSample (0, i), 2.0);
            energy += a * a;
        }
        check (energy > 0.0 && diff > 0.01 * energy, "modal parts: the patch plays an edited body");
        check (copyDiff == 0.0, "modal parts: a patch playing an unedited copy sounds as its part, sample for sample");

        // Dropping the edits (a preset load, RESET) plays the built-in body again: the block's
        // parameters let go of the freed copy too. (Against the same steps without the edit.)
        const auto playThenReload = [&] (bool edit)
        {
            IlanaSynthAudioProcessor s;
            setUpPatch (s, 14, 0, 0, 2);
            if (edit)
                s.setModalPart (0, ModalParts::bodyA, ModalParts::makePart (edited, {}, true));
            renderPatch (s, { { 0.0, { 57 } } }, 0.2);
            setUpPatch (s, 14, 0, 0, 2);
            return std::make_pair (renderPatch (s, { { 0.0, { 57 } } }, 0.6), s.getModalState (0) == nullptr);
        };
        const auto [dropped, none] = playThenReload (true);
        const auto [plain, unused] = playThenReload (false);
        auto droppedDiff = 0.0;
        for (int i = 0; i < plain.getNumSamples(); ++i)
            droppedDiff += std::pow ((double) plain.getSample (0, i) - (double) dropped.getSample (0, i), 2.0);
        juce::ignoreUnused (unused);
        check (none && droppedDiff == 0.0, "modal parts: with the edits dropped the built-in body plays again, sample for sample ("
                                               + juce::String (droppedDiff / juce::jmax (1.0e-12, diff), 4) + " of the edit's difference)");
    }
}
