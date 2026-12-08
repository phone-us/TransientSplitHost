#include "PluginEditor.h"
#include <map>

//==============================================================================
SlotRow::SlotRow (TransientSplitProcessor& p, int chainIndex, int slotIndex)
    : proc (p), chain (chainIndex), slot (slotIndex)
{
    addAndMakeVisible (nameButton);
    addAndMakeVisible (bypassButton);
    addAndMakeVisible (removeButton);

    nameButton.onClick   = [this] { nameClicked(); };
    bypassButton.onClick = [this] { proc.setSlotBypassed (chain, slot, bypassButton.getToggleState()); };
    removeButton.onClick = [this] { proc.clearSlot (chain, slot); };

    refresh();
}

void SlotRow::refresh()
{
    const auto name = proc.getSlotName (chain, slot);
    const bool loaded = name.isNotEmpty();

    nameButton.setButtonText (loaded ? name : juce::String ("+ Effekt-Plugin wählen..."));
    nameButton.setTooltip (loaded ? "Klicken: Plugin-Fenster öffnen" : "Klicken: Plugin aus Liste wählen");
    bypassButton.setEnabled (loaded);
    removeButton.setEnabled (loaded);
    bypassButton.setToggleState (loaded && proc.isSlotBypassed (chain, slot), juce::dontSendNotification);
}

void SlotRow::resized()
{
    auto r = getLocalBounds().reduced (0, 3);
    removeButton.setBounds (r.removeFromRight (30));
    r.removeFromRight (4);
    bypassButton.setBounds (r.removeFromRight (80));
    r.removeFromRight (4);
    nameButton.setBounds (r);
}

void SlotRow::nameClicked()
{
    if (proc.getSlotName (chain, slot).isNotEmpty())
    {
        proc.openPluginWindow (chain, slot);
        return;
    }

    // Nur Effekte anbieten (keine Instrumente)
    std::vector<juce::PluginDescription> effects;
    for (auto& d : proc.knownPlugins.getTypes())
        if (! d.isInstrument)
            effects.push_back (d);

    if (effects.empty())
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Keine Plugins gefunden",
            "Bitte zuerst über \"Plugins scannen / verwalten...\" nach VST3-Plugins suchen.");
        return;
    }

    std::sort (effects.begin(), effects.end(), [] (const juce::PluginDescription& a, const juce::PluginDescription& b)
    {
        const int m = a.manufacturerName.compareIgnoreCase (b.manufacturerName);
        return m != 0 ? m < 0 : a.name.compareIgnoreCase (b.name) < 0;
    });

    std::map<juce::String, juce::PopupMenu> makers;
    for (size_t i = 0; i < effects.size(); ++i)
    {
        const auto maker = effects[i].manufacturerName.isEmpty() ? juce::String ("Sonstige")
                                                                 : effects[i].manufacturerName;
        makers[maker].addItem ((int) i + 1, effects[i].name);
    }

    juce::PopupMenu menu;
    for (auto& entry : makers)
        menu.addSubMenu (entry.first, entry.second);

    juce::Component::SafePointer<SlotRow> safe (this);
    const int c = chain, s = slot;

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&nameButton),
        [safe, effects, c, s] (int result)
        {
            if (safe == nullptr || result <= 0 || result > (int) effects.size())
                return;

            safe->proc.loadPlugin (c, s, effects[(size_t) result - 1], {}, false,
                [] (const juce::String& error)
                {
                    if (error.isNotEmpty())
                        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                                                                "Plugin laden", error);
                });
        });
}

//==============================================================================
TransientSplitEditor::TransientSplitEditor (TransientSplitProcessor& p)
    : juce::AudioProcessorEditor (&p), proc (p)
{
    auto setupKnob = [this] (juce::Slider& s, int labelIndex, const juce::String& text, const juce::String& suffix)
    {
        s.setSliderStyle (juce::Slider::RotaryVerticalDrag);
        s.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 80, 18);
        s.setTextValueSuffix (suffix);
        addAndMakeVisible (s);

        auto& l = knobLabels[(size_t) labelIndex];
        l.setText (text, juce::dontSendNotification);
        l.setJustificationType (juce::Justification::centred);
        addAndMakeVisible (l);
    };

    setupKnob (atkGain, 0, "Attack",        " dB");
    setupKnob (susGain, 1, "Sustain",       " dB");
    setupKnob (sens,    2, "Sensitivity",   " %");
    setupKnob (atkLen,  3, "Attack Length", " ms");
    setupKnob (mix,     4, "Mix",           " %");
    setupKnob (outGain, 5, "Output",        " dB");

    addAndMakeVisible (soloA);
    addAndMakeVisible (soloS);
    addAndMakeVisible (scanButton);
    scanButton.onClick = [this] { openScanDialog(); };

    chainLabels[0].setText ("ATTACK-Kette", juce::dontSendNotification);
    chainLabels[1].setText ("SUSTAIN-Kette", juce::dontSendNotification);
    for (auto& l : chainLabels)
    {
        l.setFont (juce::FontOptions (15.0f, juce::Font::bold));
        addAndMakeVisible (l);
    }

    for (int c = 0; c < TransientSplitProcessor::kChains; ++c)
        for (int s = 0; s < TransientSplitProcessor::kSlots; ++s)
        {
            rows[c][s] = std::make_unique<SlotRow> (proc, c, s);
            addAndMakeVisible (*rows[c][s]);
        }

    atkGainAtt = std::make_unique<SliderAtt> (proc.apvts, "atkGain", atkGain);
    susGainAtt = std::make_unique<SliderAtt> (proc.apvts, "susGain", susGain);
    sensAtt    = std::make_unique<SliderAtt> (proc.apvts, "sens",    sens);
    atkLenAtt  = std::make_unique<SliderAtt> (proc.apvts, "atkLen",  atkLen);
    mixAtt     = std::make_unique<SliderAtt> (proc.apvts, "mix",     mix);
    outGainAtt = std::make_unique<SliderAtt> (proc.apvts, "outGain", outGain);
    soloAAtt   = std::make_unique<ButtonAtt> (proc.apvts, "soloA",   soloA);
    soloSAtt   = std::make_unique<ButtonAtt> (proc.apvts, "soloS",   soloS);

    proc.slotsChanged.addChangeListener (this);
    setSize (760, 470);
}

TransientSplitEditor::~TransientSplitEditor()
{
    proc.slotsChanged.removeChangeListener (this);
}

void TransientSplitEditor::changeListenerCallback (juce::ChangeBroadcaster*)
{
    for (auto& chain : rows)
        for (auto& row : chain)
            if (row != nullptr)
                row->refresh();
}

void TransientSplitEditor::paint (juce::Graphics& g)
{
    g.fillAll (getLookAndFeel().findColour (juce::ResizableWindow::backgroundColourId));
}

void TransientSplitEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto top = area.removeFromTop (150);
    juce::Slider* knobs[] = { &atkGain, &susGain, &sens, &atkLen, &mix, &outGain };
    const int colW = top.getWidth() / 6;

    for (int i = 0; i < 6; ++i)
    {
        auto col = top.removeFromLeft (colW);
        knobLabels[(size_t) i].setBounds (col.removeFromTop (18));
        knobs[i]->setBounds (col);
    }

    auto soloRow = area.removeFromTop (26);
    soloA.setBounds (soloRow.removeFromLeft (colW + 20).reduced (10, 0));
    soloS.setBounds (soloRow.removeFromLeft (colW + 20).reduced (10, 0));

    area.removeFromTop (8);
    auto bottom = area.removeFromBottom (30);
    scanButton.setBounds (bottom.removeFromLeft (260));

    auto left = area.removeFromLeft (area.getWidth() / 2 - 6);
    area.removeFromLeft (12);
    auto right = area;

    juce::Rectangle<int>* cols[] = { &left, &right };
    for (int c = 0; c < TransientSplitProcessor::kChains; ++c)
    {
        chainLabels[c].setBounds (cols[c]->removeFromTop (24));
        for (int s = 0; s < TransientSplitProcessor::kSlots; ++s)
            rows[c][s]->setBounds (cols[c]->removeFromTop (38));
    }
}

void TransientSplitEditor::openScanDialog()
{
    auto* comp = new juce::PluginListComponent (proc.formatManager, proc.knownPlugins,
                                                proc.deadMansPedalFile, nullptr, false);
    comp->setSize (720, 460);

    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned (comp);
    o.dialogTitle = "Plugins scannen / verwalten";
    o.componentToCentreAround = this;
    o.dialogBackgroundColour = getLookAndFeel().findColour (juce::ResizableWindow::backgroundColourId);
    o.escapeKeyTriggersCloseButton = true;
    o.useNativeTitleBar = true;
    o.resizable = true;
    o.launchAsync();
}
