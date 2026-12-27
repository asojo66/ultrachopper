#pragma once

#include "ChopOscillator.h"
#include "HalfBand.h"

#include <atomic>
#include <optional>
#include <tuple>
#include <utility>

namespace uc
{

inline double noteToHz (double note) noexcept  { return 440.0 * std::exp2 ((note - 69.0) / 12.0); }
inline double hzToNote (double hz) noexcept    { return 69.0 + 12.0 * std::log2 (hz / 440.0); }

enum class VoiceMode { poly, mono, legato };
enum class GlideMode { off, legato, always };

struct Settings
{
    // Repetition
    ChopMode chopMode = ChopMode::cut;
    bool fixedFrequency = false;   // Notes only trigger the sound, and do not set the repetition rate.
    double frequency = 110.0;      // Hz, used when fixedFrequency is on.
    double tune = 0.0;             // Semitones, used when it is off.

    // Window
    double start = 0.0;            // 0..1 of the sample.
    double lengthMs = 50.0;
    double formant = 0.0;          // Semitones: playback speed of the content, not the repetition.
    float fade = 0.05f;
    bool reverse = false;

    // Playing
    VoiceMode voiceMode = VoiceMode::poly;
    GlideMode glideMode = GlideMode::off;
    double glideSeconds = 0.08;
    double bendRange = 2.0;        // Semitones
    bool mpe = false;

    // Vibrato
    double vibratoRate = 5.5;      // Hz
    double vibratoDepth = 0.0;     // Cents
    double vibratoFadeIn = 0.0;    // Seconds
    double wheelDepth = 50.0;      // Cents added by the mod wheel or aftertouch at maximum.

    // Level
    double attack = 0.002, decay = 0.3, sustain = 1.0, release = 0.05; // Seconds, except sustain.
    float velocityAmount = 0.7f;
    float gain = 1.0f;
};

/** Turns MIDI-style events into chopped notes. Has no dependency on any plugin framework. */
class Engine
{
public:
    static constexpr int maxPolyphony = 16;

    void prepare (double outputRate) noexcept
    {
        // Working at twice the rate leaves room to filter out what the repetitions add above
        // the audible range. High output rates already have that room.
        oversampled = outputRate < 80000.0;
        sampleRate = outputRate * (oversampled ? 2.0 : 1.0);
        reset();
    }

    int getLatencySamples() const noexcept   { return oversampled ? (HalfBand::reach + 1) / 2 : 1; }

    /** Silences everything and puts the controllers back to their defaults. */
    void reset() noexcept
    {
        allSoundOff();

        for (auto& c : channels)
            c = {};

        glideTimeOverride = -1.0;
        glideSwitchOverride = -1;
        glideFromNote = -1;
        lastNote = glideSource = -1.0;
        lastNoteTime = -1.0e9;
        time = 0.0;
        smoothedGain = settings.gain;
        smoothedFixedNote = hzToNote (settings.frequency);
    }

    void setSettings (const Settings& s) noexcept
    {
        // Values sent over MIDI win until the corresponding knob is touched.
        if (s.glideSeconds != settings.glideSeconds)  glideTimeOverride = -1.0;
        if (s.glideMode != settings.glideMode)        glideSwitchOverride = -1;

        if (s.bendRange != settings.bendRange || s.mpe != settings.mpe)
            for (auto& c : channels)
                c.bendRange = -1.0;

        settings = s;
    }

    void setSample (const SampleData* s) noexcept   { sample = s; }

    /** Locks the repetitions to a position on a timeline, counted in repetitions, that is reached at
        the start of the next render(). Call it before every block, or with nothing to let each note
        start its own repetitions. Needs fixedFrequency; pitch bend and vibrato do nothing meanwhile.
    */
    void setGrid (std::optional<double> position) noexcept   { grid = position; }

    //==============================================================================
    // Channels are 0..15. Velocities and pressures are 0..1.

    void noteOn (int channel, int note, float velocity) noexcept
    {
        const auto previousTime = lastNoteTime;

        // Nothing is sounding, so there is no jump to hide, and synced repetitions start exactly on time.
        if (countSoundingVoices() == 0)
            smoothedFixedNote = hzToNote (settings.frequency);

        // Notes of one chord are glued together, so they all glide from what came before it.
        if (time - previousTime > chordSeconds)
            glideSource = lastNote;

        if (settings.voiceMode == VoiceMode::poly)
        {
            const auto overlapping = std::any_of (voices.begin(), voices.end(), [this] (const Voice& v)
            {
                return v.isSounding() && v.keyDown && time - v.startTime > chordSeconds;
            });

            startVoice (allocateVoice(), channel, note, velocity, glideStart (overlapping));
        }
        else
        {
            const auto overlapping = heldCount > 0;
            removeHeld (channel, note);

            if (heldCount == (int) held.size())
                removeHeld (held[0].channel, held[0].note);

            held[(size_t) heldCount++] = { channel, note, velocity };

            auto* v = findMonoVoice();
            const auto from = glideStart (overlapping);

            if (v == nullptr)
                startVoice (allocateVoice(), channel, note, velocity, from);
            else
                moveVoice (*v, channel, note, velocity, from, ! (overlapping && settings.voiceMode == VoiceMode::legato));
        }

        lastNote = note;
        lastNoteTime = time;
        glideFromNote = -1;
    }

    void noteOff (int channel, int note) noexcept
    {
        const auto wasTop = heldCount > 0 && held[(size_t) (heldCount - 1)].note == note
                                          && held[(size_t) (heldCount - 1)].channel == channel;
        removeHeld (channel, note);

        if (wasTop && heldCount > 0 && ! isPedalDown (channel))
        {
            if (auto* v = findMonoVoice())
            {
                const auto& back = held[(size_t) (heldCount - 1)];
                moveVoice (*v, back.channel, back.note, back.velocity, glideStart (true, v->pitch), false);
                lastNote = back.note;
                return;
            }
        }

        // The oldest one, in case the same note is overlapping itself.
        Voice* match = nullptr;

        for (auto& v : voices)
            if (v.isSounding() && v.keyDown && v.note == note && v.channel == channel
                 && (match == nullptr || v.startTime < match->startTime))
                match = &v;

        if (match != nullptr)
        {
            match->keyDown = false;

            if (! isPedalDown (channel))
                match->stage = Stage::release;
        }
    }

    /** -1..1 */
    void pitchBend (int channel, double amount) noexcept          { channels[(size_t) channel].bend = amount; }
    void channelPressure (int channel, float amount) noexcept     { channels[(size_t) channel].pressure = amount; }

    void polyPressure (int channel, int note, float amount) noexcept
    {
        for (auto& v : voices)
            if (v.isSounding() && v.note == note && v.channel == channel)
                v.pressure = amount;
    }

    void controller (int channel, int number, int value) noexcept
    {
        auto& c = channels[(size_t) channel];
        const auto unit = (float) value / 127.0f;

        switch (number)
        {
            case 1:    c.modWheel = unit; break;
            case 5:    glideTimeOverride = 5.0 * unit * unit; break;
            case 7:    c.volume = unit; break;
            case 10:   c.pan = std::clamp ((float) (value - 64) / 63.0f, -1.0f, 1.0f); break;
            case 11:   c.expression = unit; break;
            case 64:   setPedal (channel, value >= 64); break;
            case 65:   glideSwitchOverride = value >= 64 ? 1 : 0; break;
            case 74:   c.slide = ((float) value - 64.0f) / 64.0f; break;
            case 84:   glideFromNote = value; break;

            // Registered parameter 0 is the pitch bend range.
            case 98: case 99:  c.rpn = -1; break;
            case 100:  c.rpn = (std::max (c.rpn, 0) & 0x3f80) | value; break;
            case 101:  c.rpn = (std::max (c.rpn, 0) & 0x7f) | (value << 7); break;
            case 6:    if (c.rpn == 0) setBendRange (channel, value); break;

            case 120:  allSoundOff(); break;
            case 121:
                c.bend = 0.0;
                c.modWheel = c.pressure = c.slide = 0.0f;
                c.expression = 1.0f;
                c.rpn = -1;
                glideTimeOverride = -1.0;
                glideSwitchOverride = -1;
                setPedal (channel, false);
                break;
            case 123: case 124: case 125: case 126: case 127:
                allNotesOff();
                break;
            default: break;
        }
    }

    void allNotesOff() noexcept
    {
        heldCount = 0;

        for (auto& v : voices)
        {
            v.keyDown = false;

            if (v.isSounding() && ! isPedalDown (v.channel))
                v.stage = Stage::release;
        }
    }

    void allSoundOff() noexcept
    {
        heldCount = 0;

        for (auto& v : voices)
            v = {};

        for (auto& d : decimators)
            d.reset();
    }

    //==============================================================================
    /** Adds the output to 'left' and 'right'. */
    void render (float* left, float* right, int numSamples) noexcept
    {
        for (int done = 0; done < numSamples;)
        {
            const auto n = std::min (outputBlock, numSamples - done);

            if (oversampled)
            {
                auto* fastLeft = decimators[0].getInput();
                auto* fastRight = decimators[1].getInput();
                std::fill_n (fastLeft, 2 * n, 0.0f);
                std::fill_n (fastRight, 2 * n, 0.0f);
                renderBlock (fastLeft, fastRight, 2 * n);
                decimators[0].process (left + done, n);
                decimators[1].process (right + done, n);
            }
            else
            {
                renderBlock (left + done, right + done, n);
            }

            done += n;
        }
    }

    int countSoundingVoices() const noexcept
    {
        return (int) std::count_if (voices.begin(), voices.end(), [] (const Voice& v) { return v.isSounding(); });
    }

    /** Repetitions per second of the newest voice, or 0 when silent. Can be read from any thread. */
    float getCurrentFrequency() const noexcept   { return currentFrequency.load (std::memory_order_relaxed); }

private:
    enum class Stage { idle, attack, decay, release };

    static constexpr int outputBlock = 16; // Pitch and controllers are updated once per block.
    static constexpr double chordSeconds = 0.015;
    static constexpr double stealSeconds = 0.004;
    static constexpr double silence = 1.0e-4;
    static constexpr double twoPi = 6.283185307179586;

    struct Channel
    {
        double bend = 0.0, bendRange = -1.0; // A negative range means "use the setting".
        float modWheel = 0.0f, pressure = 0.0f, slide = 0.0f;
        float volume = 1.0f, expression = 1.0f, pan = 0.0f;
        bool pedal = false;
        int rpn = -1;
    };

    struct HeldNote { int channel = 0, note = 0; float velocity = 0.0f; };

    struct Voice
    {
        Stage stage = Stage::idle;
        int channel = 0, note = 0;
        bool keyDown = false, stealing = false;
        float velocity = 0.0f, pressure = 0.0f;
        double startTime = 0.0, age = 0.0;      // Seconds

        double pitch = 0.0, target = 0.0, glidePerSecond = 0.0; // Semitones
        double bend = 0.0, vibratoPhase = 0.0, vibratoDepth = 0.0;
        double increment = 0.0;                 // Repetitions per sample at the end of the last block.

        double level = 0.0, stealGain = 1.0;
        float gainLeft = 0.0f, gainRight = 0.0f;
        ChopOscillator::Frame dcIn {}, dcOut {};
        ChopOscillator oscillator;

        bool isSounding() const noexcept { return stage != Stage::idle && ! stealing; }
    };

    //==============================================================================
    bool isPedalDown (int channel) const noexcept
    {
        return channels[(size_t) channel].pedal || (settings.mpe && channels[0].pedal);
    }

    void setPedal (int channel, bool down) noexcept
    {
        channels[(size_t) channel].pedal = down;

        for (auto& v : voices)
            if (v.isSounding() && ! v.keyDown && ! isPedalDown (v.channel))
                v.stage = Stage::release;
    }

    void setBendRange (int channel, double semitones) noexcept
    {
        // In MPE all the note channels share one range.
        if (settings.mpe && channel != 0)
            for (size_t i = 1; i < channels.size(); ++i)
                channels[i].bendRange = semitones;
        else
            channels[(size_t) channel].bendRange = semitones;
    }

    void removeHeld (int channel, int note) noexcept
    {
        const auto end = std::remove_if (held.begin(), held.begin() + heldCount, [=] (const HeldNote& h)
        {
            return h.channel == channel && h.note == note;
        });

        heldCount = (int) (end - held.begin());
    }

    double getGlideSeconds() const noexcept
    {
        return glideTimeOverride >= 0.0 ? glideTimeOverride : settings.glideSeconds;
    }

    /** The pitch a new note should slide from, or a negative number for no slide. */
    double glideStart (bool overlapping, double source = -1.0) const noexcept
    {
        if (glideFromNote >= 0)
            return glideFromNote;

        const auto mode = glideSwitchOverride < 0 ? settings.glideMode
                                                  : (glideSwitchOverride > 0 ? GlideMode::always : GlideMode::off);

        if (mode == GlideMode::off || (mode == GlideMode::legato && ! overlapping))
            return -1.0;

        return source >= 0.0 ? source : glideSource;
    }

    static void setPitch (Voice& v, int note, double from, double seconds) noexcept
    {
        const auto glides = from >= 0.0 && seconds > 0.0;
        v.target = note;
        v.pitch = glides ? from : note;
        v.glidePerSecond = glides ? (v.target - v.pitch) / seconds : 0.0;
    }

    Voice* findMonoVoice() noexcept
    {
        if (settings.voiceMode == VoiceMode::poly)
            return nullptr;

        Voice* newest = nullptr;

        for (auto& v : voices)
            if (v.isSounding() && (newest == nullptr || v.startTime > newest->startTime))
                newest = &v;

        return newest;
    }

    Voice& allocateVoice() noexcept
    {
        // Over the limit: quickly fade out a released voice or, failing that, the oldest one.
        if (countSoundingVoices() >= maxPolyphony)
        {
            Voice* victim = nullptr;

            for (auto& v : voices)
            {
                if (! v.isSounding())
                    continue;

                const auto released = v.stage == Stage::release;

                if (victim == nullptr
                     || std::pair (! released, v.startTime) < std::pair (victim->stage != Stage::release, victim->startTime))
                    victim = &v;
            }

            victim->stealing = true;
        }

        auto* quietest = &voices[0];

        for (auto& v : voices)
        {
            if (v.stage == Stage::idle)
                return v;

            if (v.stealing && (! quietest->stealing || v.stealGain < quietest->stealGain))
                quietest = &v;
        }

        return *quietest;
    }

    void startVoice (Voice& v, int channel, int note, float velocity, double glideFrom) noexcept
    {
        v = {};
        v.stage = Stage::attack;
        v.channel = channel;
        v.note = note;
        v.velocity = velocity;
        v.keyDown = true;
        v.startTime = time;
        v.bend = getBend (channel);
        v.oscillator.restart();

        if (isLocked())
            v.oscillator.jumpTo (*grid - std::floor (*grid));

        setPitch (v, note, glideFrom, getGlideSeconds());
        v.increment = getIncrement (v, 0.0);
        std::tie (v.gainLeft, v.gainRight) = getGains (v);
    }

    void moveVoice (Voice& v, int channel, int note, float velocity, double glideFrom, bool retrigger) noexcept
    {
        // Starting from where the voice is now keeps interrupted slides continuous.
        setPitch (v, note, glideFrom >= 0.0 && glideFromNote < 0 ? v.pitch : glideFrom, getGlideSeconds());
        v.channel = channel;
        v.note = note;
        v.keyDown = true;
        v.startTime = time;

        if (retrigger)
        {
            v.stage = Stage::attack;
            v.velocity = velocity;
            v.age = 0.0;
        }
    }

    //==============================================================================
    double getBend (int channel) const noexcept
    {
        const auto bendOf = [this] (const Channel& c, double defaultRange)
        {
            return c.bend * (c.bendRange >= 0.0 ? c.bendRange : defaultRange);
        };

        if (settings.mpe && channel != 0)
            return bendOf (channels[(size_t) channel], 48.0) + bendOf (channels[0], settings.bendRange);

        return bendOf (channels[(size_t) channel], settings.bendRange);
    }

    bool isLocked() const noexcept { return grid.has_value() && settings.fixedFrequency; }

    double getIncrement (const Voice& v, double vibratoSemitones) const noexcept
    {
        const auto base = settings.fixedFrequency ? smoothedFixedNote : v.pitch + settings.tune;
        return std::clamp (noteToHz (base + v.bend + vibratoSemitones) / sampleRate, 1.0e-7, 0.45);
    }

    std::pair<float, float> getGains (const Voice& v) const noexcept
    {
        const auto& c = channels[(size_t) v.channel];
        const auto velocity = 1.0f + settings.velocityAmount * (v.velocity * v.velocity - 1.0f);
        const auto gain = velocity * c.volume * c.expression;
        return { gain * std::min (1.0f, 1.0f - c.pan), gain * std::min (1.0f, 1.0f + c.pan) };
    }

    void renderBlock (float* left, float* right, int n) noexcept
    {
        const auto seconds = n / sampleRate;
        const auto smoothing = 1.0 - std::exp (-seconds / 0.005);

        const auto gainStart = smoothedGain;
        smoothedGain += (settings.gain - smoothedGain) * (float) smoothing;
        const auto gainStep = (smoothedGain - gainStart) / (float) n;

        smoothedFixedNote += (hzToNote (settings.frequency) - smoothedFixedNote) * smoothing;

        ChopSettings chop;

        if (sample != nullptr)
        {
            const auto total = (double) sample->getLength();
            chop.mode = settings.chopMode;
            chop.start = std::clamp (settings.start * total, 0.0, std::max (0.0, total - 2.0));
            chop.length = std::clamp (settings.lengthMs * 0.001 * sample->getSampleRate(), 2.0, std::max (2.0, total - chop.start));
            chop.speed = sample->getSampleRate() / sampleRate * std::exp2 (settings.formant / 12.0);
            chop.fade = settings.fade;
            chop.reverse = settings.reverse;
        }

        const auto baseSpeed = chop.speed;
        const Voice* newest = nullptr;

        for (auto& v : voices)
        {
            if (v.stage == Stage::idle)
                continue;

            if (settings.mpe)
                chop.speed = baseSpeed * std::exp2 (channels[(size_t) v.channel].slide);

            renderVoice (v, chop, left, right, n, gainStart, gainStep, smoothing);

            if (v.isSounding() && (newest == nullptr || v.startTime >= newest->startTime))
                newest = &v;
        }

        currentFrequency.store (newest != nullptr ? (float) (isLocked() ? settings.frequency : newest->increment * sampleRate) : 0.0f,
                                std::memory_order_relaxed);
        time += seconds;

        if (grid)
            *grid += settings.frequency * seconds;
    }

    void renderVoice (Voice& v, const ChopSettings& chop, float* left, float* right, int n,
                      float gain, float gainStep, double smoothing) noexcept
    {
        const auto seconds = n / sampleRate;

        // Pitch: everything is evaluated once per block and interpolated in between.
        if (v.glidePerSecond != 0.0)
        {
            v.pitch += v.glidePerSecond * seconds;

            if ((v.target - v.pitch) * v.glidePerSecond <= 0.0)
            {
                v.pitch = v.target;
                v.glidePerSecond = 0.0;
            }
        }

        v.bend += (getBend (v.channel) - v.bend) * smoothing;
        v.age += seconds;
        v.vibratoPhase = std::fmod (v.vibratoPhase + settings.vibratoRate * seconds, 1.0);

        const auto& c = channels[(size_t) v.channel];
        const auto& master = channels[settings.mpe ? 0 : (size_t) v.channel];
        const auto wheel = std::max ({ c.modWheel, c.pressure, v.pressure, master.modWheel, master.pressure });
        const auto fadeIn = settings.vibratoFadeIn > 0.0 ? std::min (1.0, v.age / settings.vibratoFadeIn) : 1.0;
        const auto depth = settings.vibratoDepth * fadeIn + settings.wheelDepth * wheel;
        v.vibratoDepth += (depth * 0.01 - v.vibratoDepth) * smoothing;

        auto increment = getIncrement (v, v.vibratoDepth * std::sin (twoPi * v.vibratoPhase));

        if (isLocked())
        {
            const auto difference = *grid - v.oscillator.getPhase();
            const auto error = difference - std::round (difference);
            v.increment = increment = std::min (settings.frequency / sampleRate, 0.45);

            // Hosts drift slightly when the tempo changes. Anything bigger is a jump of the song position.
            if (std::abs (error) < settings.frequency * 0.001)
                v.increment = increment = std::clamp (increment + error / n, -0.45, 0.45);
            else
                v.oscillator.jumpTo (*grid - std::floor (*grid));
        }

        const auto incrementStep = (increment - v.increment) / n;

        const auto gains = getGains (v);
        const auto leftStep  = (gains.first  - v.gainLeft)  * (float) smoothing / (float) n;
        const auto rightStep = (gains.second - v.gainRight) * (float) smoothing / (float) n;

        // Level
        const auto rate = [this] (double s) { return 1.0 / (std::max (s, 0.0005) * sampleRate); };
        const auto attackStep = rate (settings.attack);
        const auto decayFactor = std::exp (-5.0 * rate (settings.decay));
        const auto releaseFactor = std::exp (-6.9 * rate (settings.release));
        const auto stealStep = rate (stealSeconds);
        const auto dcFactor = (float) std::exp (-twoPi * 12.0 / sampleRate);

        for (int i = 0; i < n; ++i)
        {
            v.increment += incrementStep;
            v.gainLeft += leftStep;
            v.gainRight += rightStep;
            gain += gainStep;

            switch (v.stage)
            {
                case Stage::attack:
                    v.level += attackStep;

                    if (v.level >= 1.0)
                    {
                        v.level = 1.0;
                        v.stage = Stage::decay;
                    }
                    break;

                case Stage::decay:
                    v.level = settings.sustain + (v.level - settings.sustain) * decayFactor;
                    break;

                case Stage::release:
                    v.level *= releaseFactor;

                    if (v.level < silence)
                    {
                        v.stage = Stage::idle;
                        return;
                    }
                    break;

                case Stage::idle:
                    return;
            }

            if (v.stealing && (v.stealGain -= stealStep) <= 0.0)
            {
                v.stage = Stage::idle;
                return;
            }

            if (sample == nullptr)
                continue;

            auto out = v.oscillator.process (*sample, chop, v.increment);

            // A short window rarely averages to zero, and that offset would thump on every note.
            for (size_t ch = 0; ch < 2; ++ch)
            {
                const auto in = out[ch];
                out[ch] = v.dcOut[ch] = in - v.dcIn[ch] + dcFactor * v.dcOut[ch];
                v.dcIn[ch] = in;
            }

            const auto level = (float) (v.level * v.stealGain) * gain;
            left[i]  += out[0] * level * v.gainLeft;
            right[i] += out[1] * level * v.gainRight;
        }
    }

    //==============================================================================
    Settings settings;
    const SampleData* sample = nullptr;
    double sampleRate = 44100.0; // The internal one.
    double time = 0.0;
    bool oversampled = false;
    std::array<Decimator<outputBlock>, 2> decimators;

    std::array<Voice, maxPolyphony + 8> voices;
    std::array<Channel, 16> channels;
    std::array<HeldNote, 32> held; // Mono modes: the keys being held, newest last.
    int heldCount = 0;

    double lastNote = -1.0, lastNoteTime = -1.0e9, glideSource = -1.0;
    double glideTimeOverride = -1.0;
    int glideSwitchOverride = -1, glideFromNote = -1;

    float smoothedGain = 1.0f;
    double smoothedFixedNote = 45.0;
    std::optional<double> grid; // Advances with every block.
    std::atomic<float> currentFrequency { 0.0f };
};

} // namespace uc
