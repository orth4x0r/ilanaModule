#pragma once

#include <juce_core/juce_core.h>

// Serum 2 preset files (.SerumPreset; also its other Xfer files, such as
// .SerumFX and .XferArpBank). The layout, as found by the open-source
// readers (KennethWussmann/serum-preset-packager, CharlesBT/
// node-serum2-preset-packager) and checked on all 626 factory presets:
//   "XferJson\0", u32 JSON size, u32 0, the metadata JSON (name, author,
//   tags, product version);
//   u32 CBOR size, u32 2, one Zstandard frame holding the CBOR data.
// All sizes little-endian. The CBOR is a map of named modules
// ("Oscillator0", "VoiceFilter0", "Env0", "LFO0", "ModSlot0", "FXRack0",
// ...), each with "plainParams": a map of the settings that differ from
// Serum's defaults, or the string "default".
namespace serumimport
{
struct SerumFile
{
    juce::var metadata; // the JSON header
    juce::var data;     // the CBOR body, as juce::var (maps are DynamicObjects;
                        // byte strings MemoryBlocks; float arrays stay arrays)
};

// Reads the bytes of a .SerumPreset. Returns false (with a reason) when the
// file is not one or is damaged.
bool readSerumFile (const void* bytes, size_t size, SerumFile& out, juce::String& error);
bool readSerumFile (const juce::File& file, SerumFile& out, juce::String& error);

// The CBOR decoder on its own (RFC 8949: the types Serum writes: integers,
// floats of 16/32/64 bits, text and byte strings, arrays, maps, true, false,
// null; tags are skipped). Returns false on malformed or truncated input.
bool decodeCbor (const void* bytes, size_t size, juce::var& out);
} // namespace serumimport
