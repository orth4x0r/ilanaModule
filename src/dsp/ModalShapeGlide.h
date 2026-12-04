#pragma once

#include <algorithm>
#include <cmath>

// The modal exciters' SIZE and SCALE, glided (1.1 roadmap 3a, mid-note
// sweeps). The voice sets them once a host block, so a route that sweeps
// SIZE under a held note moved the whole body (its modes, losses and level)
// in one step every block: a zipper, loudest on Modal Bowed. Now a new value
// is a target the engine moves to over `blocks` of its own blocks (32
// samples each), about the time to the next host block (512 samples at
// 48 kHz), in equal steps of log size no bigger than maxOctaves: a slow
// sweep takes one or two (each step re-reads the fitted tables, so steps
// cost CPU), a fast one up to one a block. A note starts on the value as it
// is (start), and a value that stays put never moves, so a patch that
// doesn't modulate SIZE plays bit for bit as before.
struct ModalShapeGlide
{
    static constexpr double maxOctaves = 0.01;

    float size = 1.0f, scale = 1.0f;          // where the engine is
    float sizeTarget = 1.0f, scaleTarget = 1.0f;
    float sizeFrom = 1.0f, scaleFrom = 1.0f;
    int left = 0, blocks = 16, steps = 1, stepsTaken = 0;

    void prepare (double sampleRate, int engineBlock)
    {
        blocks = std::max (1, (int) std::lround (0.0107 * sampleRate / engineBlock));
    }

    // A new value: glides from where the engine is. False if nothing moves.
    bool set (float newSize, float newScale)
    {
        if (newSize == sizeTarget && newScale == scaleTarget)
            return false;
        sizeTarget = newSize;
        scaleTarget = newScale;
        sizeFrom = size;
        scaleFrom = scale;
        const auto octaves = std::abs (std::log2 ((double) newSize / (double) size))
                             + std::abs (std::log2 ((double) newScale / (double) scale));
        steps = std::clamp ((int) std::ceil (octaves / maxOctaves), 1, blocks);
        stepsTaken = 0;
        left = blocks;
        return true;
    }

    // Lands on the target now (a note's start, or a silent engine).
    void start()
    {
        size = sizeTarget;
        scale = scaleTarget;
        left = 0;
    }

    // One engine block on: true when size or scale moved.
    bool advance()
    {
        if (left <= 0)
            return false;
        --left;
        // The steps spread evenly over the blocks; the last one lands exactly.
        const auto due = (blocks - left) * steps / blocks;
        if (due == stepsTaken)
            return false;
        stepsTaken = due;
        if (due >= steps)
        {
            size = sizeTarget;
            scale = scaleTarget;
            left = 0;
            return true;
        }
        const auto t = (double) due / (double) steps;
        size = (float) ((double) sizeFrom * std::pow ((double) sizeTarget / (double) sizeFrom, t));
        scale = (float) ((double) scaleFrom * std::pow ((double) scaleTarget / (double) scaleFrom, t));
        return true;
    }
};
