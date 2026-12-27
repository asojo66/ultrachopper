#include "Check.h"
#include "PluginProcessor.h"
#include "WaveformView.h"

#include <thread>

namespace
{
    double getLevel (UltraChopperProcessor& p, const juce::MidiBuffer& events, int blocks = 20)
    {
        juce::AudioBuffer<float> audio (2, 512);
        double level = 0.0;

        for (int i = 0; i < blocks; ++i)
        {
            auto midi = i == 0 ? events : juce::MidiBuffer();
            p.processBlock (audio, midi);
            level = juce::jmax (level, (double) audio.getMagnitude (0, 512));
        }

        return level;
    }

    juce::MidiBuffer note (int number, bool on)
    {
        juce::MidiBuffer m;
        m.addEvent (on ? juce::MidiMessage::noteOn (1, number, 0.8f) : juce::MidiMessage::noteOff (1, number), 100);
        return m;
    }

    void set (UltraChopperProcessor& p, const char* paramID, float value)
    {
        auto* parameter = p.parameters.getParameter (paramID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }

    void writeWav (const juce::File& file, float hz, int channels)
    {
        file.deleteFile();
        juce::AudioBuffer<float> audio (channels, 44100);

        for (int ch = 0; ch < channels; ++ch)
            for (int i = 0; i < audio.getNumSamples(); ++i)
                audio.setSample (ch, i, 0.5f * std::sin ((float) i * hz * juce::MathConstants<float>::twoPi / 44100.0f));

        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
        auto writer = juce::WavAudioFormat().createWriterFor (stream, juce::AudioFormatWriterOptions()
                                                                          .withSampleRate (44100.0)
                                                                          .withNumChannels (channels)
                                                                          .withBitsPerSample (24));
        writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());
    }

    struct FakeHost : juce::AudioPlayHead
    {
        juce::Optional<PositionInfo> getPosition() const override
        {
            PositionInfo info;
            info.setBpm (bpm);
            info.setTimeSignature (signature);
            info.setIsPlaying (playing);
            info.setTimeInSeconds (seconds);
            info.setPpqPosition (quarters);
            info.setPpqPositionOfLastBarStart (barStart);
            return info;
        }

        double bpm = 120.0, seconds = 0.0, quarters = 0.0, barStart = 0.0;
        bool playing = false;
        TimeSignature signature { 4, 4 };
    };

    void testSync()
    {
        FakeHost host;
        UltraChopperProcessor p;
        p.setPlayHead (&host);
        p.prepareToPlay (48000.0, 512);
        set (p, id::source, 2.0f);

        const auto choose = [&p] (const char* division, float feel, float multiply)
        {
            const auto* choices = dynamic_cast<juce::AudioParameterChoice*> (p.parameters.getParameter (id::division));
            set (p, id::division, (float) choices->choices.indexOf (division));
            set (p, id::feel, feel);
            set (p, id::multiply, multiply);
        };
        const auto playing = [&p] { getLevel (p, note (90, true)); return (double) p.getEngine().getCurrentFrequency(); };

        choose ("1/4", 0, 1);     checkNear (playing(), 2.0, 1e-4, "1/4 at 120 BPM");
        choose ("1/16", 0, 1);    checkNear (playing(), 8.0, 1e-4, "1/16 at 120 BPM");
        choose ("1/8", 1, 1);     checkNear (playing(), 6.0, 1e-4, "1/8 triplet");
        choose ("1/8", 2, 1);     checkNear (playing(), 8.0 / 3.0, 1e-4, "1/8 dotted");
        choose ("1/4", 0, 5);     checkNear (playing(), 10.0, 1e-4, "5 times per beat");
        choose ("1/2048", 0, 1);  checkNear (playing(), 1024.0, 0.01, "fast enough to be a note");
        choose ("8 bars", 0, 1);  checkNear (playing(), 1.0 / 16.0, 1e-5, "8 bars");
        host.signature = { 3, 4 };
        choose ("1 bar", 0, 1);   checkNear (playing(), 2.0 / 3.0, 1e-4, "1 bar of 3/4");
        choose ("1/4", 0, 1);
        host.bpm = 90.0;          checkNear (playing(), 1.5, 1e-4, "follows a tempo change");
        p.setPlayHead (nullptr);  checkNear (playing(), 1.5, 1e-4, "keeps the last tempo if the host stops telling");

        // The plugin's own tempo.
        p.setPlayHead (&host);
        set (p, id::bpm, 150.0f);
        checkNear (playing(), 1.5, 1e-4, "ignores its own tempo while following the project");
        set (p, id::projectBpm, 0.0f);
        checkNear (playing(), 2.5, 1e-4, "uses its own tempo");

        // A project saved before these parameters existed.
        juce::MemoryBlock data;
        p.getStateInformation (data);
        auto state = juce::ValueTree::readFromData (data.getData(), data.getSize());
        auto saved = state.getChild (0);

        for (const auto* paramID : { id::division, id::feel, id::multiply, id::bpm, id::projectBpm, id::gridLock })
            saved.removeChild (saved.getChildWithProperty ("id", paramID), nullptr);

        set (p, id::multiply, 7.0f);
        data.reset();
        juce::MemoryOutputStream stream (data, false);
        state.writeToStream (stream);
        stream.flush();
        p.setStateInformation (data.getData(), (int) data.getSize());
        checkNear (*p.parameters.getRawParameterValue (id::multiply), 1.0, 0.0, "older projects load with the defaults");
        checkNear (*p.parameters.getRawParameterValue (id::projectBpm), 1.0, 0.0, "and follow the project");
    }

    /** Holds a note that starts away from the grid and returns when the first hit is heard, in seconds of the song. */
    double findFirstHit (FakeHost host, bool followProject, float ownBpm, const juce::File& click)
    {
        UltraChopperProcessor p;
        p.setPlayHead (&host);
        p.prepareToPlay (48000.0, 480);
        p.loadSample (click);
        set (p, id::source, 2.0f);
        set (p, id::gridLock, 1.0f);
        set (p, id::projectBpm, followProject ? 1.0f : 0.0f);
        set (p, id::bpm, ownBpm);
        set (p, id::fade, 0.0f);
        set (p, id::length, 1.0f);
        set (p, id::division, 5.0f); // 1/4
        host.playing = true;
        juce::AudioBuffer<float> audio (2, 480);

        for (int block = 0; block < 100; ++block)
        {
            juce::MidiBuffer midi;

            if (block == 0)
                midi.addEvent (juce::MidiMessage::noteOn (1, 60, 1.0f), 0);

            p.processBlock (audio, midi);

            for (int i = 0; i < 480; ++i)
                if (audio.getSample (0, i) > 0.1f)
                    return host.seconds + (i - p.getLatencySamples()) / 48000.0;

            host.seconds += 0.01;
            host.quarters += 0.01 * host.bpm / 60.0;
        }

        return -1.0;
    }

    void testGrid (const juce::File& folder)
    {
        const auto file = folder.getChildFile ("click.wav");
        {
            juce::AudioBuffer<float> audio (1, 4800);
            audio.clear();
            audio.setSample (0, 0, 0.9f);
            std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
            auto writer = juce::WavAudioFormat().createWriterFor (stream, juce::AudioFormatWriterOptions()
                                                                              .withSampleRate (48000.0)
                                                                              .withNumChannels (1)
                                                                              .withBitsPerSample (24));
            writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());
        }

        FakeHost host; // At 120 BPM there is a beat every 0.5 s.
        host.seconds = 10.13;
        host.quarters = 20.26;
        host.barStart = 20.0;
        checkNear (findFirstHit (host, true, 100.0f, file), 10.5, 0.0001, "locked to the beats of the project");
        checkNear (findFirstHit (host, false, 100.0f, file), 10.2, 0.0001, "locked with its own tempo");

        // After a 7/8 bar, the beats of the following 4/4 bars are half a beat away from the start of the song.
        host.quarters = 23.6;
        host.barStart = 23.5;
        checkNear (findFirstHit (host, true, 100.0f, file), 10.13 + 0.9 * 0.5, 0.0001, "stays on the bar lines after an odd bar");
    }

    void drag (juce::Component& c, juce::Point<float> from, juce::Point<float> to)
    {
        const auto event = [&] (juce::Point<float> position, bool dragged)
        {
            return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), position, juce::ModifierKeys::leftButtonModifier,
                                     0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, {}, from, {}, 1, dragged);
        };

        c.mouseDown (event (from, false));
        c.mouseDrag (event (to, true));
        c.mouseUp (event (to, true));
    }

    /** The built-in sample is 500 ms long, so in a view 1000 pixels wide each pixel is 0.5 ms. */
    void testWaveformView()
    {
        UltraChopperProcessor p;
        WaveformView view (p);
        view.setSize (1000, 200);
        const auto startMs = [&p] { return *p.parameters.getRawParameterValue (id::start) * 500.0; };
        const auto lengthMs = [&p] { return (double) *p.parameters.getRawParameterValue (id::length); };

        drag (view, { 100.0f, 50.0f }, { 200.0f, 50.0f });
        checkNear (lengthMs(), 100.0, 0.1, "dragging the right edge changes the length");
        drag (view, { 50.0f, 50.0f }, { 250.0f, 50.0f });
        checkNear (startMs(), 100.0, 0.1, "dragging the middle moves the window");
        checkNear (lengthMs(), 100.0, 0.1, "without changing its length");
        drag (view, { 200.0f, 50.0f }, { 300.0f, 50.0f });
        checkNear (startMs(), 150.0, 0.1, "dragging the left edge moves the start");
        checkNear (startMs() + lengthMs(), 200.0, 0.1, "and leaves the end where it was");
        drag (view, { 350.0f, 50.0f }, { 5000.0f, 50.0f });
        checkNear (startMs() + lengthMs(), 500.0, 0.1, "the window stops at the end of the sample");

        view.showWindow(); // 50 ms plus a quarter on each side, held inside the sample.
        drag (view, { 500.0f, 50.0f }, { 500.0f - 1000.0f / 7.5f, 50.0f });
        checkNear (startMs(), 440.0, 0.1, "dragging follows the mouse when zoomed in");
    }

    juce::Button* findButton (juce::Component& parent, const juce::String& name)
    {
        for (auto* child : parent.getChildren())
        {
            if (auto* button = dynamic_cast<juce::Button*> (child); button != nullptr && button->getButtonText() == name)
                return button;

            if (auto* found = findButton (*child, name))
                return found;
        }

        return nullptr;
    }

    void testButtons (const juce::File& wav)
    {
        FakeHost host;
        host.bpm = 93.0;
        UltraChopperProcessor p;
        p.setPlayHead (&host);
        p.prepareToPlay (48000.0, 512);
        getLevel (p, {});
        const auto original = p.getSampleName();
        const std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditorAndMakeActive());

        p.loadSample (wav);
        check (p.getSampleName() != original, "another sample is loaded");
        findButton (*editor, "Default sample")->onClick();
        check (p.getSampleName() == original && p.getSample()->getLength() == 24000, "the button brings the default sample back");
        check (getLevel (p, note (57, true)) > 0.05, "and it plays");

        set (p, id::source, 2.0f);
        findButton (*editor, "Project BPM")->setToggleState (false, juce::sendNotificationSync);
        checkNear (p.getTempo().bpm, 93.0, 0.01, "turning Project BPM off keeps the tempo of the project");
        p.editorBeingDeleted (editor.get());
    }

    void saveScreenshot (UltraChopperProcessor& p, const juce::File& file)
    {
        const std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditorAndMakeActive());
        editor->setSize (1160, 880);

        for (int i = 0; i < 12; ++i) // Lets the moving parts move.
        {
            juce::Thread::sleep (40);
            juce::Timer::callPendingTimersSynchronously();
        }

        const auto before = juce::Time::getMillisecondCounterHiRes();
        for (int i = 0; i < 20; ++i)
            editor->createComponentSnapshot (editor->getLocalBounds(), true, 1.0f);
        std::printf ("       painting the whole editor takes %.1f ms\n", (juce::Time::getMillisecondCounterHiRes() - before) / 20.0);

        const auto image = editor->createComponentSnapshot (editor->getLocalBounds(), true, 1.5f);
        p.editorBeingDeleted (editor.get());
        file.deleteFile();
        juce::FileOutputStream stream (file);
        check (juce::PNGImageFormat().writeImageToStream (image, stream), "editor opens and draws");
    }
}

int main (int argc, char* argv[])
{
    const juce::ScopedJuceInitialiser_GUI gui;
    const auto folder = juce::File::createTempFile ("UltraChopperTests");
    folder.createDirectory();

    checkNear (parseFrequency ("440 Hz (A4)"), 440.0, 0.001, "reads a frequency");
    checkNear (parseFrequency ("1,5k"), 1500.0, 0.001, "reads kilohertz");
    checkNear (parseFrequency ("a4"), 440.0, 0.001, "reads a note");
    checkNear (parseFrequency ("Bb3"), 233.08, 0.01, "reads a flat");
    checkNear (parseFrequency ("C#-1"), 8.66, 0.01, "reads a negative octave");
    checkNear (parseFrequency ("hello"), 0.0, 0.0, "rejects anything else");

    UltraChopperProcessor plugin;
    plugin.setPlayConfigDetails (0, 2, 48000.0, 512);
    plugin.prepareToPlay (48000.0, 512);

    check (getLevel (plugin, {}) == 0.0, "silent without notes");
    check (getLevel (plugin, note (57, true)) > 0.05, "built-in sample plays");
    getLevel (plugin, note (57, false), 40);
    check (getLevel (plugin, {}) == 0.0, "silent again after note off");

    const auto wav = folder.getChildFile ("tone.wav"), mono = folder.getChildFile ("mono.wav"), text = folder.getChildFile ("text.wav");
    writeWav (wav, 100.0f, 2);
    writeWav (mono, 100.0f, 1);
    text.replaceWithText ("not audio");

    check (plugin.loadSample (mono).wasOk(), "loads a mono file");
    check (plugin.getSample()->read (0, 110.0)[1] > 0.4f, "a mono file plays on both sides");
    check (plugin.loadSample (wav).wasOk() && plugin.getSampleName() == "tone.wav", "loads a stereo file");
    check (plugin.loadSample (text).failed() && plugin.getSampleName() == "tone.wav", "a bad file leaves the sample alone");
    check (plugin.loadSample (folder.getChildFile ("nothing.wav")).failed(), "a missing file is reported");
    check (getLevel (plugin, note (57, true)) > 0.05, "loaded sample plays");

    set (plugin, id::length, 12.5f);
    set (plugin, id::start, 0.25f);
    set (plugin, id::mode, 2.0f);
    juce::MemoryBlock saved;
    plugin.getStateInformation (saved);
    wav.deleteFile(); // The project has to work on another computer.

    UltraChopperProcessor restored;
    restored.prepareToPlay (48000.0, 512);
    restored.setStateInformation (saved.getData(), (int) saved.getSize());
    checkNear (*restored.parameters.getRawParameterValue (id::length), 12.5, 0.001, "restores the window length");
    checkNear (*restored.parameters.getRawParameterValue (id::start), 0.25, 0.0001, "restores the window start");
    check (*restored.parameters.getRawParameterValue (id::mode) == 2.0f, "restores the mode");
    check (restored.getSampleName() == "tone.wav" && restored.getSample()->getLength() == 44100, "restores the sample without its file");
    check (getLevel (restored, note (57, true)) > 0.05, "restored sample plays");

    testWaveformView();
    testSync();
    testGrid (folder);

    testButtons (mono);

    // Swapping samples while the audio thread is running.
    {
        std::atomic<bool> stop { false };
        std::atomic<int> blocks { 0 };
        std::thread audioThread ([&]
        {
            juce::AudioBuffer<float> audio (2, 64);

            while (! stop)
            {
                auto midi = note (40 + blocks % 40, blocks % 2 == 0);
                restored.processBlock (audio, midi);
                ++blocks;
            }
        });

        struct Swapper : juce::Timer
        {
            explicit Swapper (std::function<void()> f) : swap (std::move (f)) { startTimer (5); }

            void timerCallback() override
            {
                swap();

                if (--remaining == 0)
                {
                    stopTimer();
                    juce::MessageManager::getInstance()->stopDispatchLoop();
                }
            }

            std::function<void()> swap;
            int remaining = 200;
        };

        const Swapper swapper ([&]
        {
            restored.loadSample (mono);
            restored.setStateInformation (saved.getData(), (int) saved.getSize());
        });
        juce::MessageManager::getInstance()->runDispatchLoop();

        stop = true;
        audioThread.join();
        check (blocks > 200, "swaps samples while playing");
    }

    if (argc > 1)
    {
        UltraChopperProcessor shown;
        shown.prepareToPlay (48000.0, 512);
        set (shown, id::source, 2.0f);
        set (shown, id::voiceMode, 2.0f);
        set (shown, id::glideMode, 1.0f);
        set (shown, id::start, 0.04f);
        getLevel (shown, note (45, true));
        FakeHost host;
        host.bpm = 137.5;
        shown.setPlayHead (&host);
        getLevel (shown, {});
        const auto image = juce::File::getCurrentWorkingDirectory().getChildFile (juce::String::fromUTF8 (argv[1]));
        saveScreenshot (shown, image);

        set (shown, id::source, 0.0f);
        set (shown, id::gain, 0.0f);
        getLevel (shown, {});
        saveScreenshot (shown, image.getSiblingFile (image.getFileNameWithoutExtension() + "-note.png"));
    }

    folder.deleteRecursively();
    std::printf ("\n%d failed\n", failures);
    return failures == 0 ? 0 : 1;
}
