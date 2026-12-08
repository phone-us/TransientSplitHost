#pragma once

#include "PluginProcessor.h"

//==============================================================================
// Eine Zeile = ein Plugin-Slot einer Kette
class SlotRow : public juce::Component
{
public:
    SlotRow (TransientSplitProcessor& p, int chainIndex, int slotIndex);

    void refresh();
    void resized() override;

private:
    void nameClicked();

    TransientSplitProcessor& proc;
    int chain, slot;

    juce::TextButton nameButton;
    juce::ToggleButton bypassButton { "Bypass" };
    juce::TextButton removeButton { "X" };
};

//==============================================================================
class TransientSplitEditor : public juce::AudioProcessorEditor,
                             private juce::ChangeListener
{
public:
    explicit TransientSplitEditor (TransientSplitProcessor&);
    ~TransientSplitEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void openScanDialog();

    TransientSplitProcessor& proc;

    juce::Slider atkGain, susGain, sens, atkLen, mix, outGain;
    std::array<juce::Label, 6> knobLabels;
    juce::ToggleButton soloA { "Solo Attack" }, soloS { "Solo Sustain" };
    juce::TextButton scanButton { "Plugins scannen / verwalten..." };
    juce::Label chainLabels[2];

    std::unique_ptr<SlotRow> rows[TransientSplitProcessor::kChains][TransientSplitProcessor::kSlots];

    // Attachments zuletzt deklarieren -> werden zuerst zerstört
    using SliderAtt = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAtt = juce::AudioProcessorValueTreeState::ButtonAttachment;
    std::unique_ptr<SliderAtt> atkGainAtt, susGainAtt, sensAtt, atkLenAtt, mixAtt, outGainAtt;
    std::unique_ptr<ButtonAtt> soloAAtt, soloSAtt;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TransientSplitEditor)
};
