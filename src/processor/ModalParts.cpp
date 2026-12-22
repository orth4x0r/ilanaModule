#include "ModalParts.h"

#include <algorithm>
#include <atomic>
#include <cmath>

// K3: the Modal Engine's edited parts and their files (ModalParts.h).

namespace ModalParts
{
namespace
{
std::atomic<std::uint32_t> revisions { 0 };

std::uint32_t nextRevision() { return revisions.fetch_add (1, std::memory_order_relaxed) + 1; }

constexpr int maxModes = ModalPart::maxModes;

// Each mode's own fixed offset for SPREAD, -1..1 (the same every time: a patch sounds the same).
float spreadOffset (int index)
{
    const auto x = std::sin ((double) (index + 1) * 12.9898) * 43758.5453;
    return (float) (2.0 * (x - std::floor (x)) - 1.0);
}

double lowestOf (const ModalPart& part) { return part.modes.empty() ? 1.0 : std::max (1.0e-6, (double) part.modes.front().freq); }

// The kept modes: the lowest `modes` of them.
int keptOf (const ModalPart& edited, const Handles& handles)
{
    return std::clamp (handles.modes, 1, std::max (1, (int) edited.modes.size()));
}

// The dB a mode gains from TILT and ODD/EVEN at its played pitch.
float levelOffset (const ModalPart& edited, const Handles& handles, int index, double playedFreq, double playedLowest)
{
    auto db = handles.tilt == 0.0f ? 0.0f : handles.tilt * (float) std::log2 (std::max (1.0e-6, playedFreq / playedLowest));
    if (edited.kind == ModalPart::Kind::string)
        if (handles.oddEven != 0.0f)
            db += 6.0f * handles.oddEven * ((index % 2) == 0 ? 1.0f : -1.0f); // (index 0 is the first, odd, mode)
    return db;
}

double playedFreq (const Handles& handles, int index, double freq, double lowest)
{
    if (handles.stretch == 0.0f && handles.spread == 0.0f)
        return freq; // (neutral: the drawn pitch exactly, so a copy plays as its part sample for sample)
    const auto stretched = lowest * std::exp (std::log (freq / lowest) * (1.0 + 0.5 * (double) handles.stretch));
    return stretched * std::exp2 (40.0 * (double) handles.spread * (double) spreadOffset (index) / 1200.0);
}

float clampValue (double value, double low, double high, double fallback)
{
    return (float) (std::isfinite (value) ? std::clamp (value, low, high) : fallback);
}

const char* const exciterNames[] { "Bow", "Pluck", "Hammer", "Mallet", "Breath" };
} // namespace

ModalPart::Kind kindOf (int slot)
{
    return slot == string ? ModalPart::Kind::string : (slot == bodyA || slot == bodyB) ? ModalPart::Kind::body : ModalPart::Kind::exciter;
}

bool Handles::operator== (const Handles& other) const
{
    return stretch == other.stretch && tilt == other.tilt && spread == other.spread && ring == other.ring && pan == other.pan
           && oddEven == other.oddEven && modes == other.modes;
}

bool OscState::isDefault() const
{
    if (advanced)
        return false;
    for (const auto& part : parts)
        if (part != nullptr)
            return false;
    return true;
}

ModalMode renderMode (const ModalPart& edited, const Handles& handles, int index)
{
    if (! juce::isPositiveAndBelow (index, (int) edited.modes.size()))
        return {};
    const auto lowest = lowestOf (edited);
    const auto playedLowest = playedFreq (handles, 0, lowest, lowest);
    auto mode = edited.modes[(size_t) index];
    const auto freq = playedFreq (handles, index, (double) mode.freq, lowest);
    mode.db += levelOffset (edited, handles, index, freq, playedLowest);
    mode.freq = (float) freq;
    mode.ring *= handles.ring;
    if (handles.pan != 0.0f)
        mode.pan = juce::jlimit (-1.0f, 1.0f, mode.pan + handles.pan * ((index % 2) == 0 ? -1.0f : 1.0f));
    return mode;
}

ModalMode unrenderMode (const ModalPart& edited, const Handles& handles, int index, ModalMode shown)
{
    const auto lowest = index == 0 ? (double) shown.freq / std::exp2 (40.0 * (double) handles.spread * (double) spreadOffset (0) / 1200.0)
                                   : lowestOf (edited);
    const auto playedLowest = playedFreq (handles, 0, lowest, lowest);
    auto mode = shown;
    mode.db -= levelOffset (edited, handles, index, (double) shown.freq, playedLowest);
    const auto unspread = (double) shown.freq / std::exp2 (40.0 * (double) handles.spread * (double) spreadOffset (index) / 1200.0);
    mode.freq = (float) (lowest * std::exp (std::log (std::max (1.0e-6, unspread) / lowest) / (1.0 + 0.5 * (double) handles.stretch)));
    mode.ring = shown.ring / std::max (1.0e-3f, handles.ring);
    if (index < (int) edited.modes.size())
        mode.pan = edited.modes[(size_t) index].pan;
    return mode;
}

ModalPart render (const ModalPart& edited, const Handles& handles)
{
    auto played = edited;
    played.modes.clear();
    if (edited.kind != ModalPart::Kind::exciter)
    {
        const auto kept = keptOf (edited, handles);
        for (int i = 0; i < kept && i < (int) edited.modes.size(); ++i)
            played.modes.push_back (renderMode (edited, handles, i));
        if (played.kind == ModalPart::Kind::body)
            ModalEngineParts::normaliseBody (played);
    }
    played.revision = nextRevision();
    return played;
}

std::shared_ptr<const Part> makePart (ModalPart edited, const Handles& handles, bool isCopy)
{
    std::sort (edited.modes.begin(), edited.modes.end(), [] (const ModalMode& a, const ModalMode& b) { return a.freq < b.freq; });
    if ((int) edited.modes.size() > maxModes)
        edited.modes.resize ((size_t) maxModes);
    auto part = std::make_shared<Part>();
    part->edited = std::move (edited);
    part->handles = handles;
    part->handles.modes = std::clamp (handles.modes, 1, maxModes);
    part->played = render (part->edited, part->handles);
    part->isCopy = isCopy;
    return part;
}

const ModalPart& builtIn (int slot, int choice)
{
    switch (kindOf (slot))
    {
        case ModalPart::Kind::string: return ModalEngineParts::string (choice);
        case ModalPart::Kind::body: return ModalEngineParts::body (choice);
        case ModalPart::Kind::exciter: break;
    }
    return ModalEngineParts::exciter (choice);
}

// ---- Files ------------------------------------------------------------------

juce::String kindWord (ModalPart::Kind kind)
{
    return kind == ModalPart::Kind::body ? "body" : kind == ModalPart::Kind::string ? "string" : "exciter";
}

juce::String exciterName (ModalPart::Exciter type) { return exciterNames[juce::jlimit (0, 4, (int) type)]; }

juce::String toJson (const ModalPart& part, bool rounded)
{
    const auto round = [rounded] (float value, double step) { return rounded ? std::round ((double) value * step) / step : (double) value; };
    auto* root = new juce::DynamicObject();
    root->setProperty ("kind", "ilanaSynth " + kindWord (part.kind));
    root->setProperty ("version", 1);
    root->setProperty ("name", juce::String (part.name));
    root->setProperty ("from", juce::String (part.from));
    if (part.kind == ModalPart::Kind::exciter)
    {
        root->setProperty ("type", exciterName (part.type));
        root->setProperty ("force", part.values[ModalEngineParts::force]);
        root->setProperty ("contactMs", part.values[ModalEngineParts::contactMs]);
        root->setProperty ("bounce", part.values[ModalEngineParts::bounce]);
        root->setProperty ("noise", part.values[ModalEngineParts::noise]);
        if (part.values[ModalEngineParts::dynamics] != 0.0f)   // (K6: only when set, so older files read the same)
            root->setProperty ("dynamics", part.values[ModalEngineParts::dynamics]);
        if (part.values[ModalEngineParts::brightness] != 0.0f)   // (likewise)
            root->setProperty ("brightness", part.values[ModalEngineParts::brightness]);
    }
    else
    {
        root->setProperty ("pitch", part.fixedPitch ? "fixed" : "ratio");
        juce::Array<juce::var> modes;
        for (const auto& mode : part.modes)
        {
            auto* entry = new juce::DynamicObject();
            // (A file's rounded so it reads: 0.01 Hz, 1e-5 of a ratio, 0.01 dB, 1 ms; the patch's exact.)
            entry->setProperty (part.fixedPitch ? "hz" : "ratio", round (mode.freq, part.fixedPitch ? 100.0 : 1.0e5));
            entry->setProperty ("db", round (mode.db, 100.0));
            entry->setProperty ("ring", round (mode.ring, 1000.0));
            entry->setProperty ("pan", round (mode.pan, 100.0));
            modes.add (juce::var (entry));
        }
        root->setProperty ("modes", modes);
        if (! part.registers.empty())
        {
            // K6: a fitted string's register anchors (only when it has some, so older files read the same).
            juce::Array<juce::var> registers;
            for (const auto& anchor : part.registers)
            {
                auto* entry = new juce::DynamicObject();
                entry->setProperty ("hz", round (anchor.hz, 100.0));
                entry->setProperty ("b", rounded ? std::round ((double) anchor.b * 1.0e8) / 1.0e8 : (double) anchor.b);
                entry->setProperty ("ringScale", round (anchor.ringScale, 1000.0));
                entry->setProperty ("damp", round (anchor.damp, 10000.0));
                entry->setProperty ("tilt", round (anchor.tilt, 100.0));
                entry->setProperty ("db", round (anchor.db, 100.0));
                registers.add (juce::var (entry));
            }
            root->setProperty ("registers", registers);
        }
    }
    return juce::JSON::toString (juce::var (root));
}

std::optional<ModalPart> fromJson (const juce::String& text, ModalPart::Kind expected, juce::String& error)
{
    const auto want = kindWord (expected);
    juce::var root;
    if (const auto parsed = juce::JSON::parse (text, root); parsed.failed() || ! root.isObject())
    {
        error = "This is not an ilanaSynth " + want + " file (it is not JSON).";
        return std::nullopt;
    }
    const auto kind = root["kind"].toString();
    if (! kind.startsWith ("ilanaSynth "))
    {
        error = "This is not an ilanaSynth " + want + " file.";
        return std::nullopt;
    }
    if (kind != "ilanaSynth " + want)
    {
        error = "This file is a " + kind.fromFirstOccurrenceOf (" ", false, false) + ", not a " + want + ".";
        return std::nullopt;
    }
    if (! root["version"].isInt() && ! root["version"].isDouble())
    {
        error = "This " + want + " file has no version.";
        return std::nullopt;
    }
    if ((int) root["version"] > 1)
    {
        error = "This " + want + " file was made by a newer ilanaSynth (version " + root["version"].toString() + ").";
        return std::nullopt;
    }

    ModalPart part;
    part.kind = expected;
    part.name = root["name"].toString().substring (0, 64).trim().toStdString();
    part.from = root["from"].toString().substring (0, 200).trim().toStdString();
    if (expected == ModalPart::Kind::exciter)
    {
        const auto type = root["type"].toString();
        auto index = -1;
        for (int i = 0; i < 5; ++i)
            if (type.equalsIgnoreCase (exciterNames[i]))
                index = i;
        if (index < 0)
        {
            error = "This exciter file names no exciter type (Bow, Pluck, Hammer, Mallet or Breath).";
            return std::nullopt;
        }
        part.type = (ModalPart::Exciter) index;
        const auto& base = ModalEngineParts::exciter (index).values;
        const auto value = [&root, &base] (const char* name, int at, double low, double high)
        {
            const auto v = root[name];
            return v.isInt() || v.isDouble() ? clampValue ((double) v, low, high, base[(size_t) at]) : base[(size_t) at];
        };
        part.values[ModalEngineParts::force] = value ("force", ModalEngineParts::force, 0.0, 4.0);
        part.values[ModalEngineParts::contactMs] = value ("contactMs", ModalEngineParts::contactMs, 0.0, 20.0);
        part.values[ModalEngineParts::bounce] = value ("bounce", ModalEngineParts::bounce, 0.0, 1.0);
        part.values[ModalEngineParts::noise] = value ("noise", ModalEngineParts::noise, 0.0, 1.0);
        {
            // (K6; absent: 0, as every part before it, whatever the type's built-in has.)
            const auto v = root["dynamics"];
            part.values[ModalEngineParts::dynamics] = v.isInt() || v.isDouble() ? clampValue ((double) v, 0.0, 3.0, 0.0) : 0.0f;
            const auto b = root["brightness"];
            part.values[ModalEngineParts::brightness] = b.isInt() || b.isDouble() ? clampValue ((double) b, -3.0, 3.0, 0.0) : 0.0f;
        }
        return part;
    }

    const auto pitch = root["pitch"].toString();
    if (pitch != "fixed" && pitch != "ratio")
    {
        error = "This " + want + " file does not say whether its modes are in Hz (\"pitch\": \"fixed\") or ratios (\"ratio\").";
        return std::nullopt;
    }
    part.fixedPitch = pitch == "fixed";
    const auto* modes = root["modes"].getArray();
    if (modes == nullptr || modes->isEmpty())
    {
        error = "This " + want + " file has no modes.";
        return std::nullopt;
    }
    const auto key = part.fixedPitch ? "hz" : "ratio";
    for (const auto& entry : *modes)
    {
        const auto at = entry[key];
        if (! entry.isObject() || ! (at.isInt() || at.isDouble()) || ! std::isfinite ((double) at) || (double) at <= 0.0)
        {
            error = "A mode in this " + want + " file has no " + juce::String (key) + ".";
            return std::nullopt;
        }
        const auto number = [&entry] (const char* name, double low, double high, double fallback)
        {
            const auto v = entry[name];
            return v.isInt() || v.isDouble() ? clampValue ((double) v, low, high, fallback) : (float) fallback;
        };
        ModalMode mode;
        mode.freq = part.fixedPitch ? clampValue ((double) at, 20.0, 20000.0, 440.0) : clampValue ((double) at, 0.05, 200.0, 1.0);
        mode.db = number ("db", -80.0, 24.0, 0.0);
        mode.ring = number ("ring", 0.005, 60.0, 1.0);
        mode.pan = number ("pan", -1.0, 1.0, 0.0);
        part.modes.push_back (mode);
    }
    std::sort (part.modes.begin(), part.modes.end(), [] (const ModalMode& a, const ModalMode& b) { return a.freq < b.freq; });
    if ((int) part.modes.size() > maxModes)
        part.modes.resize ((size_t) maxModes);
    // K6: a string's optional register anchors ({"hz", "b", "ringScale", "damp", "tilt", "db"}); one without a pitch is skipped.
    if (const auto* registers = root["registers"].getArray(); registers != nullptr && expected == ModalPart::Kind::string)
    {
        for (const auto& entry : *registers)
        {
            const auto at = entry["hz"];
            if (! entry.isObject() || ! (at.isInt() || at.isDouble()) || ! std::isfinite ((double) at) || (double) at <= 0.0)
                continue;
            const auto number = [&entry] (const char* name, double low, double high, double fallback)
            {
                const auto v = entry[name];
                return v.isInt() || v.isDouble() ? clampValue ((double) v, low, high, fallback) : (float) fallback;
            };
            part.registers.push_back ({ clampValue ((double) at, 8.0, 20000.0, 261.63), number ("b", 0.0, 0.1, 0.0), number ("ringScale", 0.01, 100.0, 1.0),
                                        number ("damp", 0.0, 10.0, 1.0), number ("tilt", -24.0, 24.0, 0.0), number ("db", -48.0, 48.0, 0.0) });
        }
        std::sort (part.registers.begin(), part.registers.end(), [] (const ModalRegister& a, const ModalRegister& b) { return a.hz < b.hz; });
        if ((int) part.registers.size() > ModalPart::maxRegisters)
            part.registers.resize ((size_t) ModalPart::maxRegisters);
    }
    if (part.kind == ModalPart::Kind::body)
        ModalEngineParts::normaliseBody (part);
    return part;
}

juce::File folder (ModalPart::Kind kind)
{
    const auto root = folderOverride() != juce::File() ? folderOverride()
                                                      : juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("ilanaSynth Modal");
    return root.getChildFile (kind == ModalPart::Kind::body ? "Bodies" : kind == ModalPart::Kind::string ? "Strings" : "Exciters");
}

juce::Array<juce::File> userFiles (ModalPart::Kind kind)
{
    auto files = folder (kind).findChildFiles (juce::File::findFiles, false, "*.json");
    std::sort (files.begin(), files.end(), [] (const juce::File& a, const juce::File& b)
               { return a.getFileNameWithoutExtension().compareNatural (b.getFileNameWithoutExtension()) < 0; });
    return files;
}

bool save (const ModalPart& part, const juce::File& file, juce::String& error)
{
    if (! file.getParentDirectory().createDirectory() || ! file.replaceWithText (toJson (part) + "\n"))
    {
        error = "Could not write " + file.getFullPathName() + ".";
        return false;
    }
    return true;
}

std::optional<ModalPart> load (const juce::File& file, ModalPart::Kind expected, juce::String& error)
{
    if (! file.existsAsFile() || file.getSize() > 1024 * 1024)
    {
        error = file.existsAsFile() ? "This file is too big for a part." : "The file is gone.";
        return std::nullopt;
    }
    auto part = fromJson (file.loadFileAsString(), expected, error);
    if (part.has_value() && part->name.empty())
        part->name = file.getFileNameWithoutExtension().toStdString();
    return part;
}

// ---- The patch's state ------------------------------------------------------

juce::ValueTree toValueTree (const std::array<std::shared_ptr<const OscState>, 6>& states)
{
    juce::ValueTree tree (stateTag);
    for (int osc = 0; osc < (int) states.size(); ++osc)
    {
        const auto& state = states[(size_t) osc];
        if (state == nullptr || state->isDefault())
            continue;
        juce::ValueTree entry ("Osc");
        entry.setProperty ("osc", osc, nullptr);
        entry.setProperty ("advanced", state->advanced, nullptr);
        for (int slot = 0; slot < numSlots; ++slot)
            if (const auto& part = state->parts[(size_t) slot])
            {
                juce::ValueTree saved ("Part");
                saved.setProperty ("slot", slot, nullptr);
                saved.setProperty ("copy", part->isCopy, nullptr);
                const auto& h = part->handles;
                saved.setProperty ("stretch", h.stretch, nullptr);
                saved.setProperty ("tilt", h.tilt, nullptr);
                saved.setProperty ("spread", h.spread, nullptr);
                saved.setProperty ("ring", h.ring, nullptr);
                saved.setProperty ("pan", h.pan, nullptr);
                saved.setProperty ("oddEven", h.oddEven, nullptr);
                saved.setProperty ("modes", h.modes, nullptr);
                saved.setProperty ("part", toJson (part->edited, false), nullptr);
                entry.appendChild (saved, nullptr);
            }
        tree.appendChild (entry, nullptr);
    }
    return tree;
}

std::array<std::shared_ptr<const OscState>, 6> fromValueTree (const juce::ValueTree& tree)
{
    std::array<std::shared_ptr<const OscState>, 6> states;
    if (! tree.hasType (stateTag))
        return states;
    for (const auto& entry : tree)
    {
        const auto osc = (int) entry.getProperty ("osc", -1);
        if (! entry.hasType ("Osc") || ! juce::isPositiveAndBelow (osc, (int) states.size()))
            continue;
        auto state = std::make_shared<OscState>();
        state->advanced = (bool) entry.getProperty ("advanced", false);
        for (const auto& saved : entry)
        {
            const auto slot = (int) saved.getProperty ("slot", -1);
            if (! saved.hasType ("Part") || ! juce::isPositiveAndBelow (slot, (int) numSlots))
                continue;
            juce::String error;
            auto part = fromJson (saved.getProperty ("part").toString(), kindOf (slot), error);
            if (! part.has_value())
                continue;
            const auto number = [&saved] (const char* name, float low, float high, float fallback)
            {
                const auto value = (float) (double) saved.getProperty (name, fallback);
                return std::isfinite (value) ? juce::jlimit (low, high, value) : fallback;
            };
            Handles h;
            h.stretch = number ("stretch", -1.0f, 1.0f, 0.0f);
            h.tilt = number ("tilt", -6.0f, 6.0f, 0.0f);
            h.spread = number ("spread", 0.0f, 1.0f, 0.0f);
            h.ring = number ("ring", 0.25f, 4.0f, 1.0f);
            h.pan = number ("pan", -1.0f, 1.0f, 0.0f);
            h.oddEven = number ("oddEven", -1.0f, 1.0f, 0.0f);
            h.modes = juce::jlimit (1, maxModes, (int) saved.getProperty ("modes", maxModes));
            state->parts[(size_t) slot] = makePart (std::move (*part), h, (bool) saved.getProperty ("copy", true));
        }
        if (! state->isDefault())
            states[(size_t) osc] = state;
    }
    return states;
}

bool sameState (const std::shared_ptr<const OscState>& a, const std::shared_ptr<const OscState>& b)
{
    return a == b || ((a == nullptr || a->isDefault()) && (b == nullptr || b->isDefault()));
}
} // namespace ModalParts
