#pragma once

#include "ModalBowedNotes.h"
#include <algorithm>
#include <cmath>

// (2026-12-06) Reading Modal Bowed's per-note tables (ModalBowedNotes.h), the bowed
// ones (Table) and the pizzicato's (PizzTable) alike.
namespace ModalBowedTables
{
    // A note's row: the nearest MIDI note's, below first the first's (weight 1 when the
    // table holds below, else 0), above last the last's, faded out over fadeAbove semitones.
    template <typename Table>
    inline auto rowFor (const Table& table, int midi, double& weight) noexcept -> decltype (table.rows)
    {
        auto note = midi;
        weight = 1.0;
        if (note < table.first)
        {
            note = table.first;
            weight = table.holdBelow ? 1.0 : 0.0;
        }
        else if (note > table.last)
        {
            weight = table.fadeAbove > 0 ? std::max (0.0, 1.0 - (double) (note - table.last) / table.fadeAbove) : 0.0;
            note = table.last;
        }
        return table.rows + (note - table.first);
    }

    // A table's weight by SIZE, at u = log size / log cello: 1 at its own size, fading over
    // sizeFadeLeft toward smaller sizes and sizeFadeRight toward larger ones (0: held past it).
    template <typename Table>
    inline double sizeWeight (const Table& table, double u, double cello) noexcept
    {
        const auto own = std::log (table.size) / std::log (cello);
        const auto width = u >= own ? table.sizeFadeRight : table.sizeFadeLeft;
        return width <= 0.0 ? 1.0 : std::clamp (1.0 - std::abs (u - own) / width, 0.0, 1.0);
    }

    // (2026-12-07) A pluck's per-note parts, summed over the pizzicato tables by their weights:
    // its loudness and room (dB, decay factors), and (round 4) the body's level, widths and
    // direct path, and the finger's snap (each partial's level falls snapDb (hz / 2 kHz)^snapTilt
    // dB, 60 at most, over snapMs, a time constant). All defaults (and no weight) change nothing.
    struct PluckParts
    {
        double weight = 0.0, outputDb = 0.0, roomDb = 0.0, roomLow = 0.0, roomHigh = 0.0;
        double bodyDb = 0.0, bodyWide = 0.0, directDb = 0.0, snapDb = 0.0, snapMs = 0.0, snapTilt = 0.0;

        template <typename Row>
        void add (double w, const Row& r) noexcept
        {
            outputDb += w * (double) r.outputDb, roomDb += w * (double) r.roomDb, weight += w;
            roomLow += w * (double) r.roomLow, roomHigh += w * (double) r.roomHigh;
            bodyDb += w * (double) r.bodyDb, bodyWide += w * std::log ((double) r.bodyWide), directDb += w * (double) r.directDb;
            snapDb += w * (double) r.snapDb, snapMs += w * (double) r.snapMs, snapTilt += w * (double) r.snapTilt;
        }
        float roomLowK() const noexcept { return (float) (weight > 0.0 ? roomLow / weight : 1.0); }
        float roomHighK() const noexcept { return (float) (weight > 0.0 ? roomHigh / weight : 1.0); }
        float room() const noexcept { return weight > 0.0 && roomDb / weight > -59.0 ? (float) (std::min (1.0, weight) * std::pow (10.0, roomDb / weight / 20.0)) : 0.0f; }
        bool body() const noexcept { return weight > 0.0 && (bodyDb != 0.0 || bodyWide != 0.0 || directDb != 0.0); }
        float bodyGain() const noexcept { return body() ? (float) std::pow (10.0, bodyDb / weight / 20.0) : 1.0f; }
        float bodyWidth() const noexcept { return body() ? (float) std::exp (bodyWide / weight) : 1.0f; }
        float direct() const noexcept { return body() ? (float) std::pow (10.0, directDb / weight / 20.0) : 1.0f; }
        bool snapOn() const noexcept { return weight > 0.0 && snapDb > 0.0; }
        float snapAt (double hz) const noexcept { return snapOn() ? (float) std::min (60.0, snapDb / weight * std::pow (hz / 2000.0, snapTilt / weight)) : 0.0f; }
        float gone (double seconds) const noexcept { return (float) (1.0 - std::exp (-seconds / (std::max (1.0, snapMs / weight) * 0.001))); }
    };
}
