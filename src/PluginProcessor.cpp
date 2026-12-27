#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <span>

namespace
{
    constexpr double maxSampleSeconds = 300.0;

    // Larger files are saved as a path only: hosts copy the state often (undo, autosave...).
    constexpr size_t maxEmbeddedBytes = 32 * 1024 * 1024;

    /** Something to play before loading anything: one bang from an exhaust pipe. */
    std::shared_ptr<const uc::SampleData> createExhaustPop()
    {
        constexpr double rate = 48000.0;
        std::vector<float> audio ((size_t) (0.5 * rate));
        juce::Random random (1903);
        double thumpPhase = 0.0, noise = 0.0;

        for (size_t i = 0; i < audio.size(); ++i)
        {
            const auto t = (double) i / rate;
            thumpPhase += juce::MathConstants<double>::twoPi * (55.0 + 260.0 * std::exp (-t * 45.0)) / rate;
            noise += 0.35 * (random.nextDouble() * 2.0 - 1.0 - noise);

            const auto thump  = std::sin (thumpPhase) * std::exp (-t * 14.0);
            const auto pipe   = std::sin (thumpPhase * 3.02) * std::exp (-t * 30.0) * 0.5;
            const auto rattle = noise * (1.6 * std::exp (-t * 60.0) + 0.5 * std::exp (-t * 12.0));
            const auto edges  = std::min ({ 1.0, t * 2000.0, (0.5 - t) * 100.0 });
            audio[i] = (float) (0.9 * edges * std::tanh (1.8 * (thump + pipe + rattle)));
        }

        return std::make_shared<uc::SampleData> (audio.data(), audio.data(), (int) audio.size(), rate);
    }
}

UltraChopperProcessor::UltraChopperProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
    formats.registerBasicFormats();
    loadBuiltInSample();
}

UltraChopperProcessor::~UltraChopperProcessor()
{
    stopTimer();
}

//==============================================================================
juce::Result UltraChopperProcessor::loadSample (const juce::File& file)
{
    juce::MemoryBlock contents;

    if (! file.loadFileAsData (contents))
        return juce::Result::fail ("Could not open " + file.getFileName());

    return decodeAndUse (contents, file.getFileName(), file.getFullPathName());
}

juce::Result UltraChopperProcessor::decodeAndUse (const juce::MemoryBlock& contents, const juce::String& name, const juce::String& path)
{
    std::unique_ptr<juce::AudioFormatReader> file (
        formats.createReaderFor (std::make_unique<juce::MemoryInputStream> (contents, false)));

    if (file == nullptr || file->numChannels == 0 || ! (file->sampleRate > 0.0))
        return juce::Result::fail (name + " is not an audio file that can be read");

    if (file->lengthInSamples < 2)
        return juce::Result::fail (name + " is empty");

    const auto length = (int) std::min (file->lengthInSamples, (juce::int64) (maxSampleSeconds * file->sampleRate));
    juce::AudioBuffer<float> audio (2, length);
    audio.clear();

    if (! file->read (&audio, 0, length, 0, true, true)) // Copies mono files to both channels.
        return juce::Result::fail (name + " is damaged");

    // Float files can contain anything, and a single NaN would silence the plugin for good.
    for (int ch = 0; ch < audio.getNumChannels(); ++ch)
        for (auto& v : std::span (audio.getWritePointer (ch), (size_t) length))
            v = std::isfinite (v) ? juce::jlimit (-16.0f, 16.0f, v) : 0.0f;

    setSample (std::make_shared<uc::SampleData> (audio.getReadPointer (0), audio.getReadPointer (1), length, file->sampleRate),
               name, path, contents);
    return juce::Result::ok();
}

void UltraChopperProcessor::loadBuiltInSample()
{
    setSample (createExhaustPop(), "Exhaust Pop (built-in)", {}, {});
}

void UltraChopperProcessor::setSample (SamplePtr newSample, const juce::String& name, const juce::String& path, juce::MemoryBlock contents)
{
    {
        const juce::ScopedLock lock (sampleLock);

        if (sample != nullptr)
            retired.push_back (std::move (sample));

        sample = std::move (newSample);
        sampleName = name;
        samplePath = path;
        sampleContents = contents.getSize() <= maxEmbeddedBytes ? std::move (contents) : juce::MemoryBlock();
        wanted = sample.get();
    }

    if (! isTimerRunning())
        startTimer (200);

    sendChangeMessage();
}

void UltraChopperProcessor::timerCallback()
{
    const juce::ScopedLock lock (sampleLock);
    std::erase_if (retired, [this] (const SamplePtr& s) { return s.get() != playing; });

    if (retired.empty())
        stopTimer();
}

UltraChopperProcessor::SamplePtr UltraChopperProcessor::getSample() const
{
    const juce::ScopedLock lock (sampleLock);
    return sample;
}

juce::String UltraChopperProcessor::getSampleName() const
{
    const juce::ScopedLock lock (sampleLock);
    return sampleName;
}

//==============================================================================
void UltraChopperProcessor::prepareToPlay (double sampleRate, int)
{
    engine.setSettings (getSettings());
    engine.prepare (sampleRate);
    setLatencySamples (engine.getLatencySamples());
}

bool UltraChopperProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    return layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

double UltraChopperProcessor::getTailLengthSeconds() const
{
    return getSettings().release;
}

void UltraChopperProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto numSamples = buffer.getNumSamples();
    buffer.clear();

    const uc::SampleData* current;

    do
    {
        current = wanted;
        playing = current;
    }
    while (current != wanted); // It may have been retired before we announced it.

    engine.setSample (current);
    auto* host = getPlayHead();
    const auto hostPosition = host != nullptr ? host->getPosition() : HostPosition();
    updateTempo (hostPosition);

    const auto settings = getSettings();
    engine.setSettings (settings);
    engine.setGrid (findGridPosition (hostPosition, settings));
    keyboard.processNextMidiBuffer (midi, 0, numSamples, true);

    auto* left = buffer.getWritePointer (0);
    auto* right = buffer.getWritePointer (1);
    int done = 0;

    for (const auto event : midi)
    {
        const auto position = juce::jlimit (done, numSamples, event.samplePosition);
        engine.render (left + done, right + done, position - done);
        done = position;
        handleMidi (event.getMessage());
    }

    engine.render (left + done, right + done, numSamples - done);
    midi.clear();

    const auto fallback = (float) std::exp (-numSamples / (0.12 * getSampleRate()));
    outputLevel = juce::jmax (buffer.getMagnitude (0, numSamples), outputLevel * fallback);
}

void UltraChopperProcessor::updateTempo (const HostPosition& position) noexcept
{
    if (! position)
        return;

    if (const auto value = position->getBpm(); value && *value > 0.0)
        projectBpm = juce::jlimit (1.0, 999.0, *value);

    if (const auto signature = position->getTimeSignature(); signature && signature->numerator > 0 && signature->denominator > 0)
        quartersPerBar = 4.0 * signature->numerator / signature->denominator;
}

/** How many repetitions fit between the start of the song and now, or nothing when they are not locked to it. */
std::optional<double> UltraChopperProcessor::findGridPosition (const HostPosition& position, const uc::Settings& settings) const noexcept
{
    if (! position || ! position->getIsPlaying() || ! reader.isGridLocked())
        return {};

    if (reader.followsProjectTempo())
    {
        if (const auto quarters = position->getPpqPosition())
        {
            auto fromStart = *quarters;

            // Counting whole bars keeps the grid on the bar lines after a change of time signature.
            if (const auto barStart = position->getPpqPositionOfLastBarStart())
                fromStart = std::round (*barStart / quartersPerBar) * quartersPerBar + *quarters - *barStart;

            return fromStart * settings.frequency * 60.0 / projectBpm;
        }
    }

    if (const auto seconds = position->getTimeInSeconds())
        return *seconds * settings.frequency;

    return {};
}

void UltraChopperProcessor::handleMidi (const juce::MidiMessage& m) noexcept
{
    const auto channel = m.getChannel() - 1;

    if (channel < 0)
        return;

    if (m.isNoteOn())                 engine.noteOn (channel, m.getNoteNumber(), m.getFloatVelocity());
    else if (m.isNoteOff())           engine.noteOff (channel, m.getNoteNumber());
    else if (m.isPitchWheel())        engine.pitchBend (channel, std::min (1.0, (m.getPitchWheelValue() - 8192) / 8191.0));
    else if (m.isChannelPressure())   engine.channelPressure (channel, (float) m.getChannelPressureValue() / 127.0f);
    else if (m.isAftertouch())        engine.polyPressure (channel, m.getNoteNumber(), (float) m.getAfterTouchValue() / 127.0f);
    else if (m.isController())        engine.controller (channel, m.getControllerNumber(), m.getControllerValue());
}

//==============================================================================
void UltraChopperProcessor::getStateInformation (juce::MemoryBlock& destination)
{
    juce::ValueTree state ("UltraChopper");
    state.setProperty ("version", 1, nullptr);
    state.appendChild (parameters.copyState(), nullptr);

    {
        const juce::ScopedLock lock (sampleLock);

        if (samplePath.isNotEmpty())
        {
            juce::ValueTree saved ("Sample");
            saved.setProperty ("name", sampleName, nullptr);
            saved.setProperty ("path", samplePath, nullptr);

            if (! sampleContents.isEmpty())
                saved.setProperty ("file", sampleContents, nullptr);

            state.appendChild (saved, nullptr);
        }
    }

    juce::MemoryOutputStream stream (destination, false);
    state.writeToStream (stream);
}

void UltraChopperProcessor::setStateInformation (const void* data, int size)
{
    const auto state = juce::ValueTree::readFromData (data, (size_t) size);

    if (! state.hasType ("UltraChopper"))
        return;

    if (const auto saved = state.getChildWithName (parameters.state.getType()); saved.isValid())
        parameters.replaceState (saved.createCopy());

    const auto saved = state.getChildWithName ("Sample");

    if (! saved.isValid())
    {
        loadBuiltInSample();
        return;
    }

    const auto name = saved["name"].toString();
    const auto path = saved["path"].toString();
    const auto* embedded = saved["file"].getBinaryData();

    const auto result = embedded != nullptr ? decodeAndUse (*embedded, name, path)
                                            : loadSample (juce::File::createFileWithoutCheckingPath (path));

    // Keep the reference, so that saving the project again does not lose it.
    if (result.failed())
    {
        const float silence[2] {};
        setSample (std::make_shared<uc::SampleData> (silence, silence, 2, 44100.0),
                   name.startsWith ("Missing: ") ? name : "Missing: " + name, path,
                   embedded != nullptr ? *embedded : juce::MemoryBlock());
    }
}

juce::AudioProcessorEditor* UltraChopperProcessor::createEditor()
{
    return new UltraChopperEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new UltraChopperProcessor();
}
