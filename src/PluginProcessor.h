#pragma once

#include "Parameters.h"
#include "dsp/Engine.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_utils/juce_audio_utils.h>

class UltraChopperProcessor final : public juce::AudioProcessor,
                                    public juce::ChangeBroadcaster, // Tells the editor about a new sample.
                                    private juce::Timer
{
public:
    using SamplePtr = std::shared_ptr<const uc::SampleData>;

    UltraChopperProcessor();
    ~UltraChopperProcessor() override;

    /** Replaces the sample. On failure the current one stays, and the result says why. */
    juce::Result loadSample (const juce::File&);

    /** Goes back to the sample the plugin starts with. */
    void loadBuiltInSample();

    SamplePtr getSample() const;
    juce::String getSampleName() const;
    juce::String getSupportedFiles() const                { return formats.getWildcardForAllFormats(); }
    const uc::Engine& getEngine() const noexcept          { return engine; }

    /** The last tempo the host reported, or 120 if it never did. Can be called from any thread. */
    double getProjectBpm() const noexcept                 { return projectBpm; }

    /** The tempo in use: the one of the project or the plugin's own. */
    Tempo getTempo() const noexcept
    {
        return { reader.followsProjectTempo() ? projectBpm.load() : reader.getOwnBpm(), quartersPerBar };
    }

    /** The parameters, with synced rates already converted to a frequency. */
    uc::Settings getSettings() const noexcept             { return reader.read (getTempo()); }

    juce::AudioProcessorValueTreeState parameters { *this, nullptr, "Parameters", createParameterLayout() };
    juce::MidiKeyboardState keyboard;

    /** The peak of the output, falling back slowly, for the parts of the editor that move. */
    float getOutputLevel() const noexcept                 { return outputLevel; }

    //==============================================================================
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override                                {}
    void reset() override                                           { engine.allSoundOff(); }
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    bool hasEditor() const override                                 { return true; }

    const juce::String getName() const override                     { return JucePlugin_Name; }
    bool acceptsMidi() const override                               { return true; }
    bool producesMidi() const override                              { return false; }
    bool isMidiEffect() const override                              { return false; }
    bool supportsMPE() const override                               { return true; }
    double getTailLengthSeconds() const override;

    int getNumPrograms() override                                   { return 1; }
    int getCurrentProgram() override                                { return 0; }
    void setCurrentProgram (int) override                           {}
    const juce::String getProgramName (int) override                { return "Default"; }
    void changeProgramName (int, const juce::String&) override      {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

private:
    juce::AudioProcessorEditor* createEditor() override;
    void timerCallback() override;

    juce::Result decodeAndUse (const juce::MemoryBlock& fileContents, const juce::String& name, const juce::String& path);
    void setSample (SamplePtr, const juce::String& name, const juce::String& path, juce::MemoryBlock contents);
    using HostPosition = juce::Optional<juce::AudioPlayHead::PositionInfo>;
    void updateTempo (const HostPosition&) noexcept;
    std::optional<double> findGridPosition (const HostPosition&, const uc::Settings&) const noexcept;
    void handleMidi (const juce::MidiMessage&) noexcept;

    ParameterReader reader { parameters };
    juce::AudioFormatManager formats;
    uc::Engine engine;
    std::atomic<float> outputLevel { 0.0f };
    std::atomic<double> projectBpm { Tempo().bpm }, quartersPerBar { Tempo().quartersPerBar };

    // The sample the user chose. The lock is never taken by the audio thread.
    juce::CriticalSection sampleLock;
    SamplePtr sample;
    juce::String sampleName, samplePath; // An empty path means the built-in sample.
    juce::MemoryBlock sampleContents;    // The original file, saved inside the project.

    // Hand-over to the audio thread: it announces in 'playing' what it is about to read, and
    // replaced samples are kept in 'retired' until it has moved on to the new one.
    std::atomic<const uc::SampleData*> wanted { nullptr }, playing { nullptr };
    std::vector<SamplePtr> retired;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UltraChopperProcessor)
};
