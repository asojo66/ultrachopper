#include "Check.h"
#include "dsp/Engine.h"

#include <chrono>
#include <complex>
#include <memory>
#include <random>
#include <string_view>

using namespace uc;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr double pi = 3.14159265358979323846;

    struct Rig
    {
        std::unique_ptr<Engine> engine = std::make_unique<Engine>();
        Settings settings;
        std::vector<float> left, right;

        explicit Rig (const SampleData& sample)
        {
            engine->setSample (&sample);
            settings.velocityAmount = 0.0f;
            apply();
            engine->prepare (sampleRate);
        }

        void apply()              { engine->setSettings (settings); }
        double pitch() const      { return hzToNote (engine->getCurrentFrequency()); }

        const std::vector<float>& run (double seconds)
        {
            const auto n = (size_t) std::lround (seconds * sampleRate);
            left.assign (n, 0.0f);
            right.assign (n, 0.0f);
            engine->render (left.data(), right.data(), (int) n);
            return left;
        }
    };

    /** A decaying, bright, noisy hit: what people will typically load. */
    SampleData makeHit (double rate = sampleRate)
    {
        std::mt19937 random (1);
        std::uniform_real_distribution<float> noise (-1.0f, 1.0f);
        std::vector<float> a ((size_t) rate);

        for (size_t i = 0; i < a.size(); ++i)
        {
            const auto t = (double) i / rate;
            a[i] = (float) (std::sin (2.0 * pi * 180.0 * t) * std::exp (-6.0 * t) + 0.3 * noise (random) * std::exp (-20.0 * t));
        }

        return { a.data(), a.data(), (int) a.size(), rate };
    }

    SampleData makeSine (double hz, double seconds)
    {
        std::vector<float> a ((size_t) (seconds * sampleRate));

        for (size_t i = 0; i < a.size(); ++i)
            a[i] = (float) std::sin (2.0 * pi * hz * (double) i / sampleRate);

        return { a.data(), a.data(), (int) a.size(), sampleRate };
    }

    /** Amplitude of one frequency (Hann windowed). */
    double amplitudeAt (const std::vector<float>& x, double hz)
    {
        std::complex<double> sum = 0.0;
        const auto n = (double) x.size();

        for (size_t i = 0; i < x.size(); ++i)
            sum += (double) x[i] * (1.0 - std::cos (2.0 * pi * (double) i / n)) * std::polar (1.0, -2.0 * pi * hz * (double) i / sampleRate);

        return 2.0 * std::abs (sum) / n;
    }

    /** How many cents the fundamental is away from where it should be. */
    double centsOff (const std::vector<float>& x, double expected)
    {
        double best = 0.0, bestAmplitude = -1.0;

        for (double cents = -60.0; cents <= 60.0; cents += 0.25)
        {
            const auto a = amplitudeAt (x, expected * std::exp2 (cents / 1200.0));

            if (a > bestAmplitude)
            {
                bestAmplitude = a;
                best = cents;
            }
        }

        return best;
    }

    double rms (const std::vector<float>& x)
    {
        double sum = 0.0;
        for (auto v : x) sum += (double) v * v;
        return std::sqrt (sum / (double) x.size());
    }

    /** Level of everything that is not a harmonic of 'hz', relative to the harmonics. */
    double aliasingDb (const std::vector<float>& x, double hz)
    {
        double harmonic = 0.0;

        for (double f = hz; f < sampleRate / 2.0; f += hz)
            harmonic += std::pow (amplitudeAt (x, f), 2.0) / 2.0;

        // Same Hann weighting as above, so the two powers can be compared.
        double total = 0.0;
        for (size_t i = 0; i < x.size(); ++i)
            total += std::pow (x[i] * (1.0 - std::cos (2.0 * pi * (double) i / (double) x.size())), 2.0);

        total /= 1.5 * (double) x.size();
        return 10.0 * std::log10 (std::max (1.0e-12, total - harmonic) / harmonic);
    }
}

static void testPitch()
{
    const auto hit = makeHit();

    for (const auto mode : { ChopMode::cut, ChopMode::overlap, ChopMode::fit })
    {
        double worst = 0.0;

        for (const auto note : { 33, 45, 58, 69, 81, 93 })
        {
            Rig rig (hit);
            rig.settings.chopMode = mode;
            rig.apply();
            rig.engine->noteOn (0, note, 1.0f);
            rig.run (0.1);
            worst = std::max (worst, std::abs (centsOff (rig.run (1.0), noteToHz (note))));
        }

        checkNear (worst, 0.0, 0.3, mode == ChopMode::cut ? "pitch error in cents, cut"
                                  : mode == ChopMode::overlap ? "pitch error in cents, overlap" : "pitch error in cents, fit");
    }

    const auto other = makeHit (44100.0);
    Rig rig (other);
    rig.engine->noteOn (0, 69, 1.0f);
    rig.run (0.1);
    checkNear (centsOff (rig.run (1.0), 440.0), 0.0, 0.3, "a sample with another sample rate is still in tune");
}

static void testManualFrequency()
{
    const auto hit = makeHit();
    Rig rig (hit);
    rig.settings.fixedFrequency = true;
    rig.settings.frequency = 123.4;
    rig.settings.tune = 7.0;
    rig.apply();
    rig.engine->reset();
    rig.engine->noteOn (0, 90, 1.0f);
    rig.run (0.1);
    checkNear (centsOff (rig.run (1.0), 123.4), 0.0, 0.5, "manual frequency ignores the note");

    rig.settings.frequency = 246.8;
    rig.apply();
    rig.run (0.1);
    checkNear (rig.engine->getCurrentFrequency(), 246.8, 0.01, "manual frequency follows the knob");

    // Slow enough to hear every hit: 4 per second must be 4 separate attacks.
    rig.settings.frequency = 4.0;
    rig.apply();
    rig.engine->reset();
    rig.engine->noteOn (0, 60, 1.0f);
    const auto& out = rig.run (1.0);
    int attacks = 0;

    for (size_t i = 0; i + 480 < out.size(); i += 480)
    {
        const auto level = [&] (size_t from) { double s = 0; for (size_t k = from; k < from + 480; ++k) s += std::abs (out[k]); return s / 480.0; };
        attacks += level (i) > 0.05 && (i == 0 || level (i - 480) < 0.01) ? 1 : 0;
    }

    checkNear (attacks, 4, 0, "separate hits per second at 4 Hz");
}

static void testBendAndVibrato()
{
    const auto hit = makeHit();
    Rig rig (hit);
    rig.settings.bendRange = 12.0;
    rig.apply();
    rig.engine->noteOn (0, 57, 1.0f);
    rig.engine->pitchBend (0, 1.0);
    rig.run (0.1);
    checkNear (centsOff (rig.run (1.0), 440.0), 0.0, 0.3, "pitch bend of an octave");
    rig.engine->pitchBend (0, -0.5);
    rig.run (0.1);
    checkNear (rig.pitch(), 51.0, 0.01, "pitch bend down");

    // RPN 0: the host sets the range.
    for (const auto& [number, value] : { std::pair (101, 0), std::pair (100, 0), std::pair (6, 24) })
        rig.engine->controller (0, number, value);
    rig.run (0.1);
    checkNear (rig.pitch(), 45.0, 0.01, "bend range set over MIDI");

    const auto range = [] (Rig& r, double seconds)
    {
        double lo = 1000.0, hi = -1000.0;
        int crossings = 0;
        auto last = r.pitch();
        const auto centre = 57.0;

        for (int i = 0; i < (int) (seconds * 1000.0); ++i)
        {
            r.run (0.001);
            lo = std::min (lo, r.pitch());
            hi = std::max (hi, r.pitch());
            crossings += last < centre && r.pitch() >= centre ? 1 : 0;
            last = r.pitch();
        }

        return std::tuple (lo, hi, crossings);
    };

    Rig vib (hit);
    vib.settings.vibratoDepth = 100.0;
    vib.settings.vibratoRate = 6.0;
    vib.apply();
    vib.engine->noteOn (0, 57, 1.0f);
    vib.run (0.05);
    const auto [lo, hi, cycles] = range (vib, 2.0);
    checkNear (hi, 58.0, 0.02, "vibrato top");
    checkNear (lo, 56.0, 0.02, "vibrato bottom");
    checkNear (cycles, 12, 1, "vibrato cycles in 2 s at 6 Hz");

    Rig wheel (hit);
    wheel.settings.wheelDepth = 200.0;
    wheel.apply();
    wheel.engine->noteOn (0, 57, 1.0f);
    wheel.run (0.05);
    checkNear (std::get<1> (range (wheel, 0.5)), 57.0, 0.001, "no vibrato with the wheel down");
    wheel.engine->controller (0, 1, 127);
    wheel.run (0.05);
    checkNear (std::get<1> (range (wheel, 0.5)), 59.0, 0.03, "mod wheel adds vibrato");
}

static void testGlide()
{
    const auto hit = makeHit();
    const auto start = [&] (VoiceMode voice, GlideMode glide)
    {
        Rig rig (hit);
        rig.settings.voiceMode = voice;
        rig.settings.glideMode = glide;
        rig.settings.glideSeconds = 0.2;
        rig.apply();
        rig.engine->noteOn (0, 48, 1.0f);
        rig.run (0.1);
        return rig;
    };

    {
        auto rig = start (VoiceMode::legato, GlideMode::legato);
        rig.engine->noteOn (0, 60, 1.0f);
        rig.run (0.1);
        checkNear (rig.pitch(), 54.0, 0.1, "glide is halfway after half the time");
        rig.run (0.11);
        checkNear (rig.pitch(), 60.0, 0.001, "glide arrives");
        check (rig.engine->countSoundingVoices() == 1, "legato uses one voice");
        rig.engine->noteOff (0, 60);
        rig.run (0.1);
        checkNear (rig.pitch(), 54.0, 0.1, "releasing glides back to the note still held");
        rig.engine->noteOff (0, 48);
        rig.run (0.5);
        check (rig.engine->countSoundingVoices() == 0, "releasing the last note ends the voice");
    }
    {
        auto rig = start (VoiceMode::mono, GlideMode::legato);
        rig.engine->noteOff (0, 48);
        rig.engine->noteOn (0, 60, 1.0f);
        rig.run (0.01);
        checkNear (rig.pitch(), 60.0, 0.001, "legato glide does not slide between separate notes");
    }
    {
        auto rig = start (VoiceMode::mono, GlideMode::always);
        rig.engine->noteOff (0, 48);
        rig.engine->noteOn (0, 60, 1.0f);
        rig.run (0.1);
        checkNear (rig.pitch(), 54.0, 0.1, "always glide does");
    }
    {
        auto rig = start (VoiceMode::poly, GlideMode::always);
        rig.engine->noteOn (0, 60, 1.0f);
        rig.engine->noteOn (0, 72, 1.0f);
        rig.run (0.1);
        checkNear (rig.pitch(), 60.0, 0.1, "every note of a chord glides from the previous note");
        check (rig.engine->countSoundingVoices() == 3, "poly glide keeps the other notes");
    }
    {
        auto rig = start (VoiceMode::mono, GlideMode::off);
        rig.engine->controller (0, 65, 127);
        rig.engine->controller (0, 5, 127); // 5 seconds
        rig.engine->noteOn (0, 58, 1.0f);
        rig.run (0.5);
        checkNear (rig.pitch(), 49.0, 0.05, "portamento controllers (CC 5 and 65)");
    }
    {
        // The slide itself must not click: compare the largest jump with a steady note.
        auto rig = start (VoiceMode::legato, GlideMode::legato);
        rig.settings.fade = 0.5f;
        rig.apply();
        rig.run (0.1);
        const auto largestJump = [] (const std::vector<float>& x)
        {
            float m = 0.0f;
            for (size_t i = 1; i < x.size(); ++i) m = std::max (m, std::abs (x[i] - x[i - 1]));
            return m;
        };
        const auto steady = largestJump (rig.run (0.2));
        rig.engine->noteOn (0, 50, 1.0f);
        check (largestJump (rig.run (0.2)) < steady * 1.6f, "legato slide has no clicks");
    }
}

static void testNotes()
{
    const auto hit = makeHit();
    {
        Rig rig (hit);
        for (const auto n : { 60, 64, 67 }) rig.engine->noteOn (0, n, 0.8f);
        const auto& chord = rig.run (1.0);
        check (amplitudeAt (chord, noteToHz (60)) > 0.002 && amplitudeAt (chord, noteToHz (64)) > 0.002
                && amplitudeAt (chord, noteToHz (67)) > 0.002, "chords");
        rig.engine->noteOff (0, 64);
        rig.run (0.5);
        check (rig.engine->countSoundingVoices() == 2, "note off ends only its note");
        rig.engine->allNotesOff();
        rig.run (0.5);
        check (rig.engine->countSoundingVoices() == 0 && rms (rig.run (0.1)) == 0.0, "all notes off leaves silence");
    }
    {
        Rig rig (hit);
        rig.engine->controller (0, 64, 127);
        rig.engine->noteOn (0, 60, 1.0f);
        rig.engine->noteOff (0, 60);
        rig.run (1.0);
        check (rig.engine->countSoundingVoices() == 1, "sustain pedal holds");
        rig.engine->controller (0, 64, 0);
        rig.run (0.5);
        check (rig.engine->countSoundingVoices() == 0, "releasing the pedal lets go");
    }
    {
        // Same note overlapping itself, as piano rolls allow.
        Rig rig (hit);
        rig.engine->noteOn (0, 60, 1.0f);
        rig.run (0.1);
        rig.engine->noteOn (0, 60, 1.0f);
        rig.engine->noteOff (0, 60);
        rig.run (0.5);
        check (rig.engine->countSoundingVoices() == 1, "the second of two overlapping equal notes survives");
        rig.engine->noteOff (0, 60);
        rig.run (0.5);
        check (rig.engine->countSoundingVoices() == 0, "and then ends");
    }
    {
        Rig rig (hit);
        for (int n = 30; n < 90; ++n) rig.engine->noteOn (0, n, 1.0f);
        rig.run (0.1);
        check (rig.engine->countSoundingVoices() == Engine::maxPolyphony, "polyphony limit");
    }
    {
        Rig loud (hit), quiet (hit);
        loud.settings.velocityAmount = quiet.settings.velocityAmount = 1.0f;
        loud.apply(); quiet.apply();
        loud.engine->noteOn (0, 60, 1.0f);
        quiet.engine->noteOn (0, 60, 0.5f);
        checkNear (rms (quiet.run (0.5)) / rms (loud.run (0.5)), 0.25, 0.01, "velocity");
    }
    {
        Rig rig (hit);
        rig.settings.mpe = true;
        rig.apply();
        rig.engine->noteOn (1, 60, 1.0f);
        rig.engine->noteOn (2, 60, 1.0f);
        rig.engine->pitchBend (2, 0.25); // 12 of the default 48 semitones
        rig.run (0.1);
        const auto& out = rig.run (1.0);
        checkNear (rig.pitch(), 72.0, 0.01, "MPE bends one note");
        checkNear (centsOff (out, noteToHz (60)), 0.0, 0.3, "and leaves the other one alone");
    }
}

static void testSound()
{
    {
        // One cycle of a sine, fitted to the note, must give a clean sine.
        const auto sine = makeSine (100.0, 1.0);
        Rig rig (sine);
        rig.settings.chopMode = ChopMode::fit;
        rig.settings.lengthMs = 10.0;
        rig.settings.fade = 0.0f;
        rig.apply();
        rig.engine->noteOn (0, 69, 1.0f);
        rig.run (0.2);
        const auto& out = rig.run (1.0);
        checkNear (amplitudeAt (out, 440.0), 1.0, 0.02, "fitted sine level");
        check (amplitudeAt (out, 880.0) < 0.001 && amplitudeAt (out, 1320.0) < 0.001, "fitted sine is clean");
    }
    {
        const auto hit = makeHit();

        for (const auto mode : { ChopMode::cut, ChopMode::overlap, ChopMode::fit })
        {
            Rig rig (hit);
            rig.settings.chopMode = mode;
            rig.settings.fade = 0.0f;
            rig.apply();
            rig.engine->noteOn (0, 90, 1.0f);
            rig.run (0.2);
            const auto db = aliasingDb (rig.run (1.0), noteToHz (90));
            std::printf ("       aliasing at 1480 Hz with hard edges, mode %d: %.1f dB\n", (int) mode, db);
            check (db < -30.0, "aliasing stays low");
        }
    }
    {
        const auto hit = makeHit();
        Rig forward (hit), backward (hit);
        backward.settings.reverse = true;
        backward.apply();
        forward.engine->noteOn (0, 60, 1.0f);
        backward.engine->noteOn (0, 60, 1.0f);
        const auto a = forward.run (0.2), b = backward.run (0.2);
        double difference = 0.0;
        for (size_t i = 0; i < a.size(); ++i) difference += std::abs (a[i] - b[i]);
        check (difference > 10.0 && rms (b) > 0.001, "reverse sounds, and is different");
    }
}

/** 1/16 at 137 BPM, held for a minute: the last hit must still be on the grid. */
static void testSync()
{
    // A single click, so that each repetition leaves one clear peak.
    std::vector<float> click (4800, 0.0f);
    click[0] = 1.0f;
    const SampleData sample (click.data(), click.data(), (int) click.size(), sampleRate);

    Rig rig (sample);
    const auto hz = 137.0 / 60.0 * 4.0;
    rig.settings.fixedFrequency = true;
    rig.settings.frequency = hz;
    rig.settings.fade = 0.0f;
    rig.apply(); // Without resetting the engine, like a tempo change just before a note.
    rig.engine->noteOn (0, 60, 1.0f);
    const auto& out = rig.run (60.0);
    const auto count = (int) (60.0 * hz);
    double worst = 0.0;

    for (int i = 0; i < count; ++i)
    {
        const auto expected = i / hz * sampleRate + rig.engine->getLatencySamples();
        const auto from = out.begin() + (int) std::max (0.0, expected - 100.0);
        const auto peak = std::max_element (from, std::min (from + 200, out.end()));
        worst = std::max (worst, std::abs ((double) (peak - out.begin()) - expected));
    }

    checkNear (worst, 0.0, 1.5, "synced hits stay on the grid for a minute (error in samples)");
}

/** Repetitions locked to the song: notes start anywhere, hits stay on the grid. */
static void testGrid()
{
    std::vector<float> click (4800, 0.0f);
    click[0] = 1.0f;
    const SampleData sample (click.data(), click.data(), (int) click.size(), sampleRate);
    const auto hz = 8.0; // One hit every 6000 samples.

    const auto play = [&] (Rig& rig, double songStart, int noteAt, int length)
    {
        std::vector<float> out;

        for (int done = 0; done < length; done += 480)
        {
            rig.engine->setGrid ((songStart + done) / sampleRate * hz);

            if (noteAt >= done && noteAt < done + 480)
            {
                const auto before = rig.run ((noteAt - done) / sampleRate);
                out.insert (out.end(), before.begin(), before.end());
                rig.engine->noteOn (0, 60, 1.0f);
                const auto after = rig.run ((done + 480 - noteAt) / sampleRate);
                out.insert (out.end(), after.begin(), after.end());
            }
            else
            {
                const auto block = rig.run (0.01);
                out.insert (out.end(), block.begin(), block.end());
            }
        }

        return out;
    };

    const auto findHits = [] (const std::vector<float>& x, int latency)
    {
        std::vector<int> hits;

        for (int i = 1; i + 1 < (int) x.size(); ++i)
            if (x[(size_t) i] > 0.4f && x[(size_t) i] >= x[(size_t) (i - 1)] && x[(size_t) i] > x[(size_t) (i + 1)])
                hits.push_back (i - latency);

        return hits;
    };

    const auto makeRig = [&]
    {
        Rig rig (sample);
        rig.settings.fixedFrequency = true;
        rig.settings.frequency = hz;
        rig.settings.fade = 0.0f;
        rig.settings.attack = 0.0;
        rig.apply();
        return rig;
    };

    {
        auto rig = makeRig();
        const auto hits = findHits (play (rig, 0.0, 1234, 48000), rig.engine->getLatencySamples());
        auto worst = 0;
        for (size_t i = 0; i < hits.size(); ++i) worst = std::max (worst, std::abs (hits[i] - 6000 * ((int) i + 1)));
        checkNear ((double) hits.size(), 7, 0, "a note off the grid plays only the hits on it");
        checkNear (worst, 0, 1, "locked hits are on the grid (error in samples)");
    }
    {
        // The song position jumps by a third of a repetition while the note is held.
        auto rig = makeRig();
        play (rig, 0.0, 0, 4800);
        const auto hits = findHits (play (rig, 14800.0, -1, 9600), rig.engine->getLatencySamples());
        check (hits.size() == 2 && std::abs (hits[0] - 3200) <= 1, "follows a jump of the song position");
    }
    {
        // Overlapping layers and fast rates must be as clean as without the lock.
        const auto sine = makeSine (100.0, 1.0);
        Rig rig (sine);
        rig.settings.fixedFrequency = true;
        rig.settings.frequency = 1024.0;
        rig.settings.chopMode = ChopMode::fit;
        rig.settings.lengthMs = 10.0;
        rig.settings.fade = 0.0f;
        rig.apply();
        rig.engine->noteOn (0, 60, 1.0f);
        std::vector<float> out;

        for (int i = 0; i < 100; ++i)
        {
            rig.engine->setGrid (i * 0.01 * 1024.0 + 5000.3);
            const auto block = rig.run (0.01);
            if (i >= 20) out.insert (out.end(), block.begin(), block.end());
        }

        checkNear (amplitudeAt (out, 1024.0), 1.0, 0.03, "locked at audio rate: level");
        check (amplitudeAt (out, 2048.0) < 0.002 && amplitudeAt (out, 924.0) < 0.002, "locked at audio rate: clean");
    }
}

/** Random events and settings: nothing may crash, blow up or hang. */
static void testAbuse()
{
    const auto hit = makeHit();
    const float two[2] { 0.5f, -0.5f };
    const SampleData tiny (two, two, 2, 44100.0);
    Rig rig (hit);
    std::mt19937 random (7);
    const auto pick = [&] (int n) { return (int) (random() % (unsigned) n); };
    const auto unit = [&] { return (double) random() / 4294967295.0; };
    float peak = 0.0f;
    bool finite = true;

    for (int i = 0; i < 20000; ++i)
    {
        const auto channel = pick (16);

        switch (pick (9))
        {
            case 0: case 1: rig.engine->noteOn (channel, pick (128), (float) unit()); break;
            case 2: case 3: rig.engine->noteOff (channel, pick (128)); break;
            case 4: rig.engine->pitchBend (channel, unit() * 2.0 - 1.0); break;
            case 5: rig.engine->controller (channel, pick (128), pick (128)); break;
            case 6: rig.engine->polyPressure (channel, pick (128), (float) unit()); break;
            case 7: rig.engine->setSample (pick (10) == 0 ? (pick (2) ? &tiny : nullptr) : &hit); break;
            default:
                rig.settings.chopMode = (ChopMode) pick (3);
                rig.settings.voiceMode = (VoiceMode) pick (3);
                rig.settings.glideMode = (GlideMode) pick (3);
                rig.settings.fixedFrequency = pick (2) == 0;
                rig.settings.frequency = 0.5 * std::pow (10000.0, unit());
                rig.settings.start = unit();
                rig.settings.lengthMs = 0.1 * std::pow (50000.0, unit());
                rig.settings.formant = unit() * 72.0 - 36.0;
                rig.settings.tune = unit() * 96.0 - 48.0;
                rig.settings.fade = pick (3) == 0 ? 0.0f : (float) unit();
                rig.settings.reverse = pick (2) == 0;
                rig.settings.mpe = pick (2) == 0;
                rig.settings.attack = pick (3) == 0 ? 0.0 : unit() * 0.1;
                rig.settings.release = pick (3) == 0 ? 0.0 : unit() * 0.1;
                rig.settings.sustain = unit();
                rig.apply();
        }

        if (pick (4) == 0)
            rig.engine->setGrid (pick (2) == 0 ? std::optional<double>() : std::optional<double> (unit() * 10000.0 - 100.0));

        rig.run (pick (200) / sampleRate);

        for (const auto v : rig.left)
        {
            finite = finite && std::isfinite (v);
            peak = std::max (peak, std::abs (v));
        }
    }

    check (finite, "random input never produces NaN or infinity");
    check (peak < 100.0f, "random input never blows up");
}

static void reportSpeed()
{
    const auto hit = makeHit();

    for (const auto mode : { ChopMode::cut, ChopMode::overlap })
    {
        Rig rig (hit);
        rig.settings.chopMode = mode;
        rig.settings.lengthMs = 200.0;
        rig.apply();
        for (int n = 0; n < Engine::maxPolyphony; ++n) rig.engine->noteOn (0, 60 + n, 1.0f);
        const auto before = std::chrono::steady_clock::now();
        rig.run (5.0);
        const std::chrono::duration<double> took = std::chrono::steady_clock::now() - before;
        std::printf ("       CPU with 16 notes, %s: %.1f %% of one core\n", mode == ChopMode::cut ? "cut" : "overlap (32 layers each)", took.count() / 5.0 * 100.0);
    }
}

/** Runs every group, or only the one named in the first argument. */
int main (int argc, char* argv[])
{
    const std::pair<const char*, void (*)()> groups[] {
        { "pitch", testPitch }, { "manual", testManualFrequency }, { "bend", testBendAndVibrato }, { "glide", testGlide },
        { "notes", testNotes }, { "sound", testSound }, { "sync", testSync }, { "grid", testGrid }, { "abuse", testAbuse }, { "speed", reportSpeed } };

    for (const auto& [name, run] : groups)
        if (argc < 2 || std::string_view (argv[1]) == name)
            run();

    std::printf ("\n%d failed\n", failures);
    return failures == 0 ? 0 : 1;
}
