#pragma once

#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>
#include <atomic>
#include <functional>

class PluginWindow;

/**
    Teilt das Eingangssignal in Attack und Sustain (komplementär: Attack + Sustain = Original),
    schickt jeden Pfad durch eine Kette aus bis zu 4 gehosteten VST3-Effekten und mischt
    die Pfade wieder zusammen. Latenzen der gehosteten Plugins werden ausgeglichen.
*/
class TransientSplitProcessor : public juce::AudioProcessor,
                                private juce::ChangeListener
{
public:
    static constexpr int kChains   = 2;        // 0 = Attack, 1 = Sustain
    static constexpr int kSlots    = 4;        // Plugins pro Kette
    static constexpr int kMaxDelay = 1 << 18;  // max. Latenzausgleich in Samples

    TransientSplitProcessor();
    ~TransientSplitProcessor() override;

    // AudioProcessor
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Transient Split Host"; }
    bool acceptsMidi() const override  { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 3.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    // --- API für den Editor (nur Message-Thread) ---
    void loadPlugin (int chain, int slot, const juce::PluginDescription& desc,
                     const juce::String& stateBase64 = {}, bool bypassed = false,
                     std::function<void (const juce::String&)> onDone = {});
    void clearSlot (int chain, int slot);
    void setSlotBypassed (int chain, int slot, bool bypassed);
    bool isSlotBypassed (int chain, int slot) const;
    juce::String getSlotName (int chain, int slot) const;
    void openPluginWindow (int chain, int slot);

    juce::AudioProcessorValueTreeState apvts;
    juce::AudioPluginFormatManager formatManager;
    juce::KnownPluginList knownPlugins;
    juce::File deadMansPedalFile;
    juce::ChangeBroadcaster slotsChanged;

private:
    using Delay = juce::dsp::DelayLine<float, juce::dsp::DelayLineInterpolationTypes::None>;

    struct Slot
    {
        std::unique_ptr<juce::AudioPluginInstance> plugin;
        juce::PluginDescription desc;
        std::atomic<bool> bypassed { false };
    };

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    void changeListenerCallback (juce::ChangeBroadcaster*) override;   // speichert Plugin-Liste
    void allocateBuffers();
    void updateLatency();
    void processChunk (juce::AudioBuffer<float>&);
    void processChain (int chain, juce::AudioBuffer<float>&);
    static void applyDelay (Delay&, juce::AudioBuffer<float>&, int delaySamples);

    // Reihenfolge wichtig: Fenster müssen VOR den Plugins zerstört werden
    Slot slots[kChains][kSlots];
    std::unique_ptr<PluginWindow> windows[kChains][kSlots];

    juce::CriticalSection pluginLock;
    juce::File pluginListFile;

    std::atomic<float>* pAtkGain = nullptr;
    std::atomic<float>* pSusGain = nullptr;
    std::atomic<float>* pSens    = nullptr;
    std::atomic<float>* pAtkLen  = nullptr;
    std::atomic<float>* pMix     = nullptr;
    std::atomic<float>* pOutGain = nullptr;
    std::atomic<float>* pSoloA   = nullptr;
    std::atomic<float>* pSoloS   = nullptr;

    double currentSampleRate = 44100.0;
    int currentBlockSize = 512;
    int maxBlock = 512;
    std::atomic<bool> prepared { false };

    juce::AudioBuffer<float> atkBuf, susBuf, dryBuf, scratch;
    juce::MidiBuffer hostMidi;

    Delay atkDelay { kMaxDelay }, susDelay { kMaxDelay }, dryDelay { kMaxDelay };
    std::atomic<int> atkDelaySamples { 0 }, susDelaySamples { 0 }, dryDelaySamples { 0 };

    float fastEnv = 0.0f, slowEnv = 0.0f, weight = 0.0f;
    juce::SmoothedValue<float> atkGainSm, susGainSm, mixSm, outGainSm;

    JUCE_DECLARE_WEAK_REFERENCEABLE (TransientSplitProcessor)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TransientSplitProcessor)
};
