#pragma once

// K3b: the Modal Piano's and Modal Guitar's kit edits (what each does:
// ModalPianoKit.h), as ModalPiano's members. Included at the end of
// ModalPiano.h; nothing here runs while every knob is neutral and no body
// is chosen (but applyShape, SIZE and SCALE's own, which K3b's body follows).

#include "ModalMorph.h"

inline void ModalPiano::setEdits (const ModalPianoKit::Knobs& knobs)
{
    const auto unit = [] (float x, float low, float fallback) { return std::isfinite (x) ? juce::jlimit (low, 1.0f, x) : fallback; };
    const auto stretch = unit (knobs.stretch, -1.0f, 0.0f), oddEven = unit (knobs.oddEven, -1.0f, 0.0f), tilt = unit (knobs.tilt, -1.0f, 0.0f);
    if (stretch != kit.stretch || oddEven != kit.oddEven)
    {
        kit.stretch = stretch;
        kit.oddEven = oddEven;
        pitchDirty = shapeDbDirty = true;
    }
    if (tilt != kit.tilt)
    {
        kit.tilt = tilt;
        for (int k = 0; k < ModalPianoKit::maxPartials; ++k)
            kit.tiltFactor[k] = std::exp2 (0.8f * tilt * juce::jmin (std::log2 ((float) (k + 1)), 5.0f));
    }
    kit.attack = unit (knobs.attack, 0.0f, 1.0f);
    kit.morphTarget = unit (knobs.morph, 0.0f, 1.0f);
    kit.wanted = knobs.body != nullptr;
    if (knobs.body != nullptr && (knobs.body != kit.part || knobs.body->revision != kit.revision))
    {
        // (Copied in: the voice's part may be an edited copy that goes away.)
        const auto& body = *knobs.body;
        kit.targetCount = juce::jmin (ModalPianoKit::maxTarget, (int) body.modes.size());
        for (int b = 0; b < kit.targetCount; ++b)
        {
            kit.targetHz[b] = juce::jmax (1.0f, body.modes[(size_t) b].freq);
            kit.targetDb[b] = body.modes[(size_t) b].db;
            kit.targetRing[b] = juce::jmax (1.0e-3f, body.modes[(size_t) b].ring);
        }
        kit.targetFixed = body.fixedPitch;
    }
    kit.part = knobs.body;
    kit.revision = knobs.body != nullptr ? knobs.body->revision : 0;
}

// STRETCH on a partial's ratio: B added (up to 1e-3), or the partials pulled in; the first stays.
inline float ModalPiano::kitRatio (int k, float ratio) const
{
    const auto b = 1.0e-3f * kit.stretch * std::abs (kit.stretch), n = (float) (k + 1);
    const auto m = std::abs (b);
    return b > 0.0f ? ratio * std::sqrt ((1.0f + b * n * n) / (1.0f + b)) : ratio * std::sqrt ((1.0f + m) / (1.0f + m * n * n));
}

// The trigger's body slots: the table's board modes paired with the body's (ModalMorph), their
// log Hz either side, the body's modes' levels at 0.05 s (together the table modes' power then)
// and ring times, and each side's shares for the partials' colour.
inline void ModalPiano::kitAddBody (std::uint32_t& seed)
{
    const auto& table = *tableData;
    const auto times = (int) table.times.size();
    const auto late = table.lateTime;
    const auto w = corners.velocityWeight;
    kit.morphNow = kit.morphTarget; // (a note starts at its MORPH, not gliding from the last one's)
    kit.countA = juce::jmin ((int) modeA->modes.size(), (int) modeB->modes.size(), maxModes);
    kit.countB = eco ? (kit.targetCount + 1) / 2 : kit.targetCount;
    double lnA[ModalPianoKit::maxTable] {};
    float hzA[ModalPianoKit::maxTable] {};
    auto powerA = 0.0;
    float levelA0[ModalPianoKit::maxTable] {};
    for (int j = 0; j < kit.countA; ++j)
    {
        const auto from = modeA->modes[(size_t) j];
        const auto kind = (size_t) j < modeA->modeKind.size() ? modeA->modeKind[(size_t) j] : ModalPianoTable::boardMode;
        hzA[j] = sized ? from * modeRatio (kind, from) : from / bodySize; // (as the replay moves it)
        lnA[j] = std::log ((double) hzA[j]);
        const auto at = [&] (const ModalPianoTable::Entry& e) { return e.modeLevels[(size_t) j * (size_t) times + (size_t) late]; };
        levelA0[j] = at (*modeA) + w * (at (*modeB) - at (*modeA)) + levelOffset;
        powerA += std::pow (10.0, levelA0[j] / 10.0);
    }
    auto powerB = 1.0e-30;
    for (int b = 0; b < kit.countB; ++b)
    {
        kit.lnTarget[b] = std::log ((kit.targetFixed ? (double) kit.targetHz[b] : (double) kit.targetHz[b] * frequency) / (double) bodySize);
        powerB += std::pow (10.0, kit.targetDb[b] / 10.0);
    }
    // The partials' power 0.05 s in (the colour's weights; and a body's level when the table has no board modes).
    auto partialPower = 1.0e-30;
    for (int k = 0; k < count; ++k)
    {
        auto level = levelOffset;
        for (int i = 0; i < 4; ++i)
            level += corners.weights[(size_t) i] * levelOf (*corners.entries[(size_t) i], k, late, times);
        kit.weight[k] = level < -140.0f ? 0.0f : std::pow (10.0f, level / 10.0f);
        partialPower += kit.weight[k];
    }
    // (At least 24 dB under the partials: a grand's board rings faintly against its strings, a body put in its place rings as a body.)
    const auto refDb = juce::jmax (powerA > 1.0e-20 ? 10.0 * std::log10 (powerA) : -300.0, 10.0 * std::log10 (partialPower) - 24.0);
    for (int j = 0; j < kit.countA; ++j)
        kit.shareA[j] = (float) (std::pow (10.0, levelA0[j] / 10.0) / juce::jmax (1.0e-30, powerA));
    for (int b = 0; b < kit.countB; ++b)
        kit.shareB[b] = (float) (std::pow (10.0, kit.targetDb[b] / 10.0) / powerB);

    auto bodySeed = (seed ^ 0x5bd1e995u) | 1u;
    // (A recorded attack hands over to the partials, and the body, over its first tens of ms: the body rings from there.)
    kit.bodyFrom = juce::jmax (table.times[(size_t) late], table.modelledPluck ? 0.0f : 0.08f);
    kit.pairs = ModalMorph::pairNearest<ModalPianoKit::maxTarget> (lnA, kit.countA, kit.lnTarget, kit.countB, kit.slotA, kit.slotB);
    for (int s = 0; s < kit.pairs; ++s)
    {
        const auto a = kit.slotA[s], b = kit.slotB[s];
        kit.lnHzA[s] = a >= 0 ? lnA[a] : 0.0;
        kit.lnHzB[s] = b >= 0 ? kit.lnTarget[b] : 0.0;
        kit.hzA[s] = a >= 0 ? hzA[a] : 0.0f;
        kit.hzB[s] = b >= 0 ? (float) std::exp (kit.lnTarget[b]) : 0.0f;
        kit.startDbB[s] = b >= 0 ? (float) (refDb + kit.targetDb[b] - 10.0 * std::log10 (powerB)) : -300.0f;
        kit.ringB[s] = b >= 0 ? kit.targetRing[b] * bodySize : 1.0f; // (constant Q: a bigger body rings longer)
        const auto k = slots++;
        // (The table's modes draw their phases as the replay does; the body's own from a seed of their own, so the
        // noise after them starts where the replay's does.)
        auto& draw = s < kit.countA ? seed : bodySeed;
        draw = draw * 1664525u + 22695477u;
        const auto phase = (float) (draw >> 8) * (juce::MathConstants<float>::twoPi / 16777216.0f);
        // (A body mode left over at MORPH 0 stays at nothing, not at the silent floor: the replay to the bit.)
        const auto still = a < 0 && kit.morphNow <= 0.0f;
        re[k] = still ? 0.0f : std::cos (phase);
        im[k] = still ? 0.0f : std::sin (phase);
        amp[k] = 0.0f;
    }
}

// ODD/EVEN and the cut over 0.45 of the rate (a stretched partial); with a body, each side's
// response at the partial (kitColour mixes them). A body's response: its modes as Lorentzians
// (Q 8), each its share of the body's power times the mode count, over a floor of 0.3.
inline float ModalPiano::kitShapeDb (int k, float partialHz)
{
    auto db = kit.oddEven != 0.0f ? ((k & 1) == 0 ? 6.0f : -6.0f) * kit.oddEven : 0.0f;
    if (partialHz > 0.45f * (float) sampleRate)
        db -= 300.0f;
    if (kit.bodyOn && k < ModalPianoKit::maxPartials)
    {
        const auto response = [partialHz] (const double* ln, const float* share, int n)
        {
            auto sum = 0.0f;
            for (int j = 0; j < n; ++j)
            {
                const auto f = (float) std::exp (ln[j]), x = 8.0f * (partialHz / f - f / partialHz);
                sum += share[j] / (1.0f + x * x);
            }
            return 10.0f * std::log10 (0.3f + (float) n * sum);
        };
        kit.colourNow[k] = 0.0f; // (shapeDb is new: kitColour adds the colour again)
        kit.colourA[k] = response (kit.lnHzA, kit.shareA, kit.countA); // (A modes are the first slots, in order)
        kit.colourB[k] = response (kit.lnTarget, kit.shareB, kit.countB);
    }
    return db;
}

// The partials' body colour at this MORPH: the new response over the old (held to +-9 dB), less
// its power-weighted mean so the note keeps its loudness. Into shapeDb, as colourNow.
inline void ModalPiano::kitColour()
{
    const auto m = kit.morphNow;
    auto sum = 0.0f, weights = 1.0e-30f;
    for (int k = 0; k < count; ++k)
    {
        const auto c = softLimit (m * (kit.colourB[k] - kit.colourA[k]), 9.0f);
        sum += kit.weight[k] * c;
        weights += kit.weight[k];
    }
    const auto mean = sum / weights;
    for (int k = 0; k < count; ++k)
    {
        const auto c = softLimit (m * (kit.colourB[k] - kit.colourA[k]), 9.0f) - mean;
        shapeDb[k] += c - kit.colourNow[k];
        kit.colourNow[k] = c;
    }
    segment = -1; // (the levels are read again with it)
}

// A body slot's Hz at this MORPH (a pair glides in log Hz; a lone mode stays where it is).
inline void ModalPiano::kitModeHz (int k)
{
    const auto s = k - count;
    const auto a = kit.slotA[s], b = kit.slotB[s];
    const auto m = (double) kit.morphNow;
    const auto paired = a >= 0 && b >= 0 && m > 0.0 && m < 1.0;
    const auto at = paired ? (float) std::exp ((1.0 - m) * kit.lnHzA[s] + m * kit.lnHzB[s]) : a >= 0 && (b < 0 || m <= 0.0) ? kit.hzA[s] : kit.hzB[s];
    hz[k] = juce::jmin (at, 0.45f * (float) sampleRate);
    ringScale[k] = 1.0f;
    modeDb[k] = 0.0f;
}

// MORPH moved: it glides (15 ms) at the block rate; the body slots' rotators and the partials' colour follow.
inline void ModalPiano::kitGlide()
{
    const auto coefficient = 1.0f - std::exp (-(float) blockSize / (ModalPianoKit::morphGlideSeconds * (float) sampleRate));
    kit.morphNow += (kit.morphTarget - kit.morphNow) * coefficient;
    if (std::abs (kit.morphTarget - kit.morphNow) < 1.0e-4f)
        kit.morphNow = kit.morphTarget;
    for (int k = count; k < modeSlots; ++k)
    {
        if (re[k] == 0.0f && im[k] == 0.0f && kit.morphNow > 0.0f)
            re[k] = 1.0f; // (a body mode held still at MORPH 0 starts)
        kitModeHz (k);
        const auto w = juce::MathConstants<double>::twoPi * (double) hz[k] / sampleRate;
        rotCos[k] = (float) std::cos (w);
        rotSin[k] = (float) std::sin (w);
        blockTurn[k] = blockSize * (double) std::atan2 (rotSin[k], rotCos[k]); // (setLevel turns it so this block)
    }
    kitColour();
}

// SIZE and SCALE land: at a note's start, or a step of ModalShapeGlide's mid-note glide
// (1.1 roadmap 3a). With a K3b body on, its slots follow SIZE (kitReshape).
inline void ModalPiano::applyShape (float newSize, float newScale)
{
    if (newSize == bodySize && newScale == stringScale)
        return;
    const auto oldSize = bodySize;
    bodySize = newSize;
    stringScale = newScale;
    shapeDbDirty = true;
    sized = newSize != 1.0f;
    if (sized)
        setBodyLaws();
    else
        giant = 0.0f;
    stretchScale = 1.0f / (newScale * newScale * newScale);
    pitchDirty = true;
    if (kit.bodyOn && newSize != oldSize)
        kitReshape (oldSize); // (K3b's body slots follow a SIZE glide mid-note)
}

// SIZE moved mid-note (ModalShapeGlide, 1.1 roadmap 3a): the body slots' two ends move as
// kitAddBody would have placed them (the table's modes as the replay moves them, the body's by
// 1 / SIZE); their ring times stay as the note started (a level that doesn't jump). updatePitch
// turns the rotators.
inline void ModalPiano::kitReshape (float oldSize)
{
    if (modeA == nullptr)
        return;
    const auto toB = std::log ((double) oldSize / (double) bodySize);
    for (int s = 0; s < kit.pairs; ++s)
    {
        if (const auto a = kit.slotA[s]; a >= 0 && (size_t) a < modeA->modes.size())
        {
            const auto from = modeA->modes[(size_t) a];
            const auto kind = (size_t) a < modeA->modeKind.size() ? modeA->modeKind[(size_t) a] : ModalPianoTable::boardMode;
            kit.hzA[s] = sized ? from * modeRatio (kind, from) : from / bodySize;
            kit.lnHzA[s] = std::log ((double) kit.hzA[s]);
        }
        if (kit.slotB[s] >= 0)
        {
            kit.lnHzB[s] += toB;
            kit.hzB[s] = (float) std::exp (kit.lnHzB[s]);
        }
    }
}

// A table board mode's level (dB) at segment s and u, as nextBlock reads the table's modes.
inline float ModalPiano::kitTableModeDb (int m, int s, float u, float beyond) const
{
    const auto& table = *tableData;
    const auto times = (size_t) table.times.size();
    const auto w = corners.velocityWeight;
    const auto at = [times, m] (const ModalPianoTable::Entry& e, int t) { return e.modeLevels[(size_t) m * times + (size_t) t]; };
    const auto a = at (*modeA, s) + w * (at (*modeB, s) - at (*modeA, s)) + levelOffset;
    const auto b = at (*modeA, s + 1) + w * (at (*modeB, s + 1) - at (*modeA, s + 1)) + levelOffset;
    auto db = a + u * (b - a);
    if (beyond > 0.0f)
        db += juce::jmin (-1.0f, (b - a) / (table.times[(size_t) s + 1] - table.times[(size_t) s])) * beyond;
    return db;
}

// A slot's level (dB, before DAMP and the dampers) when the kit plays it: a partial under TILT
// (the measured curve at its own time), or a body slot (the table's mode and the body's, by MORPH).
inline float ModalPiano::kitLevel (int k, double t, int s, float u)
{
    const auto& table = *tableData;
    const auto times = (int) table.times.size();
    if (k < count)
    {
        const auto tk = t / (double) kit.tiltFactor[juce::jmin (k, ModalPianoKit::maxPartials - 1)];
        auto& seg = kit.tiltSegment[juce::jmin (k, ModalPianoKit::maxPartials - 1)];
        seg = juce::jlimit (0, times - 2, seg);
        while (seg > 0 && tk < table.times[(size_t) seg])
            --seg;
        while (seg < times - 2 && tk >= table.times[(size_t) seg + 1])
            ++seg;
        auto a = 0.0f, b = 0.0f;
        for (int i = 0; i < 4; ++i)
        {
            a += corners.weights[(size_t) i] * levelOf (*corners.entries[(size_t) i], k, seg, times);
            b += corners.weights[(size_t) i] * levelOf (*corners.entries[(size_t) i], k, seg + 1, times);
        }
        const auto t0 = table.times[(size_t) seg], t1 = table.times[(size_t) seg + 1];
        const auto uk = (float) juce::jlimit (0.0, 1.0, (std::log (tk + 0.005) - std::log (t0 + 0.005)) / (std::log (t1 + 0.005) - std::log (t0 + 0.005)));
        auto db = a + uk * (b - a) + levelOffset + shapeDb[k];
        if (const auto beyond = (float) juce::jmax (0.0, tk - table.times.back()); beyond > 0.0f)
            db += juce::jmin (-1.0f, (b - a) / (t1 - t0)) * beyond;
        return db;
    }
    const auto slot = k - count;
    const auto a = kit.slotA[slot], b = kit.slotB[slot];
    const auto m = kit.morphNow, keep = 1.0f - m;
    const auto beyond = (float) juce::jmax (0.0, t - table.times.back());
    const auto tableDb = a >= 0 ? kitTableModeDb (a, s, u, beyond) : 0.0f;
    // (The body's own time: DECAY stretches it, as t is; SCALE, the string's, does not.)
    const auto bodyT = (float) (t * (double) stringScale) - kit.bodyFrom;
    const auto bodyDb = b >= 0 ? kit.startDbB[slot] - 60.0f / kit.ringB[slot] * juce::jmax (0.0f, bodyT) : 0.0f;
    if (a >= 0 && b >= 0)
        return keep * tableDb + m * bodyDb;
    if (a >= 0)
        return keep > 1.0e-6f ? tableDb + 20.0f * std::log10 (keep) : -300.0f;
    return m > 1.0e-6f ? bodyDb + 20.0f * std::log10 (m) : -300.0f;
}

// The table's own partials and board modes at a note, as Modal Engine parts (Hz fixed at that note,
// dB against the loudest partial 0.05 s in, ring from the measured fall after it): the card's
// picture and its SAVE BODY... (the board as a body part file the Modal Engine can play).
namespace ModalPianoKitParts
{
inline ModalPart recorded (const ModalPianoTable& table, int midiNote, bool board)
{
    ModalPart part;
    part.kind = board ? ModalPart::Kind::body : ModalPart::Kind::string;
    part.fixedPitch = true;
    if (! table.valid())
        return part;
    auto n = 0;
    while (n + 1 < (int) table.notes.size() && std::abs (table.notes[(size_t) n + 1] - midiNote) <= std::abs (table.notes[(size_t) n] - midiNote))
        ++n;
    const auto& e = table.at (n, (int) table.velocities.size() / 2);
    const auto times = (int) table.times.size(), late = table.lateTime, last = times - 1;
    const auto span = juce::jmax (0.01f, table.times[(size_t) last] - table.times[(size_t) late]);
    const auto hz = 440.0f * std::exp2 ((float) (e.note - 69) / 12.0f);
    auto loudest = -200.0f;
    for (int k = 0; k < e.partials; ++k)
        loudest = juce::jmax (loudest, e.levels[(size_t) (k * times + late)]);
    const auto count = board ? (int) e.modes.size() : e.partials;
    for (int k = 0; k < count && (int) part.modes.size() < ModalPart::maxModes; ++k)
    {
        const auto& levels = board ? e.modeLevels : e.levels;
        const auto a = levels[(size_t) (k * times + late)], b = levels[(size_t) (k * times + last)];
        if (a < -130.0f)
            continue;
        const auto fall = (a - b) / span;
        ModalMode mode;
        mode.freq = board ? e.modes[(size_t) k] : hz * e.ratios[(size_t) k];
        mode.db = juce::jlimit (-80.0f, 24.0f, a - loudest);
        mode.ring = juce::jlimit (0.01f, 30.0f, fall > 2.0f ? 60.0f / fall : 30.0f);
        part.modes.push_back (mode);
    }
    std::sort (part.modes.begin(), part.modes.end(), [] (const ModalMode& x, const ModalMode& y) { return x.freq < y.freq; });
    const auto steel = &table == &ModalPianoTable::steel();
    const auto upright = &table == &ModalPianoTable::upright();
    part.name = upright ? (board ? "Recorded Upright Board" : "Recorded Upright String")
                : steel ? (board ? "Recorded Steel Box" : "Recorded Steel String")
                      : table.guitarBody ? (board ? "Recorded Guitar Box" : "Recorded Nylon String") : (board ? "Recorded Grand Board" : "Recorded Grand String");
    part.from = "the " + std::string (upright ? "Modal Upright" : steel ? "Modal Steel" : table.guitarBody ? "Modal Guitar" : "Modal Piano") + "'s table at MIDI note " + std::to_string (e.note);
    if (board)
        ModalEngineParts::normaliseBody (part);
    return part;
}
} // namespace ModalPianoKitParts
