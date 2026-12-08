#include "PluginProcessor.h"
#include "PluginEditor.h"

//==============================================================================
// Fenster für die Editoren der gehosteten Plugins
class PluginWindow : public juce::DocumentWindow
{
public:
    PluginWindow (juce::AudioProcessorEditor* editor, const juce::String& title,
                  std::function<void()> onCloseRequest)
        : juce::DocumentWindow (title, juce::Colours::darkgrey, juce::DocumentWindow::closeButton),
          onClose (std::move (onCloseRequest))
    {
        setUsingNativeTitleBar (true);
        setContentOwned (editor, true);
        setResizable (editor->isResizable(), false);
        centreWithSize (getWidth(), getHeight());
        setVisible (true);
    }

    void closeButtonPressed() override { if (onClose) onClose(); }

private:
    std::function<void()> onClose;
};

//==============================================================================
namespace
{
    // Stellt ein gehostetes Plugin auf Stereo rein / Stereo raus (Sidechain etc. aus)
    bool configureStereo (juce::AudioPluginInstance& p)
    {
        if (p.getBusCount (true) < 1 || p.getBusCount (false) < 1)
            return false;   // z. B. Instrumente ohne Audio-Eingang

        auto layout = p.getBusesLayout();

        for (int i = 0; i < p.getBusCount (true); ++i)
            layout.inputBuses.set (i, i == 0 ? juce::AudioChannelSet::stereo()
                                             : juce::AudioChannelSet::disabled());
        for (int i = 0; i < p.getBusCount (false); ++i)
            layout.outputBuses.set (i, i == 0 ? juce::AudioChannelSet::stereo()
                                              : juce::AudioChannelSet::disabled());

        if (p.setBusesLayout (layout))
            return true;

        return p.getChannelCountOfBus (true, 0) == 2 && p.getChannelCountOfBus (false, 0) == 2;
    }
}

//==============================================================================
TransientSplitProcessor::TransientSplitProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMS", createLayout())
{
    formatManager.addDefaultFormats();   // VST3 (per JUCE_PLUGINHOST_VST3=1)

    auto dir = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                   .getChildFile ("TransientSplitHost");
    dir.createDirectory();
    pluginListFile    = dir.getChildFile ("pluginlist.xml");
    deadMansPedalFile = dir.getChildFile ("scan-deadmans-pedal.txt");

    if (auto xml = juce::XmlDocument::parse (pluginListFile))
        knownPlugins.recreateFromXml (*xml);
    knownPlugins.addChangeListener (this);

    pAtkGain = apvts.getRawParameterValue ("atkGain");
    pSusGain = apvts.getRawParameterValue ("susGain");
    pSens    = apvts.getRawParameterValue ("sens");
    pAtkLen  = apvts.getRawParameterValue ("atkLen");
    pMix     = apvts.getRawParameterValue ("mix");
    pOutGain = apvts.getRawParameterValue ("outGain");
    pSoloA   = apvts.getRawParameterValue ("soloA");
    pSoloS   = apvts.getRawParameterValue ("soloS");

    allocateBuffers();
}

TransientSplitProcessor::~TransientSplitProcessor()
{
    knownPlugins.removeChangeListener (this);
    // windows[][] wird vor slots[][] zerstört (umgekehrte Deklarationsreihenfolge)
}

juce::AudioProcessorValueTreeState::ParameterLayout TransientSplitProcessor::createLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout l;

    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "atkGain", 1 }, "Attack",
                                                  NormalisableRange<float> (-24.0f, 24.0f, 0.1f), 0.0f));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "susGain", 1 }, "Sustain",
                                                  NormalisableRange<float> (-24.0f, 24.0f, 0.1f), 0.0f));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "sens", 1 }, "Sensitivity",
                                                  NormalisableRange<float> (0.0f, 100.0f, 0.1f), 50.0f));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "atkLen", 1 }, "Attack Length",
                                                  NormalisableRange<float> (1.0f, 200.0f, 0.1f, 0.4f), 30.0f));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "mix", 1 }, "Mix",
                                                  NormalisableRange<float> (0.0f, 100.0f, 0.1f), 100.0f));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "outGain", 1 }, "Output",
                                                  NormalisableRange<float> (-24.0f, 12.0f, 0.1f), 0.0f));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "soloA", 1 }, "Solo Attack", false));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "soloS", 1 }, "Solo Sustain", false));
    return l;
}

void TransientSplitProcessor::changeListenerCallback (juce::ChangeBroadcaster*)
{
    // Plugin-Liste hat sich geändert (Scan) -> auf Platte sichern
    if (auto xml = knownPlugins.createXml())
        xml->writeTo (pluginListFile);
}

bool TransientSplitProcessor::isBusesLayoutSupported (const BusesLayout& l) const
{
    return l.getMainInputChannelSet()  == juce::AudioChannelSet::stereo()
        && l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

juce::AudioProcessorEditor* TransientSplitProcessor::createEditor()
{
    return new TransientSplitEditor (*this);
}

//==============================================================================
void TransientSplitProcessor::allocateBuffers()
{
    atkBuf.setSize (2, maxBlock);
    susBuf.setSize (2, maxBlock);
    dryBuf.setSize (2, maxBlock);
    scratch.setSize (8, maxBlock);   // Platz für Plugins mit Zusatz-Bussen
}

void TransientSplitProcessor::prepareToPlay (double sr, int bs)
{
    currentSampleRate = sr;
    currentBlockSize  = juce::jmax (1, bs);
    maxBlock          = currentBlockSize;
    allocateBuffers();

    juce::dsp::ProcessSpec spec { sr, (juce::uint32) maxBlock, 2 };
    for (auto* d : { &atkDelay, &susDelay, &dryDelay })
    {
        d->prepare (spec);
        d->reset();
    }

    for (auto* sm : { &atkGainSm, &susGainSm, &mixSm, &outGainSm })
        sm->reset (sr, 0.02);

    atkGainSm.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (pAtkGain->load()));
    susGainSm.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (pSusGain->load()));
    mixSm.setCurrentAndTargetValue (pMix->load() * 0.01f);
    outGainSm.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (pOutGain->load()));

    fastEnv = slowEnv = weight = 0.0f;

    {
        const juce::ScopedLock sl (pluginLock);
        for (auto& chain : slots)
            for (auto& slot : chain)
                if (slot.plugin != nullptr)
                {
                    slot.plugin->setRateAndBufferSizeDetails (sr, currentBlockSize);
                    slot.plugin->prepareToPlay (sr, currentBlockSize);
                }
    }

    updateLatency();
    prepared = true;
}

void TransientSplitProcessor::updateLatency()
{
    int lat[kChains] = { 0, 0 };

    for (int c = 0; c < kChains; ++c)
        for (auto& slot : slots[c])
            if (slot.plugin != nullptr && ! slot.bypassed.load())
                lat[c] += slot.plugin->getLatencySamples();

    const int total = juce::jlimit (0, kMaxDelay - 1, juce::jmax (lat[0], lat[1]));
    atkDelaySamples = juce::jlimit (0, kMaxDelay - 1, total - lat[0]);
    susDelaySamples = juce::jlimit (0, kMaxDelay - 1, total - lat[1]);
    dryDelaySamples = total;
    setLatencySamples (total);
}

//==============================================================================
void TransientSplitProcessor::applyDelay (Delay& dl, juce::AudioBuffer<float>& b, int delaySamples)
{
    dl.setDelay ((float) delaySamples);
    const int n = b.getNumSamples();

    for (int ch = 0; ch < 2; ++ch)
    {
        auto* d = b.getWritePointer (ch);
        for (int i = 0; i < n; ++i)
        {
            dl.pushSample (ch, d[i]);
            d[i] = dl.popSample (ch);
        }
    }
}

void TransientSplitProcessor::processChain (int chain, juce::AudioBuffer<float>& b)
{
    const int n = b.getNumSamples();

    for (auto& slot : slots[chain])
    {
        auto* p = slot.plugin.get();
        if (p == nullptr || slot.bypassed.load())
            continue;

        scratch.clear (0, n);
        scratch.copyFrom (0, 0, b, 0, 0, n);
        scratch.copyFrom (1, 0, b, 1, 0, n);

        const int ch = juce::jlimit (2, scratch.getNumChannels(),
                                     juce::jmax (p->getTotalNumInputChannels(), p->getTotalNumOutputChannels()));
        juce::AudioBuffer<float> view (scratch.getArrayOfWritePointers(), ch, n);

        hostMidi.clear();
        p->processBlock (view, hostMidi);

        b.copyFrom (0, 0, scratch, 0, 0, n);
        b.copyFrom (1, 0, scratch, 1, 0, n);
    }
}

void TransientSplitProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    midi.clear();

    if (! prepared.load() || buffer.getNumChannels() < 2)
        return;

    const int total = buffer.getNumSamples();
    for (int start = 0; start < total; start += maxBlock)
    {
        const int len = juce::jmin (maxBlock, total - start);
        juce::AudioBuffer<float> chunk (buffer.getArrayOfWritePointers(), buffer.getNumChannels(), start, len);
        processChunk (chunk);
    }
}

void TransientSplitProcessor::processChunk (juce::AudioBuffer<float>& buffer)
{
    const int n = buffer.getNumSamples();
    const double sr = currentSampleRate;

    // ---- Parameter ----
    const float sens  = pSens->load() * 0.01f;
    const float atkMs = pAtkLen->load();
    const float thrDb = 12.0f - 10.5f * sens;      // 12 dB (unempfindlich) ... 1.5 dB (empfindlich)
    const bool soloA  = pSoloA->load() > 0.5f;
    const bool soloS  = pSoloS->load() > 0.5f;
    const bool useA   = ! soloS || soloA;
    const bool useS   = ! soloA || soloS;

    auto coef = [sr] (double ms) { return (float) std::exp (-1.0 / (0.001 * ms * sr)); };
    const float slowA = coef (atkMs);
    const float fastA = coef (juce::jmax (0.05f, atkMs * 0.125f));
    const float relC  = coef (juce::jmax (50.0f, atkMs * 3.0f));
    const float wAtt  = coef (0.1);
    const float wRel  = coef (3.0);

    atkGainSm.setTargetValue (juce::Decibels::decibelsToGain (pAtkGain->load()));
    susGainSm.setTargetValue (juce::Decibels::decibelsToGain (pSusGain->load()));
    mixSm.setTargetValue (pMix->load() * 0.01f);
    outGainSm.setTargetValue (juce::Decibels::decibelsToGain (pOutGain->load()));

    // ---- 1) Transientenerkennung und komplementäre Aufteilung ----
    const float* inL = buffer.getReadPointer (0);
    const float* inR = buffer.getReadPointer (1);
    float* aL = atkBuf.getWritePointer (0);  float* aR = atkBuf.getWritePointer (1);
    float* sL = susBuf.getWritePointer (0);  float* sR = susBuf.getWritePointer (1);
    float* dL = dryBuf.getWritePointer (0);  float* dR = dryBuf.getWritePointer (1);

    for (int i = 0; i < n; ++i)
    {
        const float l = inL[i], r = inR[i];
        const float x = juce::jmax (std::abs (l), std::abs (r));

        fastEnv = x > fastEnv ? fastA * fastEnv + (1.0f - fastA) * x
                              : relC  * fastEnv + (1.0f - relC)  * x;
        slowEnv = x > slowEnv ? slowA * slowEnv + (1.0f - slowA) * x
                              : relC  * slowEnv + (1.0f - relC)  * x;

        const float diffDb = 20.0f * std::log10 ((fastEnv + 1.0e-6f) / (slowEnv + 1.0e-6f));
        const float target = juce::jlimit (0.0f, 1.0f, diffDb / thrDb);
        weight = target > weight ? wAtt * weight + (1.0f - wAtt) * target
                                 : wRel * weight + (1.0f - wRel) * target;

        aL[i] = l * weight;          aR[i] = r * weight;
        sL[i] = l * (1.0f - weight); sR[i] = r * (1.0f - weight);
        dL[i] = l;                   dR[i] = r;
    }

    juce::AudioBuffer<float> atkView (atkBuf.getArrayOfWritePointers(), 2, n);
    juce::AudioBuffer<float> susView (susBuf.getArrayOfWritePointers(), 2, n);
    juce::AudioBuffer<float> dryView (dryBuf.getArrayOfWritePointers(), 2, n);

    // ---- 2) Effektketten (gehostete VST3-Plugins) ----
    {
        const juce::ScopedTryLock sl (pluginLock);   // schlägt nur beim Laden/Entfernen fehl
        if (sl.isLocked())
        {
            processChain (0, atkView);
            processChain (1, susView);
        }
    }

    // ---- 3) Latenzausgleich ----
    applyDelay (atkDelay, atkView, atkDelaySamples.load());
    applyDelay (susDelay, susView, susDelaySamples.load());
    applyDelay (dryDelay, dryView, dryDelaySamples.load());

    // ---- 4) Mischen ----
    const float* a0 = atkBuf.getReadPointer (0);  const float* a1 = atkBuf.getReadPointer (1);
    const float* s0 = susBuf.getReadPointer (0);  const float* s1 = susBuf.getReadPointer (1);
    const float* d0 = dryBuf.getReadPointer (0);  const float* d1 = dryBuf.getReadPointer (1);
    float* oL = buffer.getWritePointer (0);
    float* oR = buffer.getWritePointer (1);

    for (int i = 0; i < n; ++i)
    {
        const float gA = atkGainSm.getNextValue();
        const float gS = susGainSm.getNextValue();
        const float m  = mixSm.getNextValue();
        const float o  = outGainSm.getNextValue();

        const float wetL = (useA ? a0[i] * gA : 0.0f) + (useS ? s0[i] * gS : 0.0f);
        const float wetR = (useA ? a1[i] * gA : 0.0f) + (useS ? s1[i] * gS : 0.0f);

        oL[i] = (d0[i] * (1.0f - m) + wetL * m) * o;
        oR[i] = (d1[i] * (1.0f - m) + wetR * m) * o;
    }
}

//==============================================================================
// Plugin-Verwaltung
void TransientSplitProcessor::loadPlugin (int c, int s, const juce::PluginDescription& desc,
                                          const juce::String& stateB64, bool bypassed,
                                          std::function<void (const juce::String&)> onDone)
{
    if (c < 0 || c >= kChains || s < 0 || s >= kSlots)
        return;

    juce::WeakReference<TransientSplitProcessor> weak (this);

    formatManager.createPluginInstanceAsync (desc, currentSampleRate, currentBlockSize,
        [weak, c, s, desc, stateB64, bypassed, onDone] (std::unique_ptr<juce::AudioPluginInstance> inst,
                                                         const juce::String& error)
        {
            auto* self = weak.get();
            if (self == nullptr)
                return;

            if (inst == nullptr)
            {
                if (onDone) onDone (error.isEmpty() ? juce::String ("Plugin konnte nicht geladen werden.") : error);
                return;
            }

            if (! configureStereo (*inst))
            {
                if (onDone) onDone ("Dieses Plugin unterstützt kein Stereo-Effekt-Layout (Instrument oder Mono?).");
                return;
            }

            if (stateB64.isNotEmpty())
            {
                juce::MemoryBlock m;
                if (m.fromBase64Encoding (stateB64))
                    inst->setStateInformation (m.getData(), (int) m.getSize());
            }

            inst->setRateAndBufferSizeDetails (self->currentSampleRate, self->currentBlockSize);
            inst->prepareToPlay (self->currentSampleRate, self->currentBlockSize);

            self->windows[c][s].reset();   // altes Editorfenster vor dem alten Plugin schließen

            std::unique_ptr<juce::AudioPluginInstance> old;
            {
                const juce::ScopedLock sl (self->pluginLock);
                auto& slot = self->slots[c][s];
                old = std::move (slot.plugin);
                slot.plugin = std::move (inst);
                slot.desc = desc;
                slot.bypassed = bypassed;
            }
            old.reset();

            self->updateLatency();
            self->slotsChanged.sendChangeMessage();
            if (onDone) onDone ({});
        });
}

void TransientSplitProcessor::clearSlot (int c, int s)
{
    if (c < 0 || c >= kChains || s < 0 || s >= kSlots)
        return;

    windows[c][s].reset();

    std::unique_ptr<juce::AudioPluginInstance> old;
    {
        const juce::ScopedLock sl (pluginLock);
        old = std::move (slots[c][s].plugin);
        slots[c][s].desc = {};
        slots[c][s].bypassed = false;
    }
    old.reset();

    updateLatency();
    slotsChanged.sendChangeMessage();
}

void TransientSplitProcessor::setSlotBypassed (int c, int s, bool b)
{
    slots[c][s].bypassed = b;
    updateLatency();
}

bool TransientSplitProcessor::isSlotBypassed (int c, int s) const
{
    return slots[c][s].bypassed.load();
}

juce::String TransientSplitProcessor::getSlotName (int c, int s) const
{
    return slots[c][s].plugin != nullptr ? slots[c][s].plugin->getName() : juce::String();
}

void TransientSplitProcessor::openPluginWindow (int c, int s)
{
    if (windows[c][s] != nullptr)
    {
        windows[c][s]->toFront (true);
        return;
    }

    auto* p = slots[c][s].plugin.get();
    if (p == nullptr)
        return;

    juce::AudioProcessorEditor* ed = p->hasEditor() ? p->createEditorIfNeeded() : nullptr;
    if (ed == nullptr)
        ed = new juce::GenericAudioProcessorEditor (*p);

    juce::WeakReference<TransientSplitProcessor> weak (this);
    windows[c][s] = std::make_unique<PluginWindow> (
        ed, p->getName() + (c == 0 ? "  (Attack)" : "  (Sustain)"),
        [weak, c, s]
        {
            juce::MessageManager::callAsync ([weak, c, s]
            {
                if (auto* self = weak.get())
                    self->windows[c][s].reset();
            });
        });
}

//==============================================================================
// State: Parameter + alle gehosteten Plugins (inkl. deren Zustand)
void TransientSplitProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    auto xml = std::make_unique<juce::XmlElement> ("TSH_STATE");

    if (auto params = apvts.copyState().createXml())
        xml->addChildElement (params.release());

    for (int c = 0; c < kChains; ++c)
        for (int s = 0; s < kSlots; ++s)
            if (slots[c][s].plugin != nullptr)
            {
                auto* e = xml->createNewChildElement ("SLOT");
                e->setAttribute ("chain", c);
                e->setAttribute ("slot", s);
                e->setAttribute ("bypass", slots[c][s].bypassed.load());
                e->addChildElement (slots[c][s].desc.createXml().release());

                juce::MemoryBlock m;
                slots[c][s].plugin->getStateInformation (m);
                e->setAttribute ("state", m.toBase64Encoding());
            }

    copyXmlToBinary (*xml, dest);
}

void TransientSplitProcessor::setStateInformation (const void* data, int size)
{
    auto xml = getXmlFromBinary (data, size);
    if (xml == nullptr || ! xml->hasTagName ("TSH_STATE"))
        return;

    if (auto* p = xml->getChildByName ("PARAMS"))
        apvts.replaceState (juce::ValueTree::fromXml (*p));

    for (int c = 0; c < kChains; ++c)
        for (int s = 0; s < kSlots; ++s)
            clearSlot (c, s);

    for (auto* e : xml->getChildWithTagNameIterator ("SLOT"))
    {
        const int c = e->getIntAttribute ("chain", -1);
        const int s = e->getIntAttribute ("slot", -1);
        if (c < 0 || c >= kChains || s < 0 || s >= kSlots)
            continue;

        juce::PluginDescription d;
        auto* pe = e->getChildByName ("PLUGIN");
        if (pe != nullptr && d.loadFromXml (*pe))
            loadPlugin (c, s, d, e->getStringAttribute ("state"), e->getBoolAttribute ("bypass"));
    }
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new TransientSplitProcessor();
}
