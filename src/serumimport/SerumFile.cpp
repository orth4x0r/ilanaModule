#include "SerumFile.h"

#include <zstd.h>

#include <cmath>
#include <cstring>
#include <limits>

namespace serumimport
{
namespace
{
std::uint32_t readU32 (const std::uint8_t* p)
{
    return (std::uint32_t) p[0] | ((std::uint32_t) p[1] << 8) | ((std::uint32_t) p[2] << 16) | ((std::uint32_t) p[3] << 24);
}

struct CborReader
{
    const std::uint8_t* p;
    const std::uint8_t* end;
    int depth = 0;

    bool need (size_t n) const { return (size_t) (end - p) >= n; }

    bool readArgument (int info, std::uint64_t& value)
    {
        if (info < 24) { value = (std::uint64_t) info; return true; }
        int bytes = info == 24 ? 1 : info == 25 ? 2 : info == 26 ? 4 : info == 27 ? 8 : 0;
        if (bytes == 0 || ! need ((size_t) bytes))
            return false;
        value = 0;
        for (int i = 0; i < bytes; ++i)
            value = (value << 8) | *p++;
        return true;
    }

    static double halfToDouble (std::uint16_t h)
    {
        const int exponent = (h >> 10) & 0x1f;
        const int mantissa = h & 0x3ff;
        double v;
        if (exponent == 0)
            v = std::ldexp ((double) mantissa, -24);
        else if (exponent != 31)
            v = std::ldexp ((double) (mantissa + 1024), exponent - 25);
        else
            v = mantissa == 0 ? INFINITY : NAN;
        return (h & 0x8000) ? -v : v;
    }

    bool read (juce::var& out)
    {
        if (! need (1) || ++depth > 64)
            return false;
        const auto initial = *p++;
        const int major = initial >> 5;
        const int info = initial & 0x1f;
        bool ok = true;
        switch (major)
        {
            case 0:
            case 1:
            {
                std::uint64_t v = 0;
                if (! readArgument (info, v)) { ok = false; break; }
                if (major == 0)
                    out = v <= (std::uint64_t) std::numeric_limits<juce::int64>::max() ? juce::var ((juce::int64) v) : juce::var ((double) v);
                else
                    out = juce::var (-1 - (juce::int64) juce::jmin (v, (std::uint64_t) std::numeric_limits<juce::int64>::max() - 1));
                // Small integers as int, as JSON-read files have them.
                if (out.isInt64() && (juce::int64) out >= std::numeric_limits<int>::min() && (juce::int64) out <= std::numeric_limits<int>::max())
                    out = (int) (juce::int64) out;
                break;
            }
            case 2:
            case 3:
            {
                if (info == 31) { ok = false; break; } // indefinite strings: Serum doesn't write them
                std::uint64_t n = 0;
                if (! readArgument (info, n) || ! need ((size_t) n)) { ok = false; break; }
                if (major == 2)
                    out = juce::var (juce::MemoryBlock (p, (size_t) n));
                else
                    out = juce::String::fromUTF8 ((const char*) p, (int) n);
                p += n;
                break;
            }
            case 4:
            {
                juce::Array<juce::var> items;
                if (info == 31)
                {
                    while (ok && need (1) && *p != 0xff) { juce::var item; ok = read (item); items.add (item); }
                    ok = ok && need (1);
                    if (ok) ++p;
                }
                else
                {
                    std::uint64_t n = 0;
                    if (! readArgument (info, n) || n > (std::uint64_t) (end - p)) { ok = false; break; }
                    items.ensureStorageAllocated ((int) n);
                    for (std::uint64_t i = 0; ok && i < n; ++i) { juce::var item; ok = read (item); items.add (item); }
                }
                out = items;
                break;
            }
            case 5:
            {
                auto* object = new juce::DynamicObject();
                out = juce::var (object);
                auto pair = [&]
                {
                    juce::var key, value;
                    if (! read (key) || ! read (value))
                        return false;
                    object->setProperty (juce::Identifier (key.toString().isNotEmpty() ? key.toString() : juce::String ("_")), value);
                    return true;
                };
                if (info == 31)
                {
                    while (ok && need (1) && *p != 0xff) ok = pair();
                    ok = ok && need (1);
                    if (ok) ++p;
                }
                else
                {
                    std::uint64_t n = 0;
                    if (! readArgument (info, n) || n > (std::uint64_t) (end - p)) { ok = false; break; }
                    for (std::uint64_t i = 0; ok && i < n; ++i) ok = pair();
                }
                break;
            }
            case 6:
            {
                std::uint64_t tag = 0;
                ok = readArgument (info, tag) && read (out);
                break;
            }
            case 7:
            {
                if (info == 20) out = false;
                else if (info == 21) out = true;
                else if (info == 22 || info == 23) out = juce::var();
                else if (info == 25 && need (2)) { out = halfToDouble ((std::uint16_t) ((p[0] << 8) | p[1])); p += 2; }
                else if (info == 26 && need (4))
                {
                    const std::uint32_t bits = ((std::uint32_t) p[0] << 24) | ((std::uint32_t) p[1] << 16) | ((std::uint32_t) p[2] << 8) | p[3];
                    float f;
                    std::memcpy (&f, &bits, 4);
                    out = (double) f;
                    p += 4;
                }
                else if (info == 27 && need (8))
                {
                    std::uint64_t bits = 0;
                    for (int i = 0; i < 8; ++i) bits = (bits << 8) | p[i];
                    double d;
                    std::memcpy (&d, &bits, 8);
                    out = d;
                    p += 8;
                }
                else if (info < 24) out = juce::var();
                else ok = false;
                break;
            }
            default: ok = false; break;
        }
        --depth;
        return ok;
    }
};
} // namespace

bool decodeCbor (const void* bytes, size_t size, juce::var& out)
{
    CborReader reader { static_cast<const std::uint8_t*> (bytes), static_cast<const std::uint8_t*> (bytes) + size };
    return reader.read (out);
}

bool readSerumFile (const void* bytes, size_t size, SerumFile& out, juce::String& error)
{
    static constexpr char magic[] = "XferJson"; // followed by a zero byte
    const auto* b = static_cast<const std::uint8_t*> (bytes);
    if (size < 9 + 8 || std::memcmp (b, magic, 9) != 0)
    {
        error = "not a Serum 2 file (no XferJson header)";
        return false;
    }
    size_t offset = 9;
    const auto jsonSize = (size_t) readU32 (b + offset);
    offset += 8;
    if (jsonSize > size - offset)
    {
        error = "the header is cut short";
        return false;
    }
    out.metadata = juce::JSON::parse (juce::String::fromUTF8 ((const char*) b + offset, (int) jsonSize));
    offset += jsonSize;
    if (size - offset < 8)
    {
        error = "no settings after the header";
        return false;
    }
    const auto cborSize = (size_t) readU32 (b + offset);
    offset += 8;
    constexpr size_t maxCbor = 512u * 1024u * 1024u; // embedded audio can be large, not this large
    if (cborSize == 0 || cborSize > maxCbor)
    {
        error = "the settings block has an unlikely size";
        return false;
    }
    juce::MemoryBlock cbor (cborSize);
    const auto got = ZSTD_decompress (cbor.getData(), cborSize, b + offset, size - offset);
    if (ZSTD_isError (got) || got != cborSize)
    {
        error = juce::String ("the settings block does not decompress (") + (ZSTD_isError (got) ? ZSTD_getErrorName (got) : "size differs") + ")";
        return false;
    }
    if (! decodeCbor (cbor.getData(), cbor.getSize(), out.data) || ! out.data.isObject())
    {
        error = "the settings block is damaged";
        return false;
    }
    return true;
}

bool readSerumFile (const juce::File& file, SerumFile& out, juce::String& error)
{
    juce::MemoryBlock bytes;
    if (! file.loadFileAsData (bytes))
    {
        error = "could not read " + file.getFileName();
        return false;
    }
    return readSerumFile (bytes.getData(), bytes.getSize(), out, error);
}
} // namespace serumimport
