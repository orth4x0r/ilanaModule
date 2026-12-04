#include "ProcessorInternal.h"

// K3: the Modal Engine's edits on the processor (ModalParts.h): handed to the
// audio thread by one atomic pointer per oscillator, the old state kept in
// the RetireQueue until the audio thread has moved on.

void IlanaSynthAudioProcessor::setModalState (int osc, std::shared_ptr<const ModalParts::OscState> state)
{
    // (Message thread, or the host's thread restoring a session: applyFullState.)
    if (! juce::isPositiveAndBelow (osc, OscillatorIds::count))
        return;
    if (state != nullptr && state->isDefault())
        state = nullptr;
    auto& held = modalStates[(size_t) osc];
    if (held == state)
        return;
    auto old = std::exchange (held, std::move (state));
    modalAudio[(size_t) osc].store (held.get(), std::memory_order_release);
    retireQueue.retire (std::const_pointer_cast<ModalParts::OscState> (old));
    ++modalVersion;
    ++dataEpoch; // part of the patch's data (undo, the EDITED marker)
}

const ModalPart& IlanaSynthAudioProcessor::modalPartPlaying (int osc, int slot) const
{
    if (const auto state = getModalState (osc); state != nullptr && juce::isPositiveAndBelow (slot, (int) ModalParts::numSlots))
        if (const auto& part = state->parts[(size_t) slot])
            return part->played;
    static const char* const ids[] { "_me_exciter", "_me_string", "_me_body", "_me_body_b", "_me_exciter_b" };
    auto choice = 0;
    if (juce::isPositiveAndBelow (osc, OscillatorIds::count) && juce::isPositiveAndBelow (slot, (int) ModalParts::numSlots))
        if (auto* parameter = apvts.getParameter (juce::String (OscillatorIds::prefixes[(size_t) osc]) + ids[slot]))
            choice = juce::roundToInt (parameter->convertFrom0to1 (parameter->getValue()));
    return ModalParts::builtIn (slot, choice);
}

void IlanaSynthAudioProcessor::setModalPart (int osc, int slot, std::shared_ptr<const ModalParts::Part> part)
{
    if (! juce::isPositiveAndBelow (slot, (int) ModalParts::numSlots))
        return;
    const auto now = getModalState (osc);
    auto next = std::make_shared<ModalParts::OscState> (now != nullptr ? *now : ModalParts::OscState {});
    next->parts[(size_t) slot] = std::move (part);
    setModalState (osc, std::move (next));
}

void IlanaSynthAudioProcessor::setModalAdvanced (int osc, bool advanced)
{
    const auto now = getModalState (osc);
    if ((now != nullptr && now->advanced) == advanced)
        return;
    auto next = std::make_shared<ModalParts::OscState> (now != nullptr ? *now : ModalParts::OscState {});
    next->advanced = advanced;
    setModalState (osc, std::move (next));
}
