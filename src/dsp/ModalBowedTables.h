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
}
