// The proof plugin's window: the patch code, COMPILE, two FM knobs, the two
// MIDI-out switches and a readout of what the three step 0 checks need.
// Plain on purpose; ilanaModule's real canvas starts at step 1.
#pragma once

#include "ProofProcessor.h"

#include <juce_audio_processors/juce_audio_processors.h>

class ProofEditor : public juce::AudioProcessorEditor, private juce::Timer, private juce::KeyListener
{
public:
    explicit ProofEditor (ProofProcessor& p)
        : juce::AudioProcessorEditor (p), proc (p),
          ratioAttach (p.params, "ratio", ratio), indexAttach (p.params, "index", index),
          echoAttach (p.params, "echo", echo), genAttach (p.params, "gen", gen)
    {
        const auto mono = juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 17.0f, juce::Font::plain);
        code.setMultiLine (true, false);
        code.setReturnKeyStartsNewLine (true);
        code.setTabKeyUsedAsCharacter (true);
        code.setFont (juce::Font (mono));
        code.setText (p.getPatchCode(), false);
        code.addKeyListener (this); // listeners see keys before the editor types them
        code.setColour (juce::TextEditor::backgroundColourId, juce::Colour (0xff15161a));
        code.setColour (juce::TextEditor::textColourId, juce::Colour (0xffe6e6ea));
        addAndMakeVisible (code);

        compileButton.setButtonText ("COMPILE  (Ctrl+Enter)");
        compileButton.onClick = [this] { proc.compile (code.getText()); };
        addAndMakeVisible (compileButton);

        for (auto* s : { &ratio, &index })
        {
            s->setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
            s->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 70, 22);
            addAndMakeVisible (*s);
        }
        ratioLabel.setText ("RATIO", juce::dontSendNotification);
        indexLabel.setText ("INDEX", juce::dontSendNotification);
        for (auto* l : { &ratioLabel, &indexLabel })
        {
            l->setJustificationType (juce::Justification::centred);
            l->setFont (juce::FontOptions (16.0f, juce::Font::bold));
            addAndMakeVisible (*l);
        }
        echo.setButtonText ("MIDI OUT: echo notes +12 (ch 2)");
        gen.setButtonText ("MIDI OUT: generator, 8ths (ch 3)");
        addAndMakeVisible (echo);
        addAndMakeVisible (gen);

        readout.setMultiLine (true, false);
        readout.setReadOnly (true);
        readout.setFont (juce::Font (mono.withHeight (16.0f)));
        readout.setColour (juce::TextEditor::backgroundColourId, juce::Colour (0xff101114));
        addAndMakeVisible (readout);

        setResizable (true, true);
        setResizeLimits (760, 520, 2400, 1600);
        setSize (980, 640);
        startTimerHz (10);
    }

    ~ProofEditor() override { code.removeKeyListener (this); }

    bool keyPressed (const juce::KeyPress& k, juce::Component*) override { return keyPressed (k); }

    bool keyPressed (const juce::KeyPress& k) override
    {
        if (k == juce::KeyPress (juce::KeyPress::returnKey, juce::ModifierKeys::commandModifier, 0))
        {
            proc.compile (code.getText());
            return true;
        }
        return false;
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (0xff1d1f24));
        g.setColour (juce::Colour (0xffe6e6ea));
        g.setFont (juce::FontOptions (22.0f, juce::Font::bold));
        g.drawText ("ilanaModule  step 0 proof", getLocalBounds().removeFromTop (44).reduced (14, 0),
                    juce::Justification::centredLeft);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (12);
        r.removeFromTop (34);
        auto side = r.removeFromRight (330);
        r.removeFromRight (12);
        compileButton.setBounds (r.removeFromBottom (40));
        r.removeFromBottom (8);
        code.setBounds (r);

        auto knobs = side.removeFromTop (130);
        auto k1 = knobs.removeFromLeft (knobs.getWidth() / 2);
        ratioLabel.setBounds (k1.removeFromTop (22));
        ratio.setBounds (k1);
        indexLabel.setBounds (knobs.removeFromTop (22));
        index.setBounds (knobs);
        side.removeFromTop (8);
        echo.setBounds (side.removeFromTop (28));
        gen.setBounds (side.removeFromTop (28));
        side.removeFromTop (8);
        readout.setBounds (side);
    }

private:
    void timerCallback() override
    {
        const auto s = proc.getStatus();
        juce::String t;
        t << "PLAYING ON\n  " << describe (s) << "\n\n";
        t << "COMPILE TIMES (last patch)\n";
        t << "  interpreter " << juce::String (s.interpMs, 1) << " ms\n";
        t << "  LLVM JIT    " << (s.llvmMs > 0 ? juce::String (s.llvmMs, 1) + " ms" : juce::String ("...")) << "\n";
        t << "  compiles so far " << s.compiles << "\n\n";
        t << "SAME SOUND (interp vs LLVM)\n  "
          << (s.identityDone ? juce::String (s.identityDb, 1) + " dB " + (s.identityDb < -120.0 ? "PASS" : "FAIL")
                             : juce::String ("checking..."))
          << "\n\n";
        t << "AUDIO CPU  " << juce::String (proc.getCpuPercent(), 1) << " %\n";
        t << "MIDI OUT   " << proc.getMidiOutCount() << " notes sent\n";
        t << "OUT 2      " << (proc.isOut2Active() ? "active (modulator only)" : "off in the host") << "\n";
        if (s.error.isNotEmpty()) t << "\nERROR\n" << s.error << "\n";
        if (t != last) { readout.setText (t, false); last = t; }
    }

    static juce::String describe (const ProofProcessor::Status& s)
    {
        if (s.compiles == 0) return "nothing yet";
        return s.llvmMs > 0 ? "LLVM JIT (native)" : "interpreter (LLVM compiling)";
    }

    ProofProcessor& proc;
    juce::TextEditor code, readout;
    juce::TextButton compileButton;
    juce::Slider ratio, index;
    juce::Label ratioLabel, indexLabel;
    juce::ToggleButton echo, gen;
    juce::AudioProcessorValueTreeState::SliderAttachment ratioAttach, indexAttach;
    juce::AudioProcessorValueTreeState::ButtonAttachment echoAttach, genAttach;
    juce::String last;
};
