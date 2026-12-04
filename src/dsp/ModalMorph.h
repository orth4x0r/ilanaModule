#pragma once

// K2's MORPH pairing, shared by the Modal Engine's body morph (ModalEngine.h)
// and K3b's body edit on the Modal Piano and Modal Guitar (ModalPianoEdits.h):
// each A mode paired once with the nearest B mode in log pitch, one to one,
// the closest pair first (each A mode keeps its nearest free B mode, found
// again only when that one is taken). Slots 0..countA-1 are the A modes in
// order (slotB -1: unpaired, it fades out); the B modes left over follow
// (slotA -1: they fade in). Returns the number of slots (at most countA +
// countB, both at most maxModes).

#include <cmath>

namespace ModalMorph
{
template <int maxModes>
int pairNearest (const double* lnHzA, int countA, const double* lnHzB, int countB, int* slotA, int* slotB)
{
    bool takenB[maxModes] {};
    int nearest[maxModes];
    double distance[maxModes];
    const auto findNearest = [&] (int j)
    {
        nearest[j] = -1;
        distance[j] = 1.0e300;
        for (int k = 0; k < countB; ++k)
            if (! takenB[k] && std::abs (lnHzA[j] - lnHzB[k]) < distance[j])
            {
                distance[j] = std::abs (lnHzA[j] - lnHzB[k]);
                nearest[j] = k;
            }
    };
    for (int j = 0; j < countA; ++j)
    {
        slotA[j] = j;
        slotB[j] = -1;
        findNearest (j);
    }
    for (int pairs = 0; pairs < (countA < countB ? countA : countB); ++pairs)
    {
        auto best = -1;
        for (int j = 0; j < countA; ++j)
            if (slotB[j] < 0 && nearest[j] >= 0 && (best < 0 || distance[j] < distance[best]))
                best = j;
        if (best < 0)
            break;
        const auto k = nearest[best];
        slotB[best] = k;
        takenB[k] = true;
        for (int j = 0; j < countA; ++j)
            if (slotB[j] < 0 && nearest[j] == k)
                findNearest (j);
    }
    auto slot = countA;
    for (int k = 0; k < countB; ++k)
        if (! takenB[k])
        {
            slotA[slot] = -1;
            slotB[slot] = k;
            ++slot;
        }
    return slot;
}
} // namespace ModalMorph
