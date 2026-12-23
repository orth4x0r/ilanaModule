// The Serum 2 preset import (src/serumimport): a .SerumPreset written here
// (no Serum files in the repository: its CBOR built by hand, in a Zstandard
// frame of one raw block) reads back. ILANA_SERUM_DIR=<folder> also reads
// every .SerumPreset under that folder (Serum's factory presets on a
// machine with Serum 2). Included by TableTest.cpp; ILANA_TEST_ONLY=serum runs only these.

namespace SerumLab
{
struct Cbor
{
    std::vector<std::uint8_t> bytes;
    void head (int major, std::uint64_t n)
    {
        const auto m = (std::uint8_t) (major << 5);
        if (n < 24) { bytes.push_back ((std::uint8_t) (m | n)); return; }
        int count = n < 0x100 ? 1 : n < 0x10000 ? 2 : n < 0x100000000ull ? 4 : 8;
        bytes.push_back ((std::uint8_t) (m | (count == 1 ? 24 : count == 2 ? 25 : count == 4 ? 26 : 27)));
        for (int i = count - 1; i >= 0; --i)
            bytes.push_back ((std::uint8_t) (n >> (8 * i)));
    }
    Cbor& map (int n) { head (5, (std::uint64_t) n); return *this; }
    Cbor& array (int n) { head (4, (std::uint64_t) n); return *this; }
    Cbor& text (const char* s) { const auto n = std::strlen (s); head (3, n); bytes.insert (bytes.end(), s, s + n); return *this; }
    Cbor& integer (long long v) { if (v >= 0) head (0, (std::uint64_t) v); else head (1, (std::uint64_t) (-1 - v)); return *this; }
    Cbor& real (double d)
    {
        std::uint64_t bits;
        std::memcpy (&bits, &d, 8);
        bytes.push_back (0xfb);
        for (int i = 7; i >= 0; --i) bytes.push_back ((std::uint8_t) (bits >> (8 * i)));
        return *this;
    }
    Cbor& half (std::uint16_t h) { bytes.push_back (0xf9); bytes.push_back ((std::uint8_t) (h >> 8)); bytes.push_back ((std::uint8_t) h); return *this; }
    Cbor& single (float f)
    {
        std::uint32_t bits;
        std::memcpy (&bits, &f, 4);
        bytes.push_back (0xfa);
        for (int i = 3; i >= 0; --i) bytes.push_back ((std::uint8_t) (bits >> (8 * i)));
        return *this;
    }
    Cbor& boolean (bool b) { bytes.push_back (b ? 0xf5 : 0xf4); return *this; }
};

inline void putU32 (std::vector<std::uint8_t>& out, std::uint32_t v)
{
    for (int i = 0; i < 4; ++i) out.push_back ((std::uint8_t) (v >> (8 * i)));
}

// A whole .SerumPreset around the given CBOR: the zstd frame is one raw
// (stored) block, which every zstd decoder reads.
inline juce::MemoryBlock file (const std::vector<std::uint8_t>& cbor, const juce::String& metaJson)
{
    std::vector<std::uint8_t> out;
    const char magic[] = "XferJson";
    out.insert (out.end(), magic, magic + 9);
    const auto meta = metaJson.toStdString();
    putU32 (out, (std::uint32_t) meta.size());
    putU32 (out, 0);
    out.insert (out.end(), meta.begin(), meta.end());
    putU32 (out, (std::uint32_t) cbor.size());
    putU32 (out, 2);
    putU32 (out, 0xFD2FB528u);           // zstd magic
    out.push_back (0x00);                // frame header: no content size, no checksum, window follows
    out.push_back (0x58);                // window descriptor (8 MB)
    const auto blockHeader = (std::uint32_t) (1u | (0u << 1) | ((std::uint32_t) cbor.size() << 3)); // last, raw
    out.push_back ((std::uint8_t) blockHeader);
    out.push_back ((std::uint8_t) (blockHeader >> 8));
    out.push_back ((std::uint8_t) (blockHeader >> 16));
    out.insert (out.end(), cbor.begin(), cbor.end());
    return juce::MemoryBlock (out.data(), out.size());
}
} // namespace SerumLab

static void runSerumImportTests()
{
    using namespace SerumLab;
    {
        Cbor c;
        c.map (5)
            .text ("presetName").text ("Serum Test")
            .text ("Env0").map (1).text ("plainParams").map (2)
                .text ("kParamAttack").real (0.25)
                .text ("kParamSustain").single (0.5f)
            .text ("Env1").map (1).text ("plainParams").text ("default")
            .text ("scale").array (4).integer (0).integer (-2).integer (100000).half (0x3c00) // 1.0
            .text ("mpeEnabled").boolean (true);
        const auto bytes = file (c.bytes, "{\"presetName\":\"Serum Test\",\"presetAuthor\":\"Tester\",\"tags\":[\"Lead\"]}");
        serumimport::SerumFile serum;
        juce::String error;
        const auto ok = serumimport::readSerumFile (bytes.getData(), bytes.getSize(), serum, error);
        check (ok, "serum: a hand-built preset reads (" + error + ")");
        check (serum.metadata["presetAuthor"].toString() == "Tester" && serum.data["presetName"].toString() == "Serum Test",
               "serum: the header and the body's text");
        const auto env = serum.data["Env0"]["plainParams"];
        check (std::abs ((double) env["kParamAttack"] - 0.25) < 1.0e-9 && std::abs ((double) env["kParamSustain"] - 0.5) < 1.0e-9,
               "serum: doubles and singles");
        check (serum.data["Env1"]["plainParams"].toString() == "default", "serum: a module at its defaults");
        const auto* scale = serum.data["scale"].getArray();
        check (scale != nullptr && scale->size() == 4 && (int) (*scale)[1] == -2 && (int) (*scale)[2] == 100000
                   && std::abs ((double) (*scale)[3] - 1.0) < 1.0e-9,
               "serum: an array of negative, wide and half-float numbers");
        check ((bool) serum.data["mpeEnabled"], "serum: booleans");

        // Damaged files are refused, not crashed on.
        for (size_t cut : { (size_t) 5, (size_t) 20, bytes.getSize() - 3 })
        {
            serumimport::SerumFile broken;
            check (! serumimport::readSerumFile (bytes.getData(), cut, broken, error), "serum: a file cut at " + juce::String ((int) cut) + " bytes is refused");
        }
        const char notSerum[] = "{\"not\": \"serum\"}";
        serumimport::SerumFile other;
        check (! serumimport::readSerumFile (notSerum, sizeof (notSerum), other, error), "serum: a file without XferJson is refused");
    }

    // A small hand-built preset converts and loads: an envelope time in
    // seconds, a filter by Serum's type name and 0..1 cutoff, an LFO route
    // and a named macro. Missing modules stay at Serum's defaults.
    {
        Cbor c;
        c.map (5)
            .text ("Env0").map (1).text ("plainParams").map (1).text ("kParamAttack").real (0.5)
            .text ("VoiceFilter0").map (1).text ("plainParams").map (3)
                .text ("kParamEnable").real (1.0).text ("kParamType").text ("MgL24").text ("kParamFreq").real (0.5)
            .text ("ModSlot0").map (5)
                .text ("source").array (2).integer (6).integer (0)
                .text ("destModuleTypeString").text ("VoiceFilter")
                .text ("destModuleID").integer (0)
                .text ("destModuleParamName").text ("kParamFreq")
                .text ("plainParams").map (1).text ("kParamAmount").real (50.0)
            .text ("Macro0").map (2).text ("name").text ("Bright").text ("plainParams").text ("default")
            .text ("Oscillator0").map (1).text ("plainParams").text ("default");
        const auto bytes = file (c.bytes, "{\"fileType\":\"SerumPreset\",\"presetName\":\"LD - Lab Lead\",\"presetAuthor\":\"Tester\"}");
        const auto temp = juce::File::createTempFile (".SerumPreset");
        temp.replaceWithData (bytes.getData(), bytes.getSize());

        serumimport::Conversion conversion;
        check (serumimport::convertFile (temp, conversion), "serum: a hand-built preset converts");
        auto value = [&] (const juce::String& id)
        {
            float v = std::numeric_limits<float>::quiet_NaN();
            for (const auto& [key, x] : conversion.values)
                if (key == id) v = x; // the last one wins, as when applied
            return v;
        };
        check (std::abs (value ("amp_attack") - 0.5f) < 1.0e-3f, "serum: envelope 1 attack in seconds (" + juce::String (value ("amp_attack")) + ")");
        check (std::abs (value ("f1_cutoff") - 8.0f * std::sqrt (22050.0f / 8.0f)) < 1.0f, "serum: filter cutoff from 0..1 (" + juce::String (value ("f1_cutoff")) + ")");
        check (value ("f1_slope") == 1.0f, "serum: MgL24 is a 24 dB filter");
        check (value ("mod1_src") == (float) (int) Mod::lfoSourceFor (0) && value ("mod1_amt") > 0.0f, "serum: LFO 1 > filter cutoff route");
        check (conversion.macroNames.size() > 0 && conversion.macroNames[0] == "Bright", "serum: macro names");

        IlanaSynthAudioProcessor processor;
        juce::StringArray notes;
        check (processor.loadSerumPreset (temp, notes), "serum: the processor loads it");
        check (processor.getCurrentPresetName() == "LD - Lab Lead" && processor.getMacroName (0) == "Bright", "serum: name and macro after loading");
        auto* attack = processor.apvts.getParameter ("amp_attack");
        check (attack != nullptr && std::abs (attack->convertFrom0to1 (attack->getValue()) - 0.5f) < 0.01f, "serum: the loaded attack");
        temp.deleteFile();
    }

    // A route into the sub's level arrives; one into a macro is left out with
    // a note. Two warps by other oscillators keep their own amounts.
    {
        Cbor c;
        const auto route = [&c] (const char* slot, int source, const char* type, int id, const char* key, double amount)
        {
            c.text (slot).map (5)
                .text ("source").array (2).integer (source).integer (0)
                .text ("destModuleTypeString").text (type)
                .text ("destModuleID").integer (id)
                .text ("destModuleParamName").text (key)
                .text ("plainParams").map (1).text ("kParamAmount").real (amount);
        };
        const auto oscillator = [&c] (const char* name)
        { c.text (name).map (1).text ("plainParams").map (1).text ("kParamEnable").real (1.0); };
        c.map (7);
        c.text ("Oscillator0").map (2)
            .text ("plainParams").text ("default")
            .text ("WTOsc0").map (1).text ("plainParams").map (4)
                .text ("kParamWarpMenu").text ("kFM_OSC").text ("kParamWarp").real (0.2)
                .text ("kParamWarpMenu2").text ("kFM_OSC2").text ("kParamWarp2").real (0.7);
        oscillator ("Oscillator1");
        oscillator ("Oscillator2");
        c.text ("Oscillator4").map (1).text ("plainParams").map (3)
            .text ("kParamEnable").real (1.0).text ("kParamOctave").real (-1.0).text ("kParamVolume").real (0.0);
        route ("ModSlot0", 25, "Oscillator", 4, "kParamVolume", 50.0);
        route ("ModSlot1", 6, "Macro", 1, "kParamValue", 50.0);
        c.text ("Macro0").map (2).text ("name").text ("Bright").text ("plainParams").text ("default");
        const auto bytes = file (c.bytes, "{\"presetName\":\"Routes\"}");
        const auto temp = juce::File::createTempFile (".SerumPreset");
        temp.replaceWithData (bytes.getData(), bytes.getSize());
        IlanaSynthAudioProcessor processor;
        juce::StringArray notes;
        check (processor.loadSerumPreset (temp, notes), "serum: the routes preset loads");
        temp.deleteFile();
        const auto value = [&processor] (const juce::String& id) { return processor.apvts.getRawParameterValue (id)->load(); };
        check ((int) value ("mod1_dst") == Mod::destinationForParamId ("subosc_level") && value ("mod1_amt") > 0.05f,
               "serum: a macro into the sub's level arrives (" + juce::String (value ("mod1_amt")) + ")");
        check (notes.joinIntoString (" ").contains ("Macro"), "serum: a route into a macro is noted (" + notes.joinIntoString (" ") + ")");
        const auto ratio = value ("fm_3to1") / juce::jmax (1.0e-6f, value ("fm_amount"));
        check (std::abs (ratio - 3.5f) < 0.05f, "serum: two FM warps on one oscillator keep their own amounts (" + juce::String (value ("fm_amount")) + ", "
                                                    + juce::String (value ("fm_3to1")) + ")");
    }

    // Every factory preset of an installed Serum 2, when pointed at it.
    if (const auto dir = juce::SystemStats::getEnvironmentVariable ("ILANA_SERUM_DIR", ""); dir.isNotEmpty())
    {
        int read = 0, failed = 0;
        for (const auto& entry : juce::RangedDirectoryIterator (juce::File (dir), true, "*.SerumPreset"))
        {
            serumimport::SerumFile serum;
            juce::String error;
            if (serumimport::readSerumFile (entry.getFile(), serum, error) && serum.data.hasProperty ("Oscillator0"))
                ++read;
            else
            {
                ++failed;
                std::cout << "  serum: " << entry.getFile().getFileName() << ": " << error << std::endl;
            }
        }
        std::cout << "  serum: read " << read << " presets from " << dir << ", " << failed << " failed" << std::endl;
        check (failed == 0 && read > 0, "serum: every preset in ILANA_SERUM_DIR reads");

        // Every preset converts; the most common notes show what is left out.
        int converted = 0, empty = 0;
        std::map<juce::String, int> noteCounts;
        for (const auto& entry : juce::RangedDirectoryIterator (juce::File (dir), true, "*.SerumPreset"))
        {
            serumimport::Conversion c;
            if (! serumimport::convertFile (entry.getFile(), c)) { ++empty; continue; }
            ++converted;
            if (c.values.empty()) ++empty;
            for (const auto& n : c.notes)
                ++noteCounts[n.upToFirstOccurrenceOf (":", false, false).substring (0, 70)];
        }
        std::vector<std::pair<int, juce::String>> top;
        for (const auto& [n, k] : noteCounts) top.push_back ({ k, n });
        std::sort (top.rbegin(), top.rend());
        for (size_t i = 0; i < top.size() && i < 40; ++i)
            std::cout << "  serum note x" << top[i].first << ": " << top[i].second << std::endl;
        std::cout << "  serum: converted " << converted << ", empty " << empty << std::endl;
        check (empty == 0 && converted == read, "serum: every preset in ILANA_SERUM_DIR converts");
    }
}
