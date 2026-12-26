#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

// The soft shadow under what floats over the page (menus, pop-ups, windows): with no outlines it is what sets them
// apart. It stands behind its window in the same parent, follows it, and goes when the window goes.
class FloatShadow : public juce::Component,
                    private juce::ComponentListener
{
public:
    static constexpr int reach = 14;

    static void paintUnder (juce::Graphics& g, juce::Rectangle<float> card, float radius)
    {
        for (int i = 7; i >= 1; --i)
        {
            const auto grow = (float) i;
            g.setColour (juce::Colours::black.withAlpha (0.055f));
            g.fillRoundedRectangle (card.translated (0.0f, 3.0f).expanded (grow * 1.6f, grow * 1.25f), radius + grow * 1.5f);
        }
    }

    // Behind a window that is already in its parent. (It deletes itself with the window.)
    static void attach (juce::Component& window, float cornerRadius)
    {
        if (window.getParentComponent() != nullptr)
            new FloatShadow (window, cornerRadius);
    }

    ~FloatShadow() override
    {
        if (target != nullptr)
            target->removeComponentListener (this);
    }

    void paint (juce::Graphics& g) override { paintUnder (g, getLocalBounds().toFloat().reduced ((float) reach), radius); }

private:
    FloatShadow (juce::Component& window, float cornerRadius) : target (&window), radius (cornerRadius)
    {
        setInterceptsMouseClicks (false, false);
        setAccessible (false);
        setBufferedToImage (true);
        window.addComponentListener (this);
        follow();
    }

    void follow()
    {
        auto* parent = target != nullptr ? target->getParentComponent() : nullptr;
        if (parent == nullptr)
        {
            setVisible (false);
            return;
        }
        if (getParentComponent() != parent)
            parent->addChildComponent (this);
        setBounds (target->getBounds().expanded (reach));
        setAlpha (target->getAlpha());
        setVisible (target->isVisible());
        toBehind (target);
    }

    void componentMovedOrResized (juce::Component&, bool, bool) override { follow(); }
    void componentVisibilityChanged (juce::Component&) override { follow(); }
    void componentBroughtToFront (juce::Component&) override { follow(); }
    void componentParentHierarchyChanged (juce::Component&) override { follow(); }
    void componentBeingDeleted (juce::Component& window) override
    {
        window.removeComponentListener (this);
        target = nullptr;
        delete this;
    }

    juce::Component* target;
    float radius;
};
