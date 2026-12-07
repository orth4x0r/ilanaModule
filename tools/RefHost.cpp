// Dev tool: renders reference notes from an installed VST3 instrument's
// default (init) sound, for fitting modelled sounds (not shipped).
//
// usage: ilanaRefHost <plugin.vst3> <output folder> <name> [note:velocity ...]
//        ilanaRefHost --presets <plugin.vst3> <preset folder> <output folder>
//        ilanaRefHost --train <ilanaSynth.vst3> <preset folder>...
//        ilanaRefHost --probe <plugin.vst3> <output folder>
// The second form loads each .vital preset and renders the preset critic's
// test phrases (see tools/preset_critic.py), as reference renders.
// The third plays every .ilanapreset in the folders (and the init sound)
// through ilanaSynth, writing nothing: the training run of a profile-guided
// build (tools/pgo-windows.ps1).
// The fourth writes every parameter's name, default and display text, and
// the saved state with each one moved (see probe::run; Serum 2 import).
// Each note is held for 4 s and released for 1 s at 48 kHz, written as
// <name>.v<velocity>.n<note>.wav (mono, 24-bit). The default notes are
// 40, 60 and 84 at velocities 40 and 120.

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_cryptography/juce_cryptography.h>
#include <zstd.h>
#include "../src/serumimport/SerumFile.h"
#include <cstring>
#include <fstream>
#include <map>
#include <iostream>

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 480;

    void writeWav (const juce::File& file, const juce::AudioBuffer<float>& buffer)
    {
        file.deleteFile();
        juce::WavAudioFormat format;
        if (auto stream = file.createOutputStream())
            if (auto writer = std::unique_ptr<juce::AudioFormatWriter> (
                    format.createWriterFor (stream.get(), sampleRate, (unsigned int) buffer.getNumChannels(), 24, {}, 0)))
            {
                stream.release();
                writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples());
            }
    }

    // Runs the plugin with no input for a while, so it finishes loading
    // samples or settling after a note.
    void idle (juce::AudioPluginInstance& plugin, int blocks, bool sleep = true)
    {
        juce::AudioBuffer<float> buffer (juce::jmax (2, plugin.getTotalNumOutputChannels()), blockSize);
        juce::MidiBuffer midi;
        for (int i = 0; i < blocks; ++i)
        {
            buffer.clear();
            plugin.processBlock (buffer, midi);
            if (sleep)
                juce::Thread::sleep (2);
        }
    }
}

namespace presets
{
    struct NoteEvent
    {
        double on, off;
        int note, velocity;
    };

    // The preset critic's test phrases (tools/PresetRender.cpp), played on
    // the plugin in whatever state it is in; stereo, 48 kHz.
    juce::AudioBuffer<float> play (juce::AudioPluginInstance& plugin, const std::vector<NoteEvent>& events, double seconds)
    {
        const int channels = juce::jmax (2, plugin.getTotalNumOutputChannels());
        const auto totalBlocks = (int) std::ceil (seconds * sampleRate / blockSize);
        juce::AudioBuffer<float> out (2, totalBlocks * blockSize);
        juce::AudioBuffer<float> buffer (channels, blockSize);
        for (int block = 0; block < totalBlocks; ++block)
        {
            buffer.clear();
            juce::MidiBuffer midi;
            const auto start = block * blockSize;
            for (const auto& event : events)
            {
                const auto on = (int) std::llround (event.on * sampleRate);
                const auto off = (int) std::llround (event.off * sampleRate);
                if (on >= start && on < start + blockSize)
                    midi.addEvent (juce::MidiMessage::noteOn (1, event.note, (juce::uint8) event.velocity), on - start);
                if (off >= start && off < start + blockSize)
                    midi.addEvent (juce::MidiMessage::noteOff (1, event.note), off - start);
            }
            plugin.processBlock (buffer, midi);
            for (int channel = 0; channel < 2; ++channel)
                out.copyFrom (channel, start, buffer, channel, 0, blockSize);
        }
        // Let tails die away before the next phrase (no need to wait in real time).
        idle (plugin, (int) (3.0 * sampleRate / blockSize), false);
        return out;
    }

    juce::AudioProcessorParameter* findParameter (juce::AudioPluginInstance& plugin, const juce::String& name)
    {
        for (auto* parameter : plugin.getParameters())
            if (parameter->getName (64).equalsIgnoreCase (name))
                return parameter;
        return nullptr;
    }

    // Vital's preset style to the critic's categories (Vital has no Pluck;
    // its Sequence presets are mostly short, plucked patterns).
    juce::String categoryFor (const juce::String& style)
    {
        if (style == "Sequence")
            return "Pluck";
        return style;
    }

    // Surge's patch folders (Basses, Leads, ...) to the critic's categories.
    juce::String categoryForFolder (const juce::String& folder)
    {
        static const std::pair<const char*, const char*> map[] { { "Basses", "Bass" }, { "Leads", "Lead" }, { "Pads", "Pad" },
                                                                 { "Keys", "Keys" }, { "Plucks", "Pluck" } };
        for (const auto& [from, to] : map)
            if (folder == from)
                return to;
        return {};
    }

    // Surge's hosted state is the .fxp's patch chunk (from byte 60, 'sub3').
    bool loadSurgePatch (juce::AudioPluginInstance& plugin, const juce::File& file)
    {
        juce::MemoryBlock fxp;
        if (! file.loadFileAsData (fxp) || fxp.getSize() <= 64 || std::memcmp (static_cast<const char*> (fxp.getData()) + 60, "sub3", 4) != 0)
            return false;
        juce::MemoryBlock hostState;
        plugin.getStateInformation (hostState);
        auto xml = juce::AudioProcessor::getXmlFromBinary (hostState.getData(), (int) hostState.getSize());
        auto* component = xml != nullptr ? xml->getChildByName ("IComponent") : nullptr;
        if (component == nullptr)
            return false;
        const juce::MemoryBlock chunk (static_cast<const char*> (fxp.getData()) + 60, fxp.getSize() - 60);
        component->deleteAllTextElements();
        component->addTextElement (chunk.toBase64Encoding());
        juce::MemoryBlock newState;
        juce::AudioProcessor::copyXmlToBinary (*xml, newState);
        plugin.setStateInformation (newState.getData(), (int) newState.getSize());
        return true;
    }

    void writeBigEndian (juce::MemoryBlock& block, size_t offset, std::uint32_t value)
    {
        auto* bytes = static_cast<std::uint8_t*> (block.getData()) + offset;
        bytes[0] = (std::uint8_t) (value >> 24);
        bytes[1] = (std::uint8_t) (value >> 16);
        bytes[2] = (std::uint8_t) (value >> 8);
        bytes[3] = (std::uint8_t) value;
    }

    // JUCE's VST3 host keeps a plugin's state as XML with the component
    // state in base64. Vital's is a VST2-style chunk: a 16-byte 'VstW'
    // header, then an opaque 'CcnK'/'FBCh' bank (size at byte 20, data size
    // at 172, data from 176) whose data is the preset's JSON. The preset is
    // put in that frame, keeping the plugin's own header.
    bool loadVitalPreset (juce::AudioPluginInstance& plugin, const juce::String& json)
    {
        juce::MemoryBlock hostState;
        plugin.getStateInformation (hostState);
        auto xml = juce::AudioProcessor::getXmlFromBinary (hostState.getData(), (int) hostState.getSize());
        auto* component = xml != nullptr ? xml->getChildByName ("IComponent") : nullptr;
        if (component == nullptr)
            return false;

        juce::MemoryBlock current;
        current.fromBase64Encoding (component->getAllSubText());
        constexpr size_t dataStart = 176;
        if (current.getSize() < dataStart || std::memcmp (current.getData(), "VstW", 4) != 0)
            return false;

        const auto* oldData = static_cast<const char*> (current.getData()) + dataStart;
        const auto oldSize = current.getSize() - dataStart;
        const auto trailingNull = oldSize > 0 && oldData[oldSize - 1] == 0;

        juce::MemoryBlock chunk (current.getData(), dataStart);
        chunk.append (json.toRawUTF8(), json.getNumBytesAsUTF8());
        if (trailingNull)
            chunk.append ("\0", 1);
        writeBigEndian (chunk, 20, (std::uint32_t) (chunk.getSize() - 24));
        writeBigEndian (chunk, 172, (std::uint32_t) (chunk.getSize() - dataStart));

        component->deleteAllTextElements();
        component->addTextElement (chunk.toBase64Encoding());
        juce::MemoryBlock newState;
        juce::AudioProcessor::copyXmlToBinary (*xml, newState);
        plugin.setStateInformation (newState.getData(), (int) newState.getSize());
        return true;
    }

    // Serum 2's hosted state (IComponent) has a .SerumPreset's layout, with
    // two marks a preset file lacks, both "component":"processor": one in
    // the JSON header (a file has "fileType":"SerumPreset") and one as a
    // top-level key of the CBOR body. Serum drops a state without them, so
    // the body gets the key (its map count raised by one, the pair appended)
    // and goes back in a zstd frame of stored blocks; the header's hash is
    // the md5 of that frame.
    std::vector<std::uint8_t> zstdStored (const std::vector<std::uint8_t>& raw)
    {
        std::vector<std::uint8_t> out;
        auto put32 = [&] (std::uint32_t v) { for (int i = 0; i < 4; ++i) out.push_back ((std::uint8_t) (v >> (8 * i))); };
        put32 (0xFD2FB528u);
        out.push_back (0xE0); // single segment, 8-byte content size
        for (int i = 0; i < 8; ++i)
            out.push_back ((std::uint8_t) ((std::uint64_t) raw.size() >> (8 * i)));
        constexpr size_t maxBlock = 128 * 1024;
        size_t at = 0;
        do
        {
            const auto n = std::min (maxBlock, raw.size() - at);
            const bool last = at + n >= raw.size();
            const auto header = (std::uint32_t) ((last ? 1u : 0u) | ((std::uint32_t) n << 3)); // raw block
            out.push_back ((std::uint8_t) header);
            out.push_back ((std::uint8_t) (header >> 8));
            out.push_back ((std::uint8_t) (header >> 16));
            out.insert (out.end(), raw.begin() + (std::ptrdiff_t) at, raw.begin() + (std::ptrdiff_t) (at + n));
            at += n;
        } while (at < raw.size());
        return out;
    }

    bool addComponentKey (std::vector<std::uint8_t>& cbor)
    {
        if (cbor.empty() || (cbor[0] >> 5) != 5)
            return false;
        const auto info = cbor[0] & 31;
        size_t headSize = 1;
        std::uint64_t count = info;
        if (info >= 24 && info <= 27)
        {
            headSize = 1 + ((size_t) 1 << (info - 24));
            if (cbor.size() < headSize) return false;
            count = 0;
            for (size_t i = 1; i < headSize; ++i)
                count = (count << 8) | cbor[i];
        }
        else if (info > 23)
            return false; // an open-ended map
        ++count;
        std::vector<std::uint8_t> head;
        if (count < 24) head.push_back ((std::uint8_t) (0xA0 | count));
        else if (count < 0x100) head = { 0xB8, (std::uint8_t) count };
        else if (count < 0x10000) head = { 0xB9, (std::uint8_t) (count >> 8), (std::uint8_t) count };
        else head = { 0xBA, (std::uint8_t) (count >> 24), (std::uint8_t) (count >> 16), (std::uint8_t) (count >> 8), (std::uint8_t) count };
        std::vector<std::uint8_t> out (head);
        out.insert (out.end(), cbor.begin() + (std::ptrdiff_t) headSize, cbor.end());
        for (const auto* text : { "component", "processor" })
        {
            const auto n = std::strlen (text);
            out.push_back ((std::uint8_t) (0x60 | n));
            out.insert (out.end(), text, text + n);
        }
        cbor.swap (out);
        return true;
    }

    juce::MemoryBlock serumState (const juce::MemoryBlock& preset, const juce::var& current, bool currentVersion)
    {
        const auto* bytes = static_cast<const char*> (preset.getData());
        std::uint32_t jsonSize = 0;
        std::memcpy (&jsonSize, bytes + 9, 4);
        const auto bodyHead = 17 + (size_t) jsonSize;
        if (bodyHead + 8 > preset.getSize())
            return {};
        const auto meta = juce::JSON::parse (juce::String::fromUTF8 (bytes + 17, (int) jsonSize));
        std::uint32_t rawSize = 0, version = 0;
        std::memcpy (&rawSize, bytes + bodyHead, 4);
        std::memcpy (&version, bytes + bodyHead + 4, 4);
        const auto* frame = bytes + bodyHead + 8;
        const auto frameSize = preset.getSize() - bodyHead - 8;

        std::vector<std::uint8_t> cbor (rawSize);
        const auto got = ZSTD_decompress (cbor.data(), cbor.size(), frame, frameSize);
        if (ZSTD_isError (got) || got != rawSize || ! addComponentKey (cbor))
            return {};
        const auto body = zstdStored (cbor);

        auto* object = new juce::DynamicObject();
        object->setProperty ("component", "processor");
        object->setProperty ("hash", juce::MD5 (body.data(), body.size()).toHexString());
        for (const auto* key : { "product", "productVersion", "url", "vendor", "version" })
            if (meta.hasProperty (key) && ! (currentVersion && current.hasProperty (key)))
                object->setProperty (key, meta[key]);
            else if (current.hasProperty (key))
                object->setProperty (key, current[key]);
        const auto json = juce::JSON::toString (juce::var (object), true);

        juce::MemoryBlock state (bytes, 9);
        const auto size = (std::uint32_t) json.getNumBytesAsUTF8();
        const std::uint32_t zero = 0, newRaw = (std::uint32_t) cbor.size();
        state.append (&size, 4);
        state.append (&zero, 4);
        state.append (json.toRawUTF8(), size);
        state.append (&newRaw, 4);
        state.append (&version, 4);
        state.append (body.data(), body.size());
        return state;
    }

    // The md5 of Serum's saved processor state, to see whether a load took.
    juce::String stateHash (juce::AudioPluginInstance& plugin)
    {
        juce::MemoryBlock state;
        plugin.getStateInformation (state);
        auto xml = juce::AudioProcessor::getXmlFromBinary (state.getData(), (int) state.getSize());
        auto* component = xml != nullptr ? xml->getChildByName ("IComponent") : nullptr;
        if (component == nullptr)
            return juce::MD5 (state).toHexString();
        juce::MemoryBlock data;
        data.fromBase64Encoding (component->getAllSubText());
        return juce::MD5 (data).toHexString();
    }

    std::vector<float> parameterValues (juce::AudioPluginInstance& plugin)
    {
        std::vector<float> values;
        for (auto* parameter : plugin.getParameters())
            values.push_back (parameter->getValue());
        return values;
    }

    // Serum may apply a state on the message thread, so both run a while.
    void settle (juce::AudioPluginInstance& plugin)
    {
        for (int i = 0; i < 10; ++i)
        {
            juce::MessageManager::getInstance()->runDispatchLoopUntil (20);
            idle (plugin, 4, false);
        }
    }

    // Two decoded Serum bodies alike, whatever the key order (top-level keys
    // in skip are left out).
    bool sameValue (const juce::var& a, const juce::var& b, const juce::StringArray& skip = {})
    {
        if (auto* x = a.getDynamicObject())
        {
            auto* y = b.getDynamicObject();
            if (y == nullptr)
                return false;
            auto count = [&] (juce::DynamicObject* o)
            {
                int n = 0;
                for (const auto& p : o->getProperties())
                    n += skip.contains (p.name.toString()) ? 0 : 1;
                return n;
            };
            if (count (x) != count (y))
                return false;
            for (const auto& p : x->getProperties())
                if (! skip.contains (p.name.toString()) && (! y->hasProperty (p.name) || ! sameValue (p.value, y->getProperty (p.name))))
                    return false;
            return true;
        }
        if (auto* x = a.getArray())
        {
            auto* y = b.getArray();
            if (y == nullptr || x->size() != y->size())
                return false;
            for (int i = 0; i < x->size(); ++i)
                if (! sameValue ((*x)[i], (*y)[i]))
                    return false;
            return true;
        }
        if (auto* x = a.getBinaryData())
            return b.getBinaryData() != nullptr && *x == *b.getBinaryData();
        if (a.isString() || b.isString())
            return a.toString() == b.toString();
        return std::abs ((double) a - (double) b) < 1.0e-9;
    }

    bool loadSerumPreset (juce::AudioPluginInstance& plugin, const juce::File& file)
    {
        juce::MemoryBlock preset;
        if (! file.loadFileAsData (preset) || preset.getSize() < 17 || std::memcmp (preset.getData(), "XferJson", 8) != 0)
            return false;

        // Serum's own state before the first preset: each preset starts from it,
        // so a preset that took shows up as moved host parameters.
        static juce::MemoryBlock initState;
        if (initState.isEmpty())
            plugin.getStateInformation (initState);
        auto xml = juce::AudioProcessor::getXmlFromBinary (initState.getData(), (int) initState.getSize());
        auto* component = xml != nullptr ? xml->getChildByName ("IComponent") : nullptr;
        if (component == nullptr)
            return false;
        juce::MemoryBlock currentState;
        currentState.fromBase64Encoding (component->getAllSubText());
        juce::var currentMeta;
        if (currentState.getSize() > 17)
        {
            std::uint32_t size = 0;
            std::memcpy (&size, static_cast<const char*> (currentState.getData()) + 9, 4);
            if (17 + (size_t) size <= currentState.getSize())
                currentMeta = juce::JSON::parse (juce::String::fromUTF8 (static_cast<const char*> (currentState.getData()) + 17, (int) size));
        }

        static int working = -1; // the way that worked, tried first next time
        const juce::String ways[] { "processor marks", "processor marks, Serum's own version", "file as it is" };
        for (int attempt = 0; attempt < 3; ++attempt)
        {
            const auto way = working >= 0 ? (attempt == 0 ? working : (attempt <= working ? attempt - 1 : attempt)) : attempt;
            plugin.setStateInformation (initState.getData(), (int) initState.getSize());
            settle (plugin);
            const auto before = parameterValues (plugin);
            const auto hashBefore = stateHash (plugin);

            const auto state = way == 2 ? preset : serumState (preset, currentMeta, way == 1);
            if (state.isEmpty())
                continue;
            component->deleteAllTextElements();
            component->addTextElement (state.toBase64Encoding());
            juce::MemoryBlock hostState;
            juce::AudioProcessor::copyXmlToBinary (*xml, hostState);
            plugin.setStateInformation (hostState.getData(), (int) hostState.getSize());
            settle (plugin);
            const auto after = parameterValues (plugin);
            int moved = 0;
            for (size_t i = 0; i < before.size() && i < after.size(); ++i)
                moved += std::abs (before[i] - after[i]) > 1.0e-6f ? 1 : 0;
            const auto hashAfter = stateHash (plugin);
            if (working < 0)
                std::cout << "serum: tried " << ways[way] << ": " << moved << " host parameters moved, state "
                          << (hashAfter != hashBefore ? "changed" : "unchanged") << std::endl;
            if (moved > 0 || hashAfter != hashBefore)
            {
                if (working != way)
                    std::cout << "serum: presets load as " << ways[way] << " (" << moved << " host parameters moved)" << std::endl;
                working = way;
                return true;
            }
        }
        // A preset that is Serum's own init has nothing to move: it is loaded.
        serumimport::SerumFile ours, theirs;
        juce::String error;
        if (serumimport::readSerumFile (preset.getData(), preset.getSize(), ours, error)
            && serumimport::readSerumFile (currentState.getData(), currentState.getSize(), theirs, error))
        {
            if (auto* object = ours.data.getDynamicObject())
                object->setProperty ("component", "processor");
            if (sameValue (ours.data, theirs.data, { "presetName" }))
            {
                std::cout << "serum: " << file.getFileName() << " is Serum's own init state" << std::endl;
                return true;
            }
        }
        std::cout << "serum: " << file.getFileName() << " moved no host parameter in any way tried" << std::endl;
        return false;
    }

    // Serum's factory names start with a category code ("BA - Wobble").
    juce::String categoryForSerum (const juce::String& fileName)
    {
        static const std::pair<const char*, const char*> map[] { { "BA", "Bass" }, { "808", "Bass" }, { "LD", "Lead" }, { "PD", "Pad" },
                                                                 { "KY", "Keys" }, { "PL", "Pluck" }, { "BL", "Keys" }, { "SY", "Lead" } };
        const auto code = fileName.upToFirstOccurrenceOf (" - ", false, false).trim();
        for (const auto& [from, to] : map)
            if (code == from)
                return to;
        return {};
    }

    // ilanaRefHost --presets <plugin.vst3> <preset folder> <out folder>
    // Loads every .vital file (the plugin's state is the preset's JSON) and
    // renders the critic's phrases into <out>/<n>/, with an index.csv.
    int run (juce::AudioPluginInstance& plugin, const juce::File& presetFolder, const juce::File& folder)
    {
        folder.createDirectory();
        std::ofstream index (folder.getChildFile ("index.csv").getFullPathName().toStdString());
        index << "index,name,category,home_note,macro1,macro2,macro3,macro4\n";
        auto files = presetFolder.findChildFiles (juce::File::findFiles, true, "*.vital;*.fxp;*.SerumPreset");
        files.sort();

        // Each file's category; at most ILANA_REF_LIMIT (40) per category,
        // spread evenly through the sorted list.
        std::vector<std::pair<juce::File, juce::String>> chosen;
        {
            std::map<juce::String, std::vector<juce::File>> byCategory;
            for (const auto& file : files)
            {
                const auto category = file.hasFileExtension ("vital")
                                          ? categoryFor (juce::JSON::parse (file.loadFileAsString()).getProperty ("preset_style", "").toString())
                                      : file.hasFileExtension ("SerumPreset") ? categoryForSerum (file.getFileName())
                                                                              : categoryForFolder (file.getParentDirectory().getFileName());
                if (juce::StringArray { "Bass", "Pad", "Lead", "Keys", "Pluck" }.contains (category))
                    byCategory[category].push_back (file);
            }
            const auto limit = juce::SystemStats::getEnvironmentVariable ("ILANA_REF_LIMIT", "40").getIntValue();
            for (auto& [category, list] : byCategory)
            {
                const auto take = juce::jmin ((int) list.size(), limit);
                for (int i = 0; i < take; ++i)
                    chosen.push_back ({ list[(size_t) (i * (int) list.size() / take)], category });
            }
        }

        int count = 0;
        for (const auto& [file, category] : chosen)
        {
            const auto loaded = file.hasFileExtension ("vital")         ? loadVitalPreset (plugin, file.loadFileAsString())
                                : file.hasFileExtension ("SerumPreset") ? loadSerumPreset (plugin, file)
                                                                        : loadSurgePatch (plugin, file);
            if (! loaded)
            {
                std::cout << "could not load " << file.getFileName() << std::endl;
                continue;
            }
            idle (plugin, 100);

            const auto home = category == "Bass" ? 36 : 60;
            const auto out = folder.getChildFile (juce::String (count));
            out.createDirectory();
            writeWav (out.getChildFile ("note.wav"), play (plugin, { { 0.0, 2.0, home, 100 } }, 3.5));
            writeWav (out.getChildFile ("chord.wav"),
                      play (plugin, { { 0.0, 2.0, home, 90 }, { 0.0, 2.0, home + 4, 90 }, { 0.0, 2.0, home + 7, 90 }, { 0.0, 2.0, home + 12, 90 } }, 3.5));
            std::vector<NoteEvent> line;
            const int steps[] { 0, 3, 5, 7, 10, 7, 5, 3 };
            for (int i = 0; i < 8; ++i)
                line.push_back ({ i * 0.25, i * 0.25 + 0.2, home + steps[i], 100 });
            writeWav (out.getChildFile ("line.wav"), play (plugin, line, 3.5));
            std::vector<NoteEvent> velocities;
            const int levels[] { 20, 60, 100, 127 };
            for (int i = 0; i < 4; ++i)
                velocities.push_back ({ i * 1.0, i * 1.0 + 0.6, home, levels[i] });
            writeWav (out.getChildFile ("vel.wav"), play (plugin, velocities, 4.5));

            for (int macro = 1; macro <= 4; ++macro)
            {
                auto* parameter = findParameter (plugin, "Macro " + juce::String (macro));
                const auto original = parameter != nullptr ? parameter->getValue() : 0.0f;
                for (const auto high : { false, true })
                {
                    if (parameter != nullptr)
                        parameter->setValueNotifyingHost (high ? 1.0f : 0.0f);
                    idle (plugin, 20);
                    writeWav (out.getChildFile ("macro" + juce::String (macro) + (high ? "_hi.wav" : "_lo.wav")),
                              play (plugin, { { 0.0, 1.5, home, 100 } }, 2.0));
                }
                if (parameter != nullptr)
                    parameter->setValueNotifyingHost (original);
            }

            index << count << ",\"" << file.getFileNameWithoutExtension().replace ("\"", "'").toStdString() << "\",\""
                  << category.toStdString() << "\"," << home << ",,,,\n";
            index.flush();
            std::cout << count << " " << category << " " << file.getFileNameWithoutExtension() << std::endl;
            ++count;
        }
        std::cout << "rendered " << count << " presets" << std::endl;
        return 0;
    }
}


namespace probe
{
    // ilanaRefHost --probe <plugin.vst3> <out folder>
    // For the Serum 2 import (src/serumimport): Serum 2 saves only the
    // settings that differ from their defaults, and some as 0-1 positions.
    // This writes every host parameter's name, default, steps and display
    // text at 11 positions (params.tsv), and the plugin's saved state at
    // Init (init.bin, JUCE's host state) and with each parameter moved on
    // its own (states.bin: records of u32 parameter, u32 step, u32 size,
    // then the plugin's own state; steps below). Comparing a moved state
    // with Init names the setting a parameter writes and its stored values.
    void writeU32 (juce::OutputStream& out, std::uint32_t value) { out.writeInt ((int) value); }

    // The plugin's own state (JUCE's VST3 host keeps it in IComponent, in
    // JUCE's base64); the whole host state when it isn't there.
    juce::MemoryBlock componentState (juce::AudioPluginInstance& plugin)
    {
        juce::MemoryBlock state;
        plugin.getStateInformation (state);
        if (auto xml = juce::AudioProcessor::getXmlFromBinary (state.getData(), (int) state.getSize()))
            if (auto* component = xml->getChildByName ("IComponent"))
            {
                juce::MemoryBlock data;
                if (data.fromBase64Encoding (component->getAllSubText()))
                    return data;
            }
        return state;
    }

    int run (juce::AudioPluginInstance& plugin, const juce::File& folder)
    {
        folder.createDirectory();
        juce::MemoryBlock init;
        plugin.getStateInformation (init);
        folder.getChildFile ("init.bin").replaceWithData (init.getData(), init.getSize());

        auto params = plugin.getParameters();
        juce::String table ("index\tname\tlabel\tdefault\tsteps\tdiscrete\tautomatable\ttext0\ttext1\ttext2\ttext3\ttext4\ttext5\ttext6\ttext7\ttext8\ttext9\ttext10\ttextDefault\n");
        auto statesFile = folder.getChildFile ("states.bin");
        statesFile.deleteFile();
        juce::FileOutputStream states (statesFile);
        const auto limit = juce::SystemStats::getEnvironmentVariable ("ILANA_PROBE_LIMIT", "100000").getIntValue();
        const auto steps = juce::jlimit (1, 101, juce::SystemStats::getEnvironmentVariable ("ILANA_PROBE_STEPS", "3").getIntValue());
        for (int i = 0; i < params.size() && i < limit; ++i)
        {
            auto* parameter = params[i];
            const auto original = parameter->getValue();
            table << i << "\t" << parameter->getName (128) << "\t" << parameter->getLabel() << "\t" << parameter->getDefaultValue()
                  << "\t" << parameter->getNumSteps() << "\t" << (parameter->isDiscrete() ? 1 : 0) << "\t" << (parameter->isAutomatable() ? 1 : 0);
            for (int k = 0; k <= 10; ++k)
                table << "\t" << parameter->getText ((float) k / 10.0f, 64).replaceCharacters ("\t\n", "  ");
            table << "\t" << parameter->getText (parameter->getDefaultValue(), 64).replaceCharacters ("\t\n", "  ") << "\n";

            // Positions 0..1 in ILANA_PROBE_STEPS steps (3: 0, 0.5, 1), then
            // just beside the default (step 1000): a setting at its default
            // is left out of the state, one a hair away is written.
            std::vector<std::pair<std::uint32_t, float>> positions;
            for (int k = 0; k < steps; ++k)
                positions.push_back ({ (std::uint32_t) k, steps == 1 ? 0.0f : (float) k / (float) (steps - 1) });
            const auto def = parameter->getDefaultValue();
            positions.push_back ({ 1000u, def < 0.999f ? def + 1.0e-4f : def - 1.0e-4f });
            for (const auto& [step, position] : positions)
            {
                parameter->setValueNotifyingHost (position);
                idle (plugin, 2, false);
                const auto state = componentState (plugin);
                writeU32 (states, (std::uint32_t) i);
                writeU32 (states, step);
                writeU32 (states, (std::uint32_t) state.getSize());
                states.write (state.getData(), state.getSize());
            }
            parameter->setValueNotifyingHost (original);
            idle (plugin, 2, false);
            if (i % 200 == 0)
                std::cout << i << " / " << params.size() << std::endl;
        }
        states.flush();
        folder.getChildFile ("params.tsv").replaceWithText (table);
        std::cout << "probed " << juce::jmin (limit, params.size()) << " parameters" << std::endl;
        return 0;
    }
}

namespace train
{
    // JUCE's VST3 host wraps the plugin's own state (for ilanaSynth, the
    // preset's XML in JUCE's binary form) as base64 in IComponent.
    bool loadIlanaPreset (juce::AudioPluginInstance& plugin, const juce::File& file)
    {
        auto preset = juce::XmlDocument::parse (file);
        juce::MemoryBlock hostState;
        plugin.getStateInformation (hostState);
        auto xml = juce::AudioProcessor::getXmlFromBinary (hostState.getData(), (int) hostState.getSize());
        auto* component = xml != nullptr ? xml->getChildByName ("IComponent") : nullptr;
        if (preset == nullptr || component == nullptr)
            return false;
        juce::MemoryBlock chunk;
        juce::AudioProcessor::copyXmlToBinary (*preset, chunk);
        component->deleteAllTextElements();
        component->addTextElement (chunk.toBase64Encoding());
        juce::MemoryBlock newState;
        juce::AudioProcessor::copyXmlToBinary (*xml, newState);
        plugin.setStateInformation (newState.getData(), (int) newState.getSize());
        return true;
    }

    // What playing looks like: a pedalled run, a held chord, a few fast
    // repeats, then the release. Returns the peak level.
    float play (juce::AudioPluginInstance& plugin)
    {
        auto peak = 0.0f;
        std::vector<presets::NoteEvent> events;
        for (int i = 0; i < 16; ++i)
            events.push_back ({ i * 0.12, i * 0.12 + 0.1, 48 + (i * 5) % 24, 50 + (i * 17) % 70 });
        for (const auto note : { 48, 55, 60, 64, 67, 72 })
            events.push_back ({ 2.2, 4.2, note, 90 });
        for (int i = 0; i < 6; ++i)
            events.push_back ({ 4.5 + i * 0.08, 4.5 + i * 0.08 + 0.05, 62, 110 });
        const int channels = juce::jmax (2, plugin.getTotalNumOutputChannels());
        juce::AudioBuffer<float> buffer (channels, blockSize);
        const auto totalBlocks = (int) (7.0 * sampleRate / blockSize);
        for (int block = 0; block < totalBlocks; ++block)
        {
            buffer.clear();
            juce::MidiBuffer midi;
            const auto start = block * blockSize;
            if (block == 0)
                midi.addEvent (juce::MidiMessage::controllerEvent (1, 64, 127), 0);
            if (start <= (int) (2.0 * sampleRate) && (int) (2.0 * sampleRate) < start + blockSize)
                midi.addEvent (juce::MidiMessage::controllerEvent (1, 64, 0), (int) (2.0 * sampleRate) - start);
            for (const auto& event : events)
            {
                const auto on = (int) std::llround (event.on * sampleRate);
                const auto off = (int) std::llround (event.off * sampleRate);
                if (on >= start && on < start + blockSize)
                    midi.addEvent (juce::MidiMessage::noteOn (1, event.note, (juce::uint8) event.velocity), on - start);
                if (off >= start && off < start + blockSize)
                    midi.addEvent (juce::MidiMessage::noteOff (1, event.note), off - start);
            }
            plugin.processBlock (buffer, midi);
            peak = juce::jmax (peak, buffer.getMagnitude (0, blockSize));
        }
        idle (plugin, (int) (2.0 * sampleRate / blockSize), false);
        return peak;
    }

    int run (juce::AudioPluginInstance& plugin, const juce::StringArray& folders)
    {
        std::cout << "init sound: peak " << play (plugin) << std::endl;
        int count = 0;
        for (const auto& folder : folders)
            for (const auto& file : juce::File (folder).findChildFiles (juce::File::findFiles, true, "*.ilanapreset"))
            {
                if (! loadIlanaPreset (plugin, file))
                {
                    std::cout << "could not load " << file.getFileName() << std::endl;
                    continue;
                }
                idle (plugin, 20, false);
                const auto peak = play (plugin);
                std::cout << "played " << file.getFileNameWithoutExtension() << ": peak " << peak << std::endl;
                ++count;
            }
        std::cout << "trained on " << count << " presets and the init sound" << std::endl;
        return 0;
    }
}

int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI juce;
    const auto presetMode = argc >= 5 && juce::String (argv[1]) == "--presets";
    const auto trainMode = argc >= 3 && juce::String (argv[1]) == "--train";
    const auto probeMode = argc >= 4 && juce::String (argv[1]) == "--probe";
    if (presetMode || trainMode || probeMode)
    {
        juce::VST3PluginFormat vst3;
        juce::OwnedArray<juce::PluginDescription> types;
        vst3.findAllTypesForFile (types, juce::String (argv[2]));
        juce::AudioPluginFormatManager formats;
        formats.addFormat (new juce::VST3PluginFormat());
        juce::String error;
        auto plugin = types.isEmpty() ? nullptr : formats.createPluginInstance (*types[0], sampleRate, blockSize, error);
        if (plugin == nullptr)
        {
            std::cout << "could not load " << argv[2] << ": " << error << std::endl;
            return 1;
        }
        plugin->enableAllBuses();
        plugin->setPlayConfigDetails (0, juce::jmax (2, plugin->getTotalNumOutputChannels()), sampleRate, blockSize);
        plugin->prepareToPlay (sampleRate, blockSize);
        plugin->setNonRealtime (true);
        idle (*plugin, 300);
        if (probeMode)
        {
            const auto result = probe::run (*plugin, juce::File::getCurrentWorkingDirectory().getChildFile (juce::String (argv[3])));
            plugin->releaseResources();
            return result;
        }
        if (trainMode)
        {
            juce::StringArray folders;
            for (int i = 3; i < argc; ++i)
                folders.add (juce::String (argv[i]));
            const auto result = train::run (*plugin, folders);
            plugin->releaseResources();
            return result;
        }
        if (juce::String (argv[3]) == "--inspect")
        {
            juce::MemoryBlock state;
            plugin->getStateInformation (state);
            if (auto xml = juce::AudioProcessor::getXmlFromBinary (state.getData(), (int) state.getSize()))
            {
                std::cout << "host state tag " << xml->getTagName() << std::endl;
                for (auto* child : xml->getChildIterator())
                {
                    juce::MemoryBlock data;
                    data.fromBase64Encoding (child->getAllSubText());
                    std::cout << "  " << child->getTagName() << ": " << data.getSize() << " bytes, starts "
                              << juce::String::toHexString (data.getData(), juce::jmin (96, (int) data.getSize()))
                              << " '" << juce::String::fromUTF8 ((const char*) data.getData(), juce::jmin (48, (int) data.getSize())) << "'" << std::endl;
                }
            }
            else
            {
                std::cout << "state is not XML: " << state.getSize() << " bytes, starts "
                          << juce::String::toHexString (state.getData(), juce::jmin (16, (int) state.getSize())) << std::endl;
            }
            return 0;
        }
        const auto result = presets::run (*plugin, juce::File (juce::String (argv[3])),
                                          juce::File::getCurrentWorkingDirectory().getChildFile (juce::String (argv[4])));
        plugin->releaseResources();
        return result;
    }

    if (argc < 4)
    {
        std::cout << "usage: ilanaRefHost <plugin.vst3> <output folder> <name> [note:velocity ...]" << std::endl;
        return 1;
    }
    const juce::File pluginFile { juce::String (argv[1]) };
    const juce::File folder (juce::File::getCurrentWorkingDirectory().getChildFile (juce::String (argv[2])));
    const juce::String name { argv[3] };
    folder.createDirectory();

    std::vector<std::pair<int, int>> notes;
    for (int i = 4; i < argc; ++i)
    {
        const juce::String item (argv[i]);
        notes.push_back ({ item.upToFirstOccurrenceOf (":", false, false).getIntValue(),
                           item.fromFirstOccurrenceOf (":", false, false).getIntValue() });
    }
    if (notes.empty())
        for (int velocity : { 40, 120 })
            for (int note : { 40, 60, 84 })
                notes.push_back ({ note, velocity });

    juce::AudioPluginFormatManager formats;
    formats.addFormat (new juce::VST3PluginFormat());
    juce::OwnedArray<juce::PluginDescription> types;
    juce::VST3PluginFormat vst3;
    vst3.findAllTypesForFile (types, pluginFile.getFullPathName());
    if (types.isEmpty())
    {
        std::cout << "no plugin found in " << pluginFile.getFullPathName() << std::endl;
        return 1;
    }

    juce::String error;
    auto plugin = formats.createPluginInstance (*types[0], sampleRate, blockSize, error);
    if (plugin == nullptr)
    {
        std::cout << "could not load: " << error << std::endl;
        return 1;
    }
    std::cout << "loaded " << plugin->getName() << ", " << plugin->getTotalNumOutputChannels() << " outputs" << std::endl;

    plugin->enableAllBuses();
    plugin->setPlayConfigDetails (0, juce::jmax (2, plugin->getTotalNumOutputChannels()), sampleRate, blockSize);
    plugin->prepareToPlay (sampleRate, blockSize);
    plugin->setNonRealtime (true);
    // Give sample-based or lazily-initialised plugins time to get ready.
    idle (*plugin, 300);

    const int channels = juce::jmax (2, plugin->getTotalNumOutputChannels());
    const int heldBlocks = (int) (4.0 * sampleRate / blockSize);
    const int totalBlocks = (int) (5.0 * sampleRate / blockSize);
    for (const auto& [note, velocity] : notes)
    {
        juce::AudioBuffer<float> buffer (channels, blockSize);
        juce::AudioBuffer<float> output (1, blockSize * totalBlocks);
        for (int block = 0; block < totalBlocks; ++block)
        {
            buffer.clear();
            juce::MidiBuffer midi;
            if (block == 0) midi.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) velocity), 0);
            if (block == heldBlocks) midi.addEvent (juce::MidiMessage::noteOff (1, note), 0);
            plugin->processBlock (buffer, midi);
            output.copyFrom (0, block * blockSize, buffer, 0, 0, blockSize);
            output.addFrom (0, block * blockSize, buffer, 1, 0, blockSize);
        }
        output.applyGain (0.5f);
        const auto file = folder.getChildFile (name + ".v" + juce::String (velocity) + ".n" + juce::String (note) + ".wav");
        writeWav (file, output);
        std::cout << file.getFileName() << " peak " << output.getMagnitude (0, output.getNumSamples()) << std::endl;
        idle (*plugin, 200);
    }
    plugin->releaseResources();
    plugin.reset();
    return 0;
}
