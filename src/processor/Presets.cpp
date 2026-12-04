#include "ProcessorInternal.h"
#include "Migrations.h"
#include "../SamplePaths.h"
#include "../SafeXml.h"

#include <cstring>
#include <map>
#include <set>

namespace
{
// The automatic timbre macro's name (see applyDefaultMacros): FM depth when
// OSC 2 already frequency-modulates OSC 1, the warp when OSC 1 is warped,
// else from OSC 1's mode.
juce::String defaultTimbreMacro (int osc1Mode, float fmAmount, bool osc2On, int osc1Warp)
{
    if (osc2On && fmAmount > 0.01f)
        return "FM";
    if (osc1Mode == 0 && osc1Warp > 0)
        return "WARP";
    return osc1Mode == 0 ? "MORPH" : (osc1Mode == 1 ? "DAMP" : "START");
}
} // namespace

juce::StringArray IlanaSynthAudioProcessor::getFactoryPresetNames() const
{
    juce::StringArray names;

    for (const auto& preset : Presets::getFactoryPresets())
        names.add (preset.name);

    return names;
}

juce::StringArray IlanaSynthAudioProcessor::getFactoryPresetCategories() const
{
    return Presets::getFactoryPresetCategories();
}

juce::Array<juce::File> IlanaSynthAudioProcessor::getUserPresetFiles() const
{
    juce::Array<juce::File> files;

    const auto directory = getUserPresetDirectory();

    if (directory.isDirectory())
    {
        // Recursive: imported DX7 banks sit in DX7/<bank>/.
        for (const auto& entry : juce::RangedDirectoryIterator (directory, true, "*.ilanapreset", juce::File::findFiles,
                                                              juce::File::FollowSymlinks::noCycles))
            files.add (entry.getFile());
    }

    files.sort();
    return files;
}

juce::StringArray IlanaSynthAudioProcessor::getFactoryMacroNames (int factoryIndex) const
{
    const auto& presets = Presets::getFactoryPresets();
    juce::StringArray result;
    for (int i = 0; i < 4; ++i)
        result.add ({});

    if (factoryIndex < 0 || factoryIndex >= (int) presets.size())
        return result;

    const auto& preset = presets[(size_t) factoryIndex];
    std::vector<std::pair<juce::String, float>> values;

    for (const auto& value : preset.values)
        values.push_back ({ juce::String (value.id), value.value });

    std::array<juce::String, 4> voiced;
    applyPresetVoicing (preset.name, values, voiced);

    for (size_t macro = 0; macro < 4; ++macro)
    {
        if (macro < preset.macroNames.size() && preset.macroNames[macro] != nullptr)
            result.set ((int) macro, preset.macroNames[macro]);

        if (voiced[macro].isNotEmpty())
            result.set ((int) macro, voiced[macro]);
    }

    // A preset with no macros of its own gets the automatic ones when loaded
    // (applyDefaultMacros): the same choices, read from the recipe's values
    // over the parameters' defaults instead of from a loaded patch. Keep the
    // two in step (the UI test compares them for every preset).
    if (factoryIndex > 0 && preset.macroNames.empty())
    {
        const auto value = [this, &values] (const juce::String& id)
        {
            for (const auto& entry : values)
                if (entry.first == id)
                    return entry.second;

            if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (apvts.getParameter (id)))
                return ranged->convertFrom0to1 (ranged->getDefaultValue());

            return 0.0f;
        };
        const auto changedFrom = [this, &values] (const juce::String& prefix)
        {
            for (const auto& entry : values)
                if (entry.first.startsWith (prefix))
                    if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (apvts.getParameter (entry.first)))
                        if (std::abs (entry.second - ranged->convertFrom0to1 (ranged->getDefaultValue())) > 0.0001f)
                            return true;

            return false;
        };

        auto anySlotAssigned = false, hasReverb = false, hasDelay = false;

        for (int slot = 1; slot <= numFxSlots; ++slot)
        {
            const auto type = value ("fx_slot" + juce::String (slot));
            anySlotAssigned = anySlotAssigned || type > 0.5f;
            hasReverb = hasReverb || (int) type == 13;
            hasDelay = hasDelay || (int) type == 9;
        }

        if (! anySlotAssigned)
        {
            hasReverb = changedFrom ("fx_reverb_");
            hasDelay = changedFrom ("fx_delay_") || changedFrom ("fx_taps_");
        }

        // (FM / DX7 is the wavetable engine: its timbre macro is a wavetable's.)
        const auto osc1Mode = OscMode::engineMode ((int) value ("osc1_mode"));
        const auto timbre = defaultTimbreMacro (osc1Mode, value ("fm_amount"), value ("osc2_on") > 0.5f,
                                                (int) value ("osc1_warp"));
        const juce::String defaults[4] {
            value ("f1_cutoff") > 6000.0f ? "DARKEN" : "BRIGHT",
            timbre,
            value ("f1_reso") > 0.5f ? "RESO" : "DRIVE",
            hasReverb || hasDelay ? "SPACE" : (value ("osc1_unison") > 1.5f ? "WIDTH" : "SWELL")
        };

        for (int macro = 0; macro < 4; ++macro)
            if (voiced[(size_t) macro].isEmpty())
                result.set (macro, defaults[macro]);
    }

    return result;
}

juce::StringArray IlanaSynthAudioProcessor::getAllPresetNames() const
{
    auto names = getFactoryPresetNames();

    for (const auto& file : getUserPresetFiles())
        names.add (file.getFileNameWithoutExtension());

    return names;
}

const IlanaSynthAudioProcessor::UserPresetMeta& IlanaSynthAudioProcessor::getUserPresetMeta (const juce::File& file) const
{
    const auto key = file.getFullPathName();
    const auto modified = file.getLastModificationTime().toMilliseconds();
    auto& entry = userPresetMetaCache[key.toStdString()];

    if (entry.modified != modified)
    {
        entry.modified = modified;
        entry.category = "User";
        entry.tags.clear();
        entry.author.clear();
        entry.comment.clear();

        // Only the root element's attributes are needed, but they don't fit
        // in the 8 KB that JUCE's outer-element-only read takes (the drawn
        // LFOs alone are longer), so the whole file is parsed (once per
        // change: the cache is keyed by the modification time).
        if (auto xml = SafeXml::parse (file); xml != nullptr && xml->hasTagName (apvts.state.getType().toString()))
        {
            const auto category = xml->getStringAttribute ("presetCategory").trim();

            if (category.isNotEmpty())
                entry.category = category;

            entry.tags = xml->getStringAttribute ("presetTags").trim();
            entry.author = xml->getStringAttribute ("presetAuthor").trim();
            entry.comment = xml->getStringAttribute ("presetComment").trim();

            // DX7 voices imported before the browser sorted them by sound.
            if (entry.category == "DX7")
                entry.category = Presets::Dx7Import::soundCategory (Presets::dx7VoiceName (file.getFileNameWithoutExtension()));
        }
    }

    return entry;
}

juce::StringArray IlanaSynthAudioProcessor::getAllPresetCategories() const
{
    auto categories = Presets::getFactoryBrowseCategories();

    for (const auto& file : getUserPresetFiles())
        categories.add (getUserPresetMeta (file).category);

    return categories;
}

juce::StringArray IlanaSynthAudioProcessor::getAllPresetTags() const
{
    juce::StringArray tags;

    for (const auto& preset : Presets::getFactoryPresets())
        tags.add (Presets::factoryTags (preset.name));

    for (const auto& file : getUserPresetFiles())
        tags.add (getUserPresetMeta (file).tags);

    return tags;
}

juce::StringArray IlanaSynthAudioProcessor::getAllPresetBanks() const
{
    juce::StringArray banks;

    for (const auto& preset : Presets::getFactoryPresets())
        banks.add (Presets::dx7BankOf (preset.name, preset.category));

    for (const auto& file : getUserPresetFiles())
    {
        const auto folder = file.getParentDirectory();
        banks.add (folder.getParentDirectory().getFileName() == "DX7" && folder.getParentDirectory().getParentDirectory()
                                                                             == getUserPresetDirectory()
                       ? folder.getFileName()
                       : (getUserPresetMeta (file).tags.contains ("DX7") ? juce::String ("Imported") : juce::String()));
    }

    return banks;
}

juce::Array<int> IlanaSynthAudioProcessor::getPresetRepeats() const
{
    // The factory DX7 voices only (288, worked out once): the same values
    // in the same order are the same patch, whatever the name.
    static const auto factory = []
    {
        const auto& presets = Presets::getFactoryPresets();
        juce::Array<int> repeats;
        std::map<std::string, int> first;

        for (size_t i = 0; i < presets.size(); ++i)
        {
            repeats.add (-1);

            if (presets[i].category == nullptr || std::strcmp (presets[i].category, "DX7") != 0)
                continue;

            std::string key;

            for (const auto& value : presets[i].values)
            {
                std::uint32_t bits = 0;
                std::memcpy (&bits, &value.value, sizeof (bits));
                key += value.id;
                key += '=' + std::to_string (bits) + ';';
            }

            if (const auto found = first.find (key); found != first.end())
                repeats.set ((int) i, found->second);
            else
                first[key] = (int) i;
        }

        return repeats;
    }();

    auto repeats = factory;

    for (int i = getUserPresetFiles().size(); --i >= 0;)
        repeats.add (-1);

    return repeats;
}

IlanaSynthAudioProcessor::PresetInfo IlanaSynthAudioProcessor::getPresetInfo (int index) const
{
    const auto& presets = Presets::getFactoryPresets();

    if (index < 0)
        return {};

    if (index < (int) presets.size())
    {
        const auto& preset = presets[(size_t) index];
        const auto bank = Presets::dx7BankOf (preset.name, preset.category);

        if (bank.isEmpty())
            return { "ilanaSynth", {} };

        return { bank.startsWithIgnoreCase ("Dexed") ? juce::String ("Dexed") : juce::String ("Yamaha DX7"),
                 "A DX7 voice from the " + bank + " bank, played by the FM engine on the Operator Env." };
    }

    const auto files = getUserPresetFiles();
    const auto userIndex = index - (int) presets.size();

    if (userIndex >= files.size())
        return {};

    const auto& meta = getUserPresetMeta (files[userIndex]);
    return { meta.author, meta.comment };
}

int IlanaSynthAudioProcessor::getNumAllPresets() const
{
    return (int) Presets::getFactoryPresets().size() + getUserPresetFiles().size();
}

bool IlanaSynthAudioProcessor::loadPresetByIndex (int index)
{
    ++dataEpoch; // what the editor draws changes
    const auto factoryCount = (int) Presets::getFactoryPresets().size();

    if (index < 0)
        return false;

    if (index < factoryCount)
    {
        loadFactoryPreset (index);
        return true;
    }

    const auto files = getUserPresetFiles();
    const auto userIndex = index - factoryCount;

    return userIndex < files.size() && loadPresetFromFile (files[userIndex]);
}

void IlanaSynthAudioProcessor::handleAsyncUpdate()
{
    if (const auto owner = asyncOwnerThread.load(); owner != nullptr && owner != juce::Thread::getCurrentThreadId())
        return; // a private renderer: its owner flushes (keepAsyncUpdatesOnThisThread)

    BuiltInTables::buildWanted(); // tables the audio thread asked for

    // Roadmap step 17: the FX patch follows the slots; the rack's plan
    // follows its routing, bypasses and solos (asked for by the audio thread).
    if (fxReconcileWanted.exchange (false))
    {
        reconcileFxPatch();
        syncReverbIrEngines(); // a slot that got its own engine loads the patch's IR
    }
    if (fxRackCompileWanted.exchange (false))
        compileFxRackPlan (fxRackSignature());
    freeRetiredFx (false);

    {
        std::shared_ptr<SampleData> audio;
        auto ready = false;
        {
            const juce::SpinLock::ScopedLockType lock (stateLock);
            std::swap (ready, bounceReady);
            audio = std::move (bounceResult);
        }
        if (ready && bounceGeneration != patchGeneration.load())
        {
            // Another patch was loaded while it rendered: its sample is for the old one.
            {
                const juce::SpinLock::ScopedLockType lock (stateLock);
                bounceMessage = "Patch changed, bounce discarded.";
            }
            bounceState = BounceState::Failed;
        }
        else if (ready)
        {
            juce::String message;
            const auto ok = applyBounce (pendingBounce, std::move (audio), message);
            {
                const juce::SpinLock::ScopedLockType lock (stateLock);
                bounceMessage = message;
            }
            bounceState = ok ? BounceState::Done : BounceState::Failed;
        }
    }

    const auto program = pendingProgramChange.exchange (-1);

    if (program >= 0)
    {
        const auto count = Presets::getFactoryPresets().size();

        if (count > 0)
        {
            // One undo step for the whole preset, as a load from the editor
            // (outside one its changes joined the edit before).
            const auto index = program % (int) count;
            beginEdit ("Load " + getFactoryPresetNames()[index]);
            loadFactoryPreset (index);
            endEdit();
        }
    }

    // Only the macros whose CC moved (all eight; the others keep their
    // values).
    if (macrosPending.exchange (false))
    {
        for (int i = 0; i < Mod::numMacros; ++i)
        {
            if (! macroPendingFlags[i].exchange (false))
                continue;

            if (auto* parameter = apvts.getParameter ("macro" + juce::String (i + 1)))
                applyCcOverride (parameter->getParameterIndex(), parameter->convertTo0to1 (pendingMacros[i].load()));
        }
    }

    if (ccPending.exchange (false))
    {
        for (size_t cc = 0; cc < ccParameter.size(); ++cc)
            if (ccValuePending[cc].exchange (false))
                applyCcOverride (pendingCcParameter[cc].load(), pendingCcValues[cc].load());
    }

    bool reloadSamples = false;
    bool reloadTables = false;
    std::array<bool, (size_t) numSampleOscs> clearSamples {};
    std::array<bool, (size_t) numUserSlots> clearTables {};

    setOversampling (wantedOversamplingFactor());

    {
        const juce::SpinLock::ScopedLockType lock (stateLock);
        reloadSamples = samplesReloadPending;
        samplesReloadPending = false;
        reloadTables = userTablesReloadPending;
        userTablesReloadPending = false;
        clearSamples = pendingSampleClear;
        pendingSampleClear = {};
        clearTables = pendingUserTableClear;
        pendingUserTableClear = {};
    }

    if (reloadSamples || clearSamples != std::array<bool, (size_t) numSampleOscs> {})
    {
        for (int i = 0; i < numSampleOscs; ++i)
        {
            juce::String path;

            {
                const juce::SpinLock::ScopedLockType lock (stateLock);
                path = pendingSamplePaths[(size_t) i];
                pendingSamplePaths[(size_t) i].clear();
            }

            if (clearSamples[(size_t) i])
            {
                setUserSample (i, nullptr, {});
                continue;
            }

            if (path.isEmpty())
                continue;

            // The path, or the same place under this home folder (a set saved on the other OS).
            const auto file = SamplePaths::findFile (path);
            if (file.existsAsFile() && file.getFullPathName() != path)
                retargetSampleOptions (i, file.getFullPathName()); // an edited zone map follows its file

            if (! file.existsAsFile() || ! loadUserSample (i, file))
            {
                // Missing or unreadable: the slot goes empty rather than keep the
                // previous patch's sample under this patch's path.
                setUserSample (i, nullptr, {});
                {
                    const juce::SpinLock::ScopedLockType lock (stateLock);
                    missingSamplePaths[(size_t) i] = path; // a save keeps the path
                    ++missingSamplesVersion;
                    tableNotice = (tableNotice.isEmpty() ? juce::String() : tableNotice + "\n")
                                  + "Sample not loaded (missing or unreadable): " + path;
                }
                ++tableNoticeVersion;
            }
        }
    }

    if (reloadTables || clearTables != std::array<bool, (size_t) numUserSlots> {})
    {
        for (int i = 0; i < numUserSlots; ++i)
        {
            juce::String path;
            auto mode = 0;

            {
                const juce::SpinLock::ScopedLockType lock (stateLock);
                path = pendingUserTablePaths[(size_t) i];
                mode = pendingUserTableModes[(size_t) i];
                pendingUserTablePaths[(size_t) i].clear();
            }

            if (clearTables[(size_t) i])
            {
                resetUserTableToDefault (i);
                continue;
            }

            if (path.isEmpty())
                continue;

            const auto file = SamplePaths::findFile (path);

            if (! file.existsAsFile() || ! loadUserWavetable (i, file, (Wavetable::LoadMode) juce::jlimit (0, 4, mode)))
            {
                // As for a sample: the slot goes back to its default table, not
                // the previous patch's, and the player is told.
                resetUserTableToDefault (i);
                {
                    const juce::SpinLock::ScopedLockType lock (stateLock);
                    missingTablePaths[(size_t) i] = path;
                    missingTableModes[i] = mode;
                    tableNotice = (tableNotice.isEmpty() ? juce::String() : tableNotice + "\n")
                                  + "Wavetable not loaded (missing or unreadable): " + path;
                }
                ++tableNoticeVersion;
            }
        }
    }
}

int IlanaSynthAudioProcessor::assignModSlot (int sourceIndex, int destination, float depth)
{
    for (int i = 0; i < Mod::maxSlots; ++i)
    {
        const auto slot = readModSlot (i);

        if (slot.source != Mod::Source::None || slot.destination != 0)
            continue;

        clearModSlot (i);
        setModSlotValue (i, "src", (float) sourceIndex);
        setModSlotValue (i, "dst", (float) destination);
        setModSlotValue (i, "amt", depth);
        return i;
    }

    return -1;
}

void IlanaSynthAudioProcessor::applyDefaultMacros (const std::array<bool, 4>& keep)
{
    using D = Mod::Destination;
    using Targets = std::vector<std::pair<int, float>>;

    const auto map = [this, &keep] (int macro, const char* name, const Targets& targets)
    {
        if (keep[(size_t) macro])
            return;

        setMacroName (macro, name);

        for (const auto& target : targets)
            assignModSlot ((int) Mod::Source::Macro1 + macro, target.first, target.second);
    };

    const auto on = [this] (const char* id) { return getParam (id) > 0.5f; };

    // 1: tone. Bright patches close down, dark ones open up.
    const auto bright = getParam ("f1_cutoff") > 6000.0f;
    map (0, bright ? "DARKEN" : "BRIGHT", { { (int) D::Filter1Cutoff, bright ? -0.5f : 0.4f } });

    // 2: timbre, from whatever the main oscillators are: FM depth, warp,
    // wavetable frame, string damping or sample start.
    // (FM / DX7 is the wavetable engine: it reads as a wavetable here.)
    const auto osc1Mode = OscMode::engineMode ((int) getParam ("osc1_mode"));
    const auto osc2Wave = on ("osc2_on") && OscMode::playsWavetable ((int) getParam ("osc2_mode"));
    const auto timbre = defaultTimbreMacro (osc1Mode, getParam ("fm_amount"), on ("osc2_on"), (int) getParam ("osc1_warp"));

    if (timbre == "FM")
    {
        map (1, "FM", { { (int) D::FmAmount, 0.3f } });
    }
    else if (timbre == "WARP")
    {
        map (1, "WARP", { { (int) D::Osc1Warp, 0.4f } });
    }
    else if (osc1Mode == 0)
    {
        Targets targets { { (int) D::Osc1Frame, 0.4f } };

        if (osc2Wave)
            targets.push_back ({ (int) D::Osc2Frame, 0.4f });

        map (1, "MORPH", targets);
    }
    else if (osc1Mode == 1)
    {
        map (1, "DAMP", { { Mod::destinationForParamId ("osc1_string_damp"), 0.3f } });
    }
    else
    {
        map (1, "START", { { (int) D::Osc1SampleStart, 0.3f } });
    }

    // 3: resonance on resonant patches, else drive into the filter.
    if (getParam ("f1_reso") > 0.5f)
        map (2, "RESO", { { (int) D::Filter1Reso, 0.3f } });
    else
        map (2, "DRIVE", { { (int) D::Filter1Drive, 0.5f } });

    // 4: space if the chain has reverb or delay, else width or swell.
    auto hasReverb = false, hasDelay = false;

    for (int slot = 1; slot <= numFxSlots; ++slot)
    {
        const auto type = (int) getParam (fxSlotIds[(size_t) slot - 1].type);
        hasReverb = hasReverb || type == 13;
        hasDelay = hasDelay || type == 9;
    }

    if (hasReverb || hasDelay)
    {
        Targets targets;

        if (hasReverb)
            targets.push_back ({ (int) D::FxReverbMix, 0.3f });

        if (hasDelay)
            targets.push_back ({ (int) D::FxDelayMix, 0.25f });

        map (3, "SPACE", targets);
    }
    else if (getParam ("osc1_unison") > 1.5f)
    {
        map (3, "WIDTH", { { (int) D::Osc1Detune, 0.3f }, { (int) D::Osc1Spread, 0.4f } });
    }
    else
    {
        map (3, "SWELL", { { (int) D::AmpAttack, 0.3f } });
    }
}

namespace
{
// ilana's own pack (PresetPackIlana.h): the defaults below leave it as she made it.
bool isIlanaPackPreset (const char* name)
{
    static const auto names = []
    {
        std::set<std::string> set;
        Presets::Library::addIlanaPresets ([&set] (const Presets::FactoryPreset& preset) { set.insert (preset.name); });
        return set;
    }();
    return name != nullptr && names.count (name) > 0;
}
} // namespace

// The mod wheel and aftertouch, on a factory preset that routes neither: one
// route each, picked by category, the way a player expects them to act
// there (most of the library ignored the wheel). Silent at wheel and
// pressure 0, so the preset sounds as written until they are touched. Init
// (an empty matrix by design), the DX7 voices (they already add vibrato)
// and ilana's own presets are left alone.
void IlanaSynthAudioProcessor::applyDefaultExpression (const char* presetName, const juce::String& category)
{
    using D = Mod::Destination;
    using S = Mod::Source;

    if (category == "DX7" || isIlanaPackPreset (presetName))
        return;

    auto wheel = false, pressure = false;
    std::array<bool, (size_t) numLfos> lfoUsed {};
    auto anyLfo = -1;

    for (int i = 0; i < Mod::maxSlots; ++i)
    {
        const auto slot = readModSlot (i);
        if (slot.source == S::None)
            continue;
        for (const auto source : { slot.source, slot.aux })
        {
            wheel = wheel || source == S::ModWheel;
            pressure = pressure || source == S::Aftertouch || source == S::Expression;
            auto lfo = Mod::lfoIndexFor (source);
            if (lfo < 0)
                lfo = Mod::lfoBIndexFor (source);
            if (juce::isPositiveAndBelow (lfo, numLfos))
            {
                lfoUsed[(size_t) lfo] = true;
                if (anyLfo < 0 && source == slot.source && slot.destination != 0)
                    anyLfo = lfo;
            }
        }
    }

    pressure = pressure || getParam ("mpe_mode") > 0.5f;
    if (wheel && pressure)
        return;

    const auto route = [this] (S source, int destination, float depth, S via = S::None)
    {
        const auto slot = assignModSlot ((int) source, destination, depth);
        if (slot >= 0 && via != S::None)
            setModSlotValue (slot, "aux", (float) (int) via);
    };

    // Brightness: open a closed filter, close an open one.
    const auto cutoff = (int) D::Filter1Cutoff;
    const auto closed = getParam ("f1_cutoff") < 8000.0f;
    const auto bright = [&] (S source, float open, float close) { route (source, cutoff, closed ? open : close); };

    if (category == "Lead")
    {
        // Vibrato, on an LFO of its own (one the preset leaves unused and at
        // its default shape), on every playing oscillator.
        auto lfo = -1;
        for (int k = numLfos; k-- > 0;)
            if (! lfoUsed[(size_t) k] && (int) getParam (lfoIds[(size_t) k].shape) == 0)
            {
                lfo = k;
                break;
            }

        if (! wheel && lfo >= 0)
        {
            const auto prefix = "lfo" + juce::String (lfo + 1);
            const std::pair<const char*, float> settings[] { { "_rate", 5.2f }, { "_sync", 0.0f }, { "_retrig", 0.0f } };
            for (const auto& [field, value] : settings)
                if (auto* parameter = apvts.getParameter (prefix + field))
                    parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));

            const std::pair<const char*, D> pitches[] { { "osc1_on", D::Osc1Pitch }, { "osc2_on", D::Osc2Pitch },
                                                        { "sub_on", D::SubPitch },   { "osc4_on", D::Osc4Pitch },
                                                        { "osc5_on", D::Osc5Pitch }, { "osc6_on", D::Osc6Pitch } };
            for (const auto& [on, destination] : pitches)
                if (getParam (on) > 0.5f)
                    route (Mod::lfoSourceFor (lfo), (int) destination, 0.012f, S::ModWheel);
        }

        if (! pressure && closed)
            route (S::Aftertouch, cutoff, 0.25f);
        return;
    }

    if (category == "Pad" || category == "Chords")
    {
        if (! wheel)
            bright (S::ModWheel, 0.3f, -0.35f);
        if (! pressure && closed)
            route (S::Aftertouch, cutoff, 0.2f);
        return;
    }

    if (wheel)
        return;

    if (category == "Pluck" || category == "Keys" || category == "Arp")
    {
        const auto fm = getParam ("fm_amount");
        if (fm > 0.01f && fm < 0.8f)
            route (S::ModWheel, (int) D::FmAmount, 0.3f);
        else
            bright (S::ModWheel, 0.3f, -0.35f);
    }
    else if (category == "Bass")
    {
        route (S::ModWheel, (int) D::Filter1Drive, 0.5f);
        if (closed)
            route (S::ModWheel, cutoff, 0.2f);
    }
    else if (category == "Drone")
    {
        // Motion: the wheel speeds up an LFO the drone already moves with.
        if (anyLfo >= 0)
            route (S::ModWheel, (int) Mod::lfoRateDestinationFor (anyLfo), 0.3f);
        else
            bright (S::ModWheel, 0.3f, -0.35f);
    }
}

// Velocity brightens a hard hit on plucks, keys, basses and leads that had
// no velocity on their timbre (more than half the library only got louder).
// A steep curve keeps it out of the way at ordinary velocities: up to 1.5
// octaves of cutoff at 127, about 0.2 at 100, next to nothing below 90.
// Only where FILTER 1 is closed enough for that to be heard; the same
// presets as applyDefaultExpression are left alone.
void IlanaSynthAudioProcessor::applyDefaultVelocity (const char* presetName, const juce::String& category)
{
    using S = Mod::Source;

    if (! (category == "Pluck" || category == "Keys" || category == "Bass" || category == "Lead") || isIlanaPackPreset (presetName))
        return;
    if (getParam ("filter_velocity") > 0.0f)
        return;
    for (int i = 0; i < Mod::maxSlots; ++i)
    {
        const auto slot = readModSlot (i);
        if (slot.source == S::Velocity || slot.aux == S::Velocity)
            return;
    }

    // Low passes only: a comb, formant or band pass would move in pitch or
    // vowel, not brightness. An open filter: the FM depth instead, if any.
    static const std::set<int> lowPasses { 0, 4, 6, 7, 13, 14, 15, 18, 25, 26, 29, 32, 33, 34, 35, 37 };
    const auto filter = getParam ("f1_cutoff") < 8000.0f && getParam ("f1_reso") <= 0.8f
                        && lowPasses.count ((int) getParam ("f1_type")) > 0;
    const auto fm = getParam ("fm_amount");
    auto slot = -1;
    if (filter)
        slot = assignModSlot ((int) S::Velocity, (int) Mod::Destination::Filter1Cutoff, 0.25f);
    else if (getParam ("osc2_on") > 0.5f && fm > 0.01f && fm < 0.8f)
        slot = assignModSlot ((int) S::Velocity, (int) Mod::Destination::FmAmount, 0.25f);
    if (slot >= 0)
        setModSlotValue (slot, "curve", 1.0f);
}

namespace
{
// The voicing table's lines, parsed once (or ILANA_PRESET_VOICING's file,
// re-read on every load so a renderer can iterate without a rebuild).
struct VoicingLine
{
    juce::String name;
    std::vector<std::pair<juce::String, float>> set;
    std::vector<std::pair<juce::String, float>> add; // id+=value: added to the recipe's value
    struct Macro
    {
        int index = 0;
        juce::String name;
        std::vector<std::pair<int, float>> targets;
    };
    std::vector<Macro> macros;
};

int voicingDestination (const juce::String& target)
{
    if (const auto d = Mod::destinationForParamId (target); d > 0)
        return d;
    static const auto names = Mod::getDestinationNames();
    return juce::jmax (0, names.indexOf (target, true));
}

std::vector<VoicingLine> parseVoicing (const juce::String& text)
{
    std::vector<VoicingLine> lines;
    for (auto raw : juce::StringArray::fromLines (text))
    {
        raw = raw.trim();
        if (raw.isEmpty() || raw.startsWith ("#"))
            continue;

        const auto parts = juce::StringArray::fromTokens (raw, "|", "");
        VoicingLine line;
        line.name = parts[0].trim();

        for (const auto& token : juce::StringArray::fromTokens (parts[1], " \t", ""))
        {
            const auto id = token.upToFirstOccurrenceOf ("=", false, false).trim();
            const auto value = token.fromFirstOccurrenceOf ("=", false, false).trim();
            if (id.isEmpty())
                continue;
            if (id == "fx")
            {
                const auto types = juce::StringArray::fromTokens (value, ",", "");
                for (int slot = 0; slot < IlanaSynthAudioProcessor::numFxSlots; ++slot)
                    line.set.push_back ({ "fx_slot" + juce::String (slot + 1), slot < types.size() ? types[slot].getFloatValue() : 0.0f });
            }
            else if (id.endsWithChar ('+'))
            {
                line.add.push_back ({ id.dropLastCharacters (1), value.getFloatValue() });
            }
            else
            {
                line.set.push_back ({ id, value.getFloatValue() });
            }
        }

        for (const auto& text : juce::StringArray::fromTokens (parts[2], ";", ""))
        {
            const auto head = text.upToFirstOccurrenceOf (":", false, false).trim();
            if (! head.startsWithChar ('m') || ! head.containsChar ('='))
                continue;
            VoicingLine::Macro macro;
            macro.index = head.substring (1).upToFirstOccurrenceOf ("=", false, false).getIntValue();
            macro.name = head.fromFirstOccurrenceOf ("=", false, false).trim();
            for (auto target : juce::StringArray::fromTokens (text.fromFirstOccurrenceOf (":", false, false), ",", ""))
            {
                target = target.trim();
                const auto split = target.lastIndexOfChar (' ');
                if (split <= 0)
                    continue;
                if (const auto d = voicingDestination (target.substring (0, split).trim()); d > 0)
                    macro.targets.push_back ({ d, target.substring (split + 1).getFloatValue() });
                else
                    DBG ("voicing: unknown macro target " << target);
            }
            if (macro.index >= 1 && macro.index <= 4)
                line.macros.push_back (macro);
        }

        lines.push_back (line);
    }
    return lines;
}

const VoicingLine* findVoicing (const char* presetName)
{
    static const auto builtIn = parseVoicing (Presets::getVoicingText());
    static std::vector<VoicingLine> fromFile;

    const auto* table = &builtIn;
    if (const auto path = juce::SystemStats::getEnvironmentVariable ("ILANA_PRESET_VOICING", ""); path.isNotEmpty())
    {
        fromFile = parseVoicing (juce::File (path).loadFileAsString());
        table = &fromFile;
    }

    for (const auto& line : *table)
        if (line.name == presetName)
            return &line;
    return nullptr;
}
} // namespace

void IlanaSynthAudioProcessor::applyPresetVoicing (const char* presetName, std::vector<std::pair<juce::String, float>>& values,
                                                   std::array<juce::String, 4>& macroNames)
{
    if (presetName == nullptr || ! presetVoicingEnabled)
        return;
    const auto* line = findVoicing (presetName);
    if (line == nullptr)
        return;

    const auto find = [&values] (const juce::String& id) -> std::pair<juce::String, float>*
    {
        for (auto& entry : values)
            if (entry.first == id)
                return &entry;
        return nullptr;
    };
    const auto put = [&] (const juce::String& id, float value)
    {
        if (auto* entry = find (id))
            entry->second = value;
        else
            values.push_back ({ id, value });
    };

    for (const auto& [id, value] : line->set)
        put (id, value);

    for (const auto& [id, value] : line->add)
    {
        if (auto* entry = find (id))
            entry->second += value;
        else
            values.push_back ({ id, value }); // the recipe left it at its default: 0 for the ids += is for
    }

    for (const auto& macro : line->macros)
    {
        const auto source = (float) Mod::macroSourceFor (macro.index - 1);
        std::vector<int> free;
        for (int slot = 1; slot <= Mod::maxSlots; ++slot)
        {
            const auto p = "mod" + juce::String (slot);
            // (put() can grow values and move it, so src is not read after one.)
            auto* src = find (p + "_src");
            auto isFree = src == nullptr || juce::roundToInt (src->second) == 0;
            if (src != nullptr && juce::roundToInt (src->second) == juce::roundToInt (source))
            {
                src->second = 0.0f;
                isFree = true;
                put (p + "_dst", 0.0f);
                put (p + "_amt", 0.0f);
                put (p + "_curve", 0.0f);
                put (p + "_aux", 0.0f);
            }
            if (isFree)
                free.push_back (slot);
        }

        macroNames[(size_t) macro.index - 1] = macro.name;
        for (size_t i = 0; i < macro.targets.size() && i < free.size(); ++i)
        {
            const auto p = "mod" + juce::String (free[i]);
            put (p + "_src", source);
            put (p + "_dst", (float) macro.targets[i].first);
            put (p + "_amt", macro.targets[i].second);
        }
    }
}

// Playability the way ilana sets it in her own presets (2026-10-13: "be
// mindful of things like portamento time"). Portamento: never on polyphonic
// patches (a chord's notes slid in from the last chord), and on mono ones
// only between overlapping notes and only a touch of it. Basses and leads
// speak at once and stop when let go: an amp attack of at most 20 ms (bass)
// or 80 ms (lead), a release of at most 0.6 s or 0.8 s; a slow swell made
// fast lines vanish. The presets named for their slide or their bow keep them
// (the Modal Bowed presets too: the bow's own let-go is the release).
static void applyPlayStyle (const char* presetName, const juce::String& category,
                            std::vector<std::pair<juce::String, float>>& values)
{
    static const juce::StringArray slides { "Theremin", "Legato Glide Lead", "Slide Fiddle", "Rubber Mono", "Stick-Slip Growl",
                                        "Modal Violin", "Modal Viola", "Modal Cello",
                                        // (the modal pack's bowed and ringing ones: the bow's let-go or the body's ring is the tail)
                                        "Modal Double Bass", "Fuzz Cello" };
    const auto exempt = slides.contains (presetName);

    if (! exempt && (category == "Bass" || category == "Lead"))
    {
        const auto bass = category == "Bass";
        for (auto& entry : values)
        {
            if (entry.first == "amp_attack")
                entry.second = juce::jmin (entry.second, bass ? 0.02f : 0.08f);
            else if (entry.first == "amp_release")
                entry.second = juce::jmin (entry.second, bass ? 0.6f : 0.8f);
        }
    }

    std::pair<juce::String, float>* glide = nullptr;
    auto poly = true;
    for (auto& entry : values)
    {
        if (entry.first == "glide")
            glide = &entry;
        else if (entry.first == "voice_mode")
            poly = juce::roundToInt (entry.second) == 0;
    }
    if (glide == nullptr || glide->second <= 0.0f)
        return;

    if (poly)
    {
        glide->second = 0.0f;
        return;
    }

    if (! exempt)
        glide->second = juce::jmin (glide->second, 0.015f);

    for (auto& entry : values)
        if (entry.first == "glide_legato")
        {
            entry.second = 1.0f;
            return;
        }
    values.push_back ({ "glide_legato", 1.0f });
}

void IlanaSynthAudioProcessor::applyPresetTrims (const char* presetName, const juce::String& category,
                                                  std::vector<std::pair<juce::String, float>>& values)
{
    if (presetName == nullptr || juce::SystemStats::getEnvironmentVariable ("ILANA_NO_TRIMS", "").isNotEmpty())
        return;

    // Leads had far too much glide (the owner's A/B listening, 2026-09-30):
    // a third of what their recipes set.
    if (category == "Lead")
        for (auto& entry : values)
            if (entry.first == "glide")
                entry.second /= 3.0f;

    applyPlayStyle (presetName, category, values);

    const Presets::Trim* trim = nullptr;
    for (const auto& candidate : Presets::getTrims())
        if (std::strcmp (candidate.name, presetName) == 0)
            trim = &candidate;
    if (trim == nullptr)
        return;

    const auto find = [&values] (const juce::String& id) -> std::pair<juce::String, float>*
    {
        for (auto& entry : values)
            if (entry.first == id)
                return &entry;
        return nullptr;
    };

    if (trim->levelDb != 0.0f)
    {
        auto* master = find ("master");
        const auto base = master != nullptr ? master->second : -6.0f; // the parameter's default
        const auto level = juce::jlimit (-60.0f, 12.0f, base + trim->levelDb);
        if (master != nullptr)
            master->second = level;
        else
            values.push_back ({ "master", level });

        // MASTER stops at +12 dB; what is left goes to the soft clip's gain,
        // which comes straight after it (a trim used to vanish there).
        const auto* clip = find ("master_clip");
        if (base + trim->levelDb > 12.0f && (clip == nullptr || clip->second > 0.5f))
        {
            const auto rest = base + trim->levelDb - 12.0f;
            if (auto* gain = find ("master_clip_gain"))
                gain->second = juce::jlimit (0.0f, 24.0f, gain->second + rest);
            else
                values.push_back ({ "master_clip_gain", juce::jlimit (0.0f, 24.0f, rest) });
        }
    }

    for (int slot = 1; slot <= Mod::maxSlots; ++slot)
    {
        const auto* source = find ("mod" + juce::String (slot) + "_src");
        if (source == nullptr)
            continue;
        const auto macro = Mod::macroIndexFor ((Mod::Source) juce::roundToInt (source->second));
        if (macro < 0 || macro >= 4 || trim->macroScale[macro] == 1.0f)
            continue;
        if (auto* amount = find ("mod" + juce::String (slot) + "_amt"))
            amount->second = juce::jlimit (-1.0f, 1.0f, amount->second * trim->macroScale[macro]);
    }
}

// The preset's level (its MASTER after the trims) goes to output_trim and
// MASTER to 0 dB, so the knob reads the same on every factory preset and the
// sum (what the output hears) is unchanged.
void IlanaSynthAudioProcessor::moveLevelToTrim (std::vector<std::pair<juce::String, float>>& values)
{
    auto level = -6.0f; // MASTER's default
    for (auto it = values.begin(); it != values.end();)
    {
        if (it->first == "master" || it->first == "output_trim")
        {
            if (it->first == "master")
                level = it->second;
            it = values.erase (it);
        }
        else
            ++it;
    }
    values.push_back ({ "master", 0.0f });
    values.push_back ({ "output_trim", level });
}

void IlanaSynthAudioProcessor::loadFactoryPreset (int index)
{
    const auto& presets = Presets::getFactoryPresets();

    // (A wrong index loads nothing, so it must not cut the sound either.)
    if (index < 0 || index >= (int) presets.size())
        return;

    const PatchLoadGate loadGate (*this);
    ++dataEpoch; // what the editor draws changes
    liveRetrigger = true;
    patchCut = true;

    ++patchGeneration; // a bounce still rendering belongs to the patch that started it

    // One of ilana's own presets: her file's state, loaded as the file loads.
    if (const auto* saved = presets[(size_t) index].savedState)
    {
        if (const auto xml = SafeXml::parse (juce::String::fromUTF8 (saved)))
        {
            // Learned MIDI CCs stay as they are over a factory preset, as
            // over the other factory presets (her file's map cleared them).
            const auto learned = getParamCcMapText();
            applyFullState (juce::ValueTree::fromXml (*xml));
            setParamCcMapText (learned);
            loadedPresetFile = juce::File();
            setCurrentPresetName (presets[(size_t) index].name);
            return;
        }
        jassertfalse;
    }

    loadedPresetFile = juce::File();
    setCurrentPresetName (presets[(size_t) index].name);
    setPresetMeta (presets[(size_t) index].browseCategory != nullptr ? juce::String (presets[(size_t) index].browseCategory)
                                                                     : getFactoryPresetCategories()[index],
                   Presets::factoryTags (presets[(size_t) index].name));
    {
        const auto info = getPresetInfo (index);
        setPresetInfo (info.author, info.comment);
    }

    for (int macro = 0; macro < Mod::numMacros; ++macro)
    {
        const auto& names = presets[(size_t) index].macroNames;
        setMacroName (macro, macro < (int) names.size() ? juce::String (names[(size_t) macro]) : juce::String());
    }

    for (int lfo = 0; lfo < numLfos; ++lfo)
    {
        const auto& curves = presets[(size_t) index].lfoCurves;
        const auto* text = lfo < (int) curves.size() ? curves[(size_t) lfo] : nullptr;
        setLfoCurve (lfo, text != nullptr ? LfoCurve::fromString (text) : LfoCurve::preset (0));
    }
    resetAllModRemaps();

    // A factory preset has no IR file (its IR reverb plays dry until one is loaded).
    setReverbIrPath ({});

    // A factory preset has no colour coding: every section in its default colour.
    for (int key = 0; key < SectionColours::count; ++key)
        if (getSectionColour (key) != 0)
            setSectionColour (key, 0);

    // Back to three of each module (Init: two oscillators); anything the
    // preset turns on or routes still shows because it is in use.
    for (auto& mask : revealMasks)
        mask.store (defaultRevealMask);
    if (juce::String (presets[(size_t) index].name) == "Init")
        revealMasks[(size_t) Module::Oscillator].store (newPatchOscRevealMask);
    ++revealVersion;

    // The rest of the per-patch state a factory preset doesn't carry goes
    // back to its default too, as applyFullState does for a state without it:
    // macro CCs, drawn LFO shapes, clips, loaded samples and user tables.
    for (int macro = 0; macro < Mod::numMacros; ++macro)
        macroCc[macro].store (20 + macro);

    if (clipState.hasAny())
        clipState.reset();

    // K3: no Modal Engine edits (every part the menus' built-in one, ADVANCED off).
    for (int osc = 0; osc < OscillatorIds::count; ++osc)
        setModalState (osc, nullptr);

    setFxPatch ({}); // no effect instances, no patcher graph
    resetFxChainBank(); // one chain, CHAIN 1 showing

    for (int lfo = 0; lfo < numLfos; ++lfo)
        for (int i = 0; i < lfoDrawSteps; ++i)
            setLfoCustomPoint (lfo, i, (float) std::sin (juce::MathConstants<double>::twoPi * (double) i / (double) lfoDrawSteps));

    {
        // Cleared now, not queued: a queued clear outlived by a later load of
        // the same path would wipe that load's sample (and an undo step
        // taken right after this load would see the slots still full).
        // (A file the player dropped that is still decoding is dropped too.)
        cancelBackgroundSampleLoads();
        for (int i = 0; i < numSampleOscs; ++i)
        {
            auto occupied = false;
            {
                const juce::SpinLock::ScopedLockType lock (stateLock);
                occupied = samplePaths[(size_t) i].isNotEmpty() || embeddedSamples[(size_t) i] != nullptr;
                pendingSamplePaths[(size_t) i].clear();
                pendingSampleClear[(size_t) i] = false;
                missingSamplePaths[(size_t) i].clear();
            }

            if (occupied)
                setUserSample (i, nullptr, {});
        }

        {
            const juce::SpinLock::ScopedLockType lock (stateLock);

            for (int i = 0; i < numUserSlots; ++i)
            {
                pendingUserTablePaths[(size_t) i].clear();
                pendingUserTableClear[(size_t) i] = false;
                missingTablePaths[(size_t) i].clear();
            }
        }

        // Edited patch tables (a loaded file is one) go back to their defaults too.
        for (int i = 0; i < numUserSlots; ++i)
            if (isUserSlotEdited (i))
                resetUserTableToDefault (i);
    }

    // A loaded Scala tuning stays through preset browsing (factory presets
    // carry none): tuning_on keeps its value across the reset to defaults.
    const auto tuningWasOn = getParam (tuningOnRef) > 0.5f;

    // The preset's values over the defaults, worked out first and then set
    // once each, and only where they change: every set reaches the host, and
    // Live took seconds per click over the ~2,200 a reset-then-apply sent.
    // (Bounce renderers above build their own processor and are unaffected.)
    std::vector<float> targets;
    targets.reserve ((size_t) getParameters().size());
    for (auto* parameter : getParameters())
        targets.push_back (parameter->getDefaultValue());

    if (tuningWasOn)
        if (auto* parameter = apvts.getParameter ("tuning_on"))
            targets[(size_t) parameter->getParameterIndex()] = 1.0f;

    // The engine and controller settings in the gear menu (MPE, Multi-core,
    // Quality, Oversampling) read as preferences, so a factory preset keeps
    // their current values unless it sets them itself (the loop below does).
    // A fresh processor holds the defaults, so fingerprints are unaffected.
    for (const auto* id : { "mpe_mode", "multi_core", "quality", "oversampling", "os_factor" })
        if (auto* parameter = apvts.getParameter (id))
            targets[(size_t) parameter->getParameterIndex()] = parameter->getValue();

    // The original 80 presets predate the separate sub; move them over.
    std::vector<std::pair<juce::String, float>> values;

    for (const auto& value : presets[(size_t) index].values)
        values.push_back ({ juce::String (value.id), value.value });

    // OSC 2's FINE defaulted to -7 ct until 2026-10-22 (now 0, ilana: "why is osc 2 -7 ct by default"); the factory
    // presets written against the old default keep it, so they sound as they did. Init takes the new 0.
    if (juce::String (presets[(size_t) index].name) != "Init"
        && std::none_of (values.begin(), values.end(), [] (const auto& entry) { return entry.first == "osc2_fine"; }))
        values.push_back ({ "osc2_fine", -7.0f });

    if (presets[(size_t) index].category == nullptr)
        Migrations::runFactory (values, Migrations::FactoryStage::legacyRecipes);

    std::array<juce::String, 4> voicedMacroNames;
    applyPresetVoicing (presets[(size_t) index].name, values, voicedMacroNames);
    for (int macro = 0; macro < 4; ++macro)
        if (voicedMacroNames[(size_t) macro].isNotEmpty())
            setMacroName (macro, voicedMacroNames[(size_t) macro]);

    applyPresetTrims (presets[(size_t) index].name, getFactoryPresetCategories()[index], values);
    moveLevelToTrim (values);

    // The migrations for every recipe (Migrations::table, in order): the
    // recipes were written for the old string knob scales, ENV AMOUNT, TENSION
    // and WARP ENV knobs, the boards' old MIX, the old operator modes, GLIDE
    // units and body levels, and before Grain Position.
    Migrations::runFactory (values, Migrations::FactoryStage::afterTrims);

    for (const auto& value : values)
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (apvts.getParameter (value.first)))
            targets[(size_t) ranged->getParameterIndex()] = ranged->convertTo0to1 (value.second);

    for (auto* parameter : getParameters())
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (parameter))
        {
            const auto target = targets[(size_t) ranged->getParameterIndex()];
            if (ranged->getValue() != target)
                ranged->setValueNotifyingHost (target);
        }

    const auto applyValues = [this, &values]
    {
        for (const auto& value : values)
            if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (apvts.getParameter (value.first)))
                ranged->setValueNotifyingHost (ranged->convertTo0to1 (value.second));
    };

    // M10: resampled presets render their bounces now (synchronously, so a
    // preset sounds the same the moment it is loaded), then their own
    // settings go back on top of what the bounce set.
    if (! presets[(size_t) index].bounces.empty())
    {
        const auto names = getFactoryPresetNames();
        for (const auto& recipe : presets[(size_t) index].bounces)
        {
            const auto source = names.indexOf (juce::String (recipe.source));
            if (source < 0 || source == index)
                continue;
            // On the heap: a processor is too big for a stack frame (MSVC's
            // 1 MB stack overflowed at loadFactoryPreset's entry).
            auto renderer = std::make_unique<IlanaSynthAudioProcessor>();
            renderer->keepAsyncUpdatesOnThisThread();
            renderer->loadFactoryPreset (source);
            renderer->flushAsyncUpdates();
            BounceRequest request;
            request.targetOsc = juce::jlimit (0, OscillatorIds::count - 1, recipe.osc - 1);
            request.toTable = recipe.toTable;
            request.withFx = recipe.withFx;
            request.muteOthers = false;
            request.note = recipe.note;
            request.holdSeconds = recipe.hold;
            request.tailSeconds = recipe.tail;
            juce::String message;
            applyBounce (request, renderBounce (renderer->buildFullState(), request), message);
        }
        applyValues();
    }

    // Presets written before the rack had slots only enabled modules; if this
    // preset never assigns a slot, restore the classic chain so its effects
    // keep working.
    auto anySlotAssigned = false;

    for (int slot = 1; slot <= numFxSlots; ++slot)
        if (getParam (("fx_slot" + juce::String (slot)).toRawUTF8()) > 0.5f)
            anySlotAssigned = true;

    if (! anySlotAssigned)
    {
        const auto moduleConfigured = [this] (const juce::String& prefix)
        {
            const auto state = apvts.copyState();

            for (int i = 0; i < state.getNumChildren(); ++i)
            {
                const auto id = state.getChild (i).getProperty ("id").toString();

                if (! id.startsWith (prefix))
                    continue;

                if (auto* parameter = apvts.getParameter (id))
                {
                    if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (parameter))
                    {
                        const auto current = apvts.getRawParameterValue (id)->load();
                        const auto defaultValue = ranged->convertFrom0to1 (ranged->getDefaultValue());

                        if (std::abs (current - defaultValue) > 0.0001f)
                            return true;
                    }
                }
            }

            return false;
        };

        const std::pair<const char*, int> legacyModules[] {
            { "fx_drive_", 2 }, { "fx_fold", 2 }, { "fx_crush_", 3 }, { "fx_comb_", 5 },
            { "fx_phaser_", 6 }, { "fx_chorus_", 7 }, { "fx_delay_", 9 }, { "fx_taps_", 9 },
            { "fx_stutter_", 10 }, { "fx_smear_", 11 }, { "fx_freeze_", 12 }, { "fx_reverb_", 13 }
        };

        auto nextSlot = 1;
        bool assignedTypes[64] {};

        for (const auto& module : legacyModules)
        {
            if (nextSlot > numFxSlots)
                break;

            if (module.second < 64 && assignedTypes[module.second])
                continue;

            if (moduleConfigured (module.first))
            {
                if (auto* parameter = apvts.getParameter ("fx_slot" + juce::String (nextSlot)))
                    parameter->setValueNotifyingHost (parameter->convertTo0to1 ((float) module.second));

                if (module.second < 64)
                    assignedTypes[module.second] = true;

                ++nextSlot;
            }
        }
    }

    // Auto-mapped presets get the defaults, except on macros the voicing wired
    // (those keep their own name and routing, not the default's on top).
    if (index > 0 && presets[(size_t) index].macroNames.empty())
    {
        std::array<bool, 4> keep {};
        for (size_t macro = 0; macro < 4; ++macro)
            keep[macro] = voicedMacroNames[macro].isNotEmpty();
        applyDefaultMacros (keep);
    }

    if (index > 0)
    {
        const auto category = getFactoryPresetCategories()[index];
        applyDefaultExpression (presets[(size_t) index].name, category);
        applyDefaultVelocity (presets[(size_t) index].name, category);
    }

    // A recipe, its voicing and the default macros can each route the same
    // source to the same knob: one row each in the matrix. They load as one
    // row with the depths added (the same sound; review 6, S5-9).
    mergeDuplicateModSlots();

    // Every amount above (recipe, voicing, default macros) was written when
    // 100 % moved a cutoff 6 octaves, an LFO's rate 4...: scaled to the
    // knob-wide ranges, the preset sounds the same. (Before the MSEG move,
    // which converts an MSEG rate route's amount itself.)
    migrateModDepthRanges();

    // An old MSEG module becomes an LFO drawn the same (UI review 9, I9-2).
    moveLegacyMsegToLfo();

    // A route with no source does nothing (Mod::Slot::isActive) but the
    // matrix listed it as a switched-on "None >" row: 74 voicing lines clear
    // modN_src and leave the rest of the slot. Cleared last, after every step
    // above that picks a free slot, so no route moves to another slot and the
    // preset sounds bit for bit as before (UI review 31, item 5).
    if (clearSourcelessRoutes)
        for (int i = 0; i < Mod::maxSlots; ++i)
            if (const auto slot = readModSlot (i); slot.source == Mod::Source::None && slot.destination != 0)
                clearModSlot (i);

    updateExciterLevelMatch (0);
    preloadAirwindowsForPatch();
}

bool IlanaSynthAudioProcessor::writePresetCopy (const juce::File& file)
{
    const auto state = buildFullState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());
    return xml != nullptr && xml->writeTo (file);
}

bool IlanaSynthAudioProcessor::savePresetToFile (const juce::File& file)
{
    if (! writePresetCopy (file))
        return false;

    setCurrentPresetName (file.getFileNameWithoutExtension());
    loadedPresetFile = file;
    return true;
}

bool IlanaSynthAudioProcessor::loadPresetFromFile (const juce::File& file)
{
    ++dataEpoch; // what the editor draws changes
    std::unique_ptr<juce::XmlElement> xml (SafeXml::parse (file));

    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType()))
        return false;

    applyFullState (juce::ValueTree::fromXml (*xml));
    setCurrentPresetName (file.getFileNameWithoutExtension());
    loadedPresetFile = file;
    return true;
}
