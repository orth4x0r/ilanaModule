// ilanaModule: the voices the DX7 box plays (ModuleState::data):
//   ""            the factory bank ROM1A (its E.PIANO 1 is the box's default)
//   "factory:N"   the DX7's own ROM banks 1A..4B (N 0-7)
//   "dx7:<hex>"   one voice, its 156 bytes as hex (an imported ilanaSynth
//                 DX7 patch, edits and all)
//   a path        a .syx file (a 32-voice bank or a single voice)
// Loaded once on the message thread, shared by every box, kept while the
// plugin runs (like SampleCache.h).
#pragma once

#include "dsp/Dx7Engine.h"

#include <memory>
#include <string>
#include <vector>

namespace ilm
{
struct Dx7Bank
{
    std::vector<Dx7::Voice> voices;
    std::vector<std::string> names;
};

std::shared_ptr<const Dx7Bank> loadDx7Bank (const std::string& data, std::string* error = nullptr);
// What the box's file button shows: the bank, or the one voice's name.
std::string dx7BankName (const std::string& data);
int numDx7FactoryBanks();
std::string dx7FactoryBankName (int index);
// One voice as box data ("dx7:" + its 156 bytes in hex).
std::string dx7VoiceData (const Dx7::Voice& voice);
} // namespace ilm
