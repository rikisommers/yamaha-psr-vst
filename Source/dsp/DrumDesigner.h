// Sixteen independent drum pads, any of which can be left out of the kit. Each picks one of three sources and has its own pitch sweep,
// filter, LFOs, aliasing with an envelope on its mix, and level:  source -> velocity -> VoiceShaper -> amp envelope -> pan.
// Pads can be grouped: a group is played, tuned and processed as if it were one pad, through a MixBus of its own.
// The mix of all pads then goes through one more crusher, filter and set of LFOs, so they can distort together.
// As a kit each pad has its own note; as a keyboard the whole kit is one instrument, played at any pitch.
#pragma once
#include "AnalogDrumEngine.h"
#include "FmChips.h"
#include "VoiceShaper.h"
#include "Ym2163.h"

namespace psr
{
struct PadParams
{
    enum Engine { analog, fm, digital };
    int engine = analog;
    float tune = 60.0f;                                         // Hz; sweep and vibrato are in shape

    // Analog: a pinged resonator plus gated shift-register noise
    float toneLevel = 1.0f, toneMs = 150.0f, click = 0.3f;
    float noiseLevel = 0.0f, noiseMs = 80.0f, noiseTone = 2500.0f, noiseClock = 25000.0f;
    int bursts = 1;                                             // extra noise hits, for claps

    // FM: one YM2413 rhythm voice. Only the two-operator type uses mod and feedback.
    enum FmType { twoOp, fmSnare, fmTom, fmCymbal, fmHat };
    int fmType = twoOp, feedback = 7;
    FmDrumOperator op { 1, 15, 8, 6, 13, 0, false }, mod { 1, 13, 15, 6, 10, 24, true };

    // Digital: one YM2163 rhythm voice
    enum ChipType { square, chipSnare, chipNoise };
    int chipType = square, dacBits = 7;
    float chipMs = 200.0f;

    float attackMs = 0.0f, holdMs = 0.0f, decayMs = maxDecayMs;     // amp envelope on top of the source's own
    static constexpr float maxDecayMs = 5000.0f;                    // = off
    float releaseMs = maxDecayMs;                                   // once the key is let go; off: the sound doesn't notice
    float velocity = 1.0f, pan = 0.0f;
    int note = 36, choke = 0;                                       // choke group, 0 = none
    int group = 0;                                                  // 1-4, 0 = none; a grouped pad follows the group's note and choke
    bool on = true;                                                 // in the kit
    ShapeParams shape = startingShape();
    static ShapeParams startingShape() { ShapeParams s; for (auto& o : s.aliasLfos) o.on = false; return s; }

    // What LFO 2 and up can move on each engine.
    enum AnalogTarget { toneTarget, toneDecayTarget, clickTarget, noiseTarget, noiseDecayTarget, noiseToneTarget, noiseClockTarget };
    enum FmTarget { opMult, opAttack, opDecay, opSustain, opRelease, modLevel, modMult, modAttack, modDecay, modSustain, modRelease, feedbackTarget };
    enum DigitalTarget { chipDecayTarget, dacBitsTarget };
    enum PlaceTarget { levelTarget, panTarget, sweepTarget, sweepTimeTarget, attackTarget, holdTarget, decayTarget, releaseTarget };     // on any engine
    bool moves (Engine e, int target) const
    {
        if (engine == e) for (auto& o : shape.aliasLfos) if (o.on && o.module == ShapeParams::AliasLfo::source && o.sourceTarget[(size_t) e] == target) return true;
        return false;
    }
    void movePlace (int target, float change)
    {
        switch (target)
        {
            case levelTarget:     knob::add (shape.level, change, -48.0f, 12.0f); break;
            case panTarget:       knob::add (pan, change, -1.0f, 1.0f); break;
            case sweepTarget:     knob::add (shape.pitchEnv, change, -48.0f, 48.0f); break;
            case sweepTimeTarget: knob::octaves (shape.pitchEnvMs, 10.0f * change, 2.0f, 2000.0f); break;
            case attackTarget:    knob::add (attackMs, change, 0.0f, 1000.0f); break;
            case holdTarget:      knob::add (holdMs, change, 0.0f, 1000.0f); break;
            case decayTarget:     knob::octaves (decayMs, 10.0f * change, 5.0f, maxDecayMs); break;
            case releaseTarget:   knob::octaves (releaseMs, 10.0f * change, 5.0f, maxDecayMs); break;
            default: break;
        }
    }
    // 'change' is a share of the knob's range, upwards on the panel; 1 is ten octaves for times and frequencies.
    void move (int target, float change)
    {
        const auto add = [change] (float& x, float lo, float hi) { knob::add (x, change, lo, hi); };
        const auto scale = [change] (float& x, float lo, float hi) { knob::octaves (x, 10.0f * change, lo, hi); };
        const auto step = [] (int& x, float by, int lo, int hi) { knob::step (x, by, lo, hi); };
        if (engine == analog)
            switch (target)
            {
                case toneTarget:       add (toneLevel, 0.0f, 1.5f); break;
                case toneDecayTarget:  scale (toneMs, 3.0f, 3000.0f); break;
                case clickTarget:      add (click, 0.0f, 1.0f); break;
                case noiseTarget:      add (noiseLevel, 0.0f, 1.5f); break;
                case noiseDecayTarget: scale (noiseMs, 3.0f, 3000.0f); break;
                case noiseToneTarget:  scale (noiseTone, 100.0f, 14000.0f); break;
                case noiseClockTarget: scale (noiseClock, 500.0f, 40000.0f); break;
                default: break;
            }
        else if (engine == digital)
        {
            if (target == chipDecayTarget) scale (chipMs, 5.0f, 3000.0f); else step (dacBits, change, 2, 7);
        }
        else if (target == feedbackTarget) step (feedback, change, 0, 7);
        else if (target == modLevel)       step (mod.level, -change, 0, 63);
        else
        {
            auto& o = target >= modMult ? mod : op;
            switch (target >= modMult ? target - modMult : target)              // the chip's rates and attenuations run the other way
            {
                case opMult:    step (o.mult, change, 0, 15); break;
                case opAttack:  knob::attack (o.attack, change, 15); break;
                case opDecay:   step (o.decay, -change, 0, 15); break;
                case opSustain: step (o.sustainLevel, -change, 0, 15); break;
                case opRelease: step (o.release, -change, 1, 15); break;
                default: break;
            }
        }
    }
};

class DrumPad
{
public:
    // How far the key that was played moves the sound. The last two are in octaves.
    struct Key { int note = -1; float semitones = 0.0f, noise = 0.0f, filter = 0.0f; };     // note: the one to wait for letting go of, or -1

    void prepare (double sampleRate)
    {
        rate = (float) sampleRate;
        shaper.prepare (sampleRate);
        reset();
    }

    void reset() { clear(); modulation.reset(); rested = 0; }

    // While the pad is silent its free-running LFOs go on, a step at a time.
    void rest (const PadParams& p, int numSamples)
    {
        if (std::none_of (p.shape.aliasLfos.begin(), p.shape.aliasLfos.end(), [] (auto& o) { return o.on; })) { rested = 0; return; }
        for (rested += numSamples; rested >= 1024; rested -= 1024) { modulation.apply (p.shape, 1024000.0f / rate); live.showLfos (modulation); }
    }

    void clear()
    {
        tone = {};
        noiseVca = {};
        burstsLeft = 0;
        fmCore.reset();
        chip.reset();
        fmOutput.reset();
        chipOutput.reset();
        shaper.reset();
        awake = stale = false;
        live.sleep();
        amp = 0.0f;
        fade = 1.0f;
        fadeStep = 0.0f;
    }

    bool isAwake() const { return awake; }
    void choke() { fadeStep = 1000.0f / (5.0f * rate); }        // 5 ms

    // The same for the group the pad is in, which can change while it sounds.
    void shift (const Key& by) { group = by; }

    void noteOff (int note) { if (awake && key.note == note) { key.note = -1; letGo = true; } }
    void allNotesOff() { noteOff (key.note); }

    void hit (const PadParams& p, float midiVelocity, const Key& played)
    {
        key = played;
        letGo = false;
        if (stale) clear();                                     // it was cut off mid-sound
        const float v = 1.0f - p.velocity * (1.0f - midiVelocity);
        gain = v * v;
        fmOutput.rejoin (p.shape);
        chipOutput.rejoin (p.shape);
        if (! awake && rested > 0) modulation.apply (p.shape, 1000.0f * (float) rested / rate);
        rested = 0;
        modulation.noteOn (p.shape, ! awake);
        awake = true;
        age = quiet = 0;
        fade = 1.0f;
        fadeStep = 0.0f;
        stage = attack;

        shaper.noteOn (0, 69.0f + 12.0f * std::log2 (p.tune / 440.0f) + key.semitones, v, p.shape);
        // A level that an LFO moves is applied afterwards, so that it can rise from nothing.
        toneFollows = p.moves (PadParams::analog, PadParams::toneTarget);
        noiseFollows = p.moves (PadParams::analog, PadParams::noiseTarget);
        control (p);
        if (moved.attackMs < 0.1f) amp = 1.0f;
        holdLeft = moved.holdMs * 0.001f * rate;
        toneGain = toneTo;
        noiseGain = noiseTo;
        hitNoise = noiseFollows ? 1.0f : p.noiseLevel;
        untilControl = VoiceShaper<1>::controlBlock;

        switch (p.engine)
        {
            case PadParams::analog:
                tone.trigger (rate, hz, hz, toneFollows ? 1.0f : p.toneLevel);
                burstsLeft = p.bursts - 1;
                untilBurst = burstGap();
                noiseVca.trigger (hitNoise, burstsLeft > 0 ? burstMs : moved.noiseMs);
                break;
            case PadParams::fm:
            {
                static constexpr Drum drums[] = { Drum::kick, Drum::snare, Drum::tomMid, Drum::cymbal, Drum::hatClosed };
                fmVoice = std::max (0, fmCore.trigger (drums[p.fmType], 1.0f));
                if (fmOutput.runsClean()) fmClean.trigger (drums[p.fmType], 1.0f);
                break;
            }
            case PadParams::digital:
            {
                static constexpr int bits[] = { 0x01, 0x04, 0x08 };
                chip.write (0x90, bits[p.chipType]);
                if (chipOutput.runsClean()) chipClean.write (0x90, bits[p.chipType]);
                break;
            }
        }
    }

    // Adds to left and right.
    void render (const PadParams& p, float* left, float* right, int numSamples)
    {
        for (int i = 0; i < numSamples && awake; ++i)
        {
            if (--untilControl <= 0)
            {
                control (p);
                untilControl = VoiceShaper<1>::controlBlock;
            }
            float wet, dry, l = 0.0f, r = 0.0f;
            source (p, wet, dry);
            wet *= gain;
            dry *= gain;
            const float level = std::max ({ std::abs (wet), std::abs (dry), toneFollows || noiseFollows ? unmoved * gain : 0.0f });
            shaper.process (&wet, &dry, l, r);
            advanceAmp();
            l *= amp * fade;
            left[i] += l * panLeft;
            right[i] += l * panRight;

            // Sleep once nothing is left. The first seconds don't count: slow attacks start silent.
            ++age;
            quiet = level < 1e-4f && std::abs (l) < 1e-4f ? quiet + 1 : 0;
            if ((float) age > 3.0f * rate && (float) quiet > 0.2f * rate) awake = false;
            if (fade <= 0.0f || (stage >= decay && amp < 1e-5f)) { awake = false; stale = true; }
        }
        if (! awake) live.sleep();
    }

private:
    static constexpr float burstMs = 7.0f;
    int burstGap() const { return (int) (0.011f * rate); }

    void control (const PadParams& knobs)
    {
        moved = knobs;
        moved.shape = modulation.apply (knobs.shape, 1000.0f * VoiceShaper<1>::controlBlock / rate);
        for (auto& x : modulation.ops)
        {
            if (x.op < 0) continue;
            const auto& o = knobs.shape.aliasLfos[(size_t) x.target];
            if (o.module == ShapeParams::AliasLfo::place) moved.movePlace (o.placeTarget, x.change); else moved.move (o.sourceTarget[(size_t) knobs.engine], x.change);
        }
        if (group.semitones != 0.0f) moved.shape.pitchMoved += group.semitones;
        const float noiseShift = key.noise + group.noise, cutoffShift = key.filter + group.filter;
        if (noiseShift != 0.0f)
        {
            const float ratio = std::exp2 (noiseShift);
            moved.noiseTone = std::clamp (moved.noiseTone * ratio, 20.0f, 14000.0f);
            moved.noiseClock *= ratio;
        }
        if (cutoffShift != 0.0f) moved.shape.cutoff *= std::exp2 (cutoffShift);
        if (letGo && stage != release && moved.releaseMs < PadParams::maxDecayMs) stage = release;
        const auto& p = moved;
        shaper.control (p.shape);
        live.show (shaper, modulation, p.shape);
        hz = std::clamp (440.0f * std::exp2 ((shaper.pitch (0) - 69.0f) / 12.0f), 8.0f, 12000.0f);
        const double clock = ChipOutput<1>::clockRatio (p.shape);
        switch (p.engine)
        {
            case PadParams::analog:
                tone.setup (rate, 1.0f, p.toneMs);
                tone.retune (hz);
                noiseVca.setup (rate, p.noiseTone);
                noiseStep = std::min (1.0f, p.noiseClock / rate);
                toneTo = toneFollows ? p.toneLevel : 1.0f;
                noiseTo = noiseFollows ? p.noiseLevel : 1.0f;
                if (burstsLeft == 0 && p.noiseMs != knobs.noiseMs) noiseVca.coeff = AnalogDrumEngine::decayCoeff (rate, p.noiseMs);
                break;

            case PadParams::fm:
            {
                // The three rhythm channels keep their usual ratios (hat and cymbal mix two of them),
                // moved together so that the chosen drum's own channel runs at hz.
                static constexpr float base[] = { 98.5f, 127.4f, 42.5f, 42.5f, 127.4f };
                fmParams.kickTune = fmParams.snareTune = fmParams.tomTune = 12.0f * std::log2 (hz / base[p.fmType]);
                FmDrumOperator* ops[] = { &fmParams.kick, &fmParams.snare, &fmParams.tom, &fmParams.cymbal, &fmParams.hat };
                *ops[p.fmType] = p.op;
                fmParams.kickMod = p.mod;
                fmParams.kickFeedback = p.feedback;
                fmCore.setClock (clock);
                fmCore.setParams (fmParams);
                if (fmOutput.configure (FmDrumCore::nativeRate, rate, p.shape)) { fmClean.reset(); fmClean.setClock (1.0); }
                if (fmOutput.runsClean()) fmClean.setParams (fmParams);
                break;
            }

            case PadParams::digital:
            {
                Ym2163::RhythmVoicing v;
                v.kickHz = v.snareHz = (float) (hz / clock);
                v.kickMs = v.snareMs = v.openMs = p.chipMs;
                chip.setRhythmVoicing (v);
                chip.setRhythmPitch (v.kickHz);
                chip.setDacBits (p.dacBits);
                chip.setNoiseRate (std::exp2 (noiseShift));
                if (chipOutput.configure (Ym2163::nativeRate, rate, p.shape)) chipClean.reset();
                if (! chipOutput.runsClean()) break;
                v.kickHz = v.snareHz = hz;
                chipClean.setRhythmVoicing (v);
                chipClean.setRhythmPitch (hz);
                chipClean.setDacBits (p.dacBits);
                chipClean.setNoiseRate (std::exp2 (noiseShift));
                break;
            }
        }

        attackStep = 1000.0f / (rate * std::max (0.1f, p.attackMs));
        decayCoeff = p.decayMs >= PadParams::maxDecayMs ? 1.0f : std::exp (-4000.0f / (rate * std::max (1.0f, p.decayMs)));
        releaseCoeff = std::exp (-4000.0f / (rate * std::max (1.0f, p.releaseMs)));
        panLeft = std::min (1.0f, 1.0f - p.pan);
        panRight = std::min (1.0f, 1.0f + p.pan);
    }

    void source (const PadParams& p, float& wet, float& dry)
    {
        switch (p.engine)
        {
            case PadParams::fm:
            {
                const auto tick = [this] (FmDrumCore& c, float* f) { float voices[FmDrumCore::numVoices] {}; c.tick (voices); f[0] = voices[fmVoice]; };
                fmOutput.next ([&] (float* f) { tick (fmCore, f); }, [&] (float* f) { tick (fmClean, f); }, &wet, &dry);
                return;
            }
            case PadParams::digital:
            {
                const auto tick = [] (Ym2163& c, float* f) { float pins[4] {}; c.step (pins, f[0]); };
                chipOutput.next ([&] (float* f) { tick (chip, f); }, [&] (float* f) { tick (chipClean, f); }, &wet, &dry);
                wet *= 0.6f;
                dry *= 0.6f;
                return;
            }
            default: break;
        }
        if (burstsLeft > 0 && --untilBurst <= 0)
        {
            untilBurst = burstGap();
            noiseVca.trigger (hitNoise, --burstsLeft > 0 ? burstMs : moved.noiseMs);
        }
        constexpr float smooth = 1.0f / VoiceShaper<1>::controlBlock;
        toneGain += (toneTo - toneGain) * smooth;
        noiseGain += (noiseTo - noiseGain) * smooth;
        const float ring = tone.next (moved.click), hiss = noiseVca.next (noise.next (noiseStep));
        unmoved = std::max (std::abs (ring), std::abs (hiss));
        wet = dry = ring * toneGain + hiss * noiseGain;
    }

    void advanceAmp()
    {
        switch (stage)
        {
            case attack: if ((amp += attackStep) >= 1.0f) { amp = 1.0f; stage = hold; } break;
            case hold:   if (--holdLeft <= 0.0f && decayCoeff < 1.0f) stage = decay; break;
            case decay:  amp *= decayCoeff; break;
            case release: amp *= releaseCoeff; break;
        }
        fade = std::max (0.0f, fade - fadeStep);
    }

public:
    LiveShape live;
private:
    enum Stage { attack, hold, decay, release };
    PadParams moved;                                            // with LFO 2 and up at work
    AliasModulation modulation;
    float toneGain = 1.0f, toneTo = 1.0f, noiseGain = 1.0f, noiseTo = 1.0f, hitNoise = 0.0f, unmoved = 0.0f;
    bool toneFollows = false, noiseFollows = false;
    int rested = 0;                                             // samples since the LFOs last moved
    AnalogDrumEngine::BridgedT tone;
    AnalogDrumEngine::NoiseVca noiseVca;
    LfsrNoise noise;
    FmDrumCore fmCore, fmClean;
    FmDrumCore::Params fmParams;
    Ym2163 chip, chipClean;
    ChipOutput<1> fmOutput, chipOutput;
    VoiceShaper<1> shaper;

    Stage stage = attack;
    Key key, group;
    bool letGo = false;
    float rate = 48000.0f, hz = 60.0f, gain = 1.0f, noiseStep = 0.5f;
    float amp = 0.0f, attackStep = 1.0f, decayCoeff = 1.0f, releaseCoeff = 1.0f, holdLeft = 0.0f, fade = 1.0f, fadeStep = 0.0f, panLeft = 1.0f, panRight = 1.0f;
    int fmVoice = 0, burstsLeft = 0, untilBurst = 0, untilControl = 0, age = 0, quiet = 0;
    bool awake = false, stale = false;
};

// One more crusher, filter and set of LFOs on a stereo mix, then its level.
class MixBus
{
public:
    void prepare (double sampleRate)
    {
        shaper.link();
        shaper.prepare (sampleRate);
        rate = (float) sampleRate;
        for (auto& d : dc) d.prepare (sampleRate);
        gain = -1.0f;
        reset();
    }
    void reset()
    {
        shaper.reset();
        modulation.reset();
        for (auto& d : dc) d.reset();
        untilControl = 0;
    }
    void noteOn (const ShapeParams& p, float velocity, bool fromSilence)
    {
        for (int side = 0; side < 2; ++side) shaper.noteOn (side, 60.0f, velocity, p);
        modulation.noteOn (p, fromSilence);
    }
    // filterShift: octaves, from the key. 'finish' gets each sample and its gain.
    template <typename Finish> void process (const ShapeParams& p, float filterShift, float targetGain, float* left, float* right, int numSamples, Finish&& finish)
    {
        if (gain < 0.0f) gain = targetGain;
        for (int i = 0; i < numSamples; ++i)
        {
            if (--untilControl <= 0)
            {
                auto moved = modulation.apply (p, 1000.0f * VoiceShaper<2>::controlBlock / rate);
                if (filterShift != 0.0f) moved.cutoff *= std::exp2 (filterShift);
                shaper.control (moved);
                live.show (shaper, modulation, moved);
                untilControl = VoiceShaper<2>::controlBlock;
            }
            float x[2] { left[i], right[i] };
            shaper.insert (x);
            for (size_t side = 0; side < 2; ++side)             // lopsided drums pick up an offset when driven
            {
                const float centred = dc[side] (x[side]);
                if (p.overflow != ShapeParams::none) x[side] = centred;
            }
            gain += (targetGain - gain) * 0.002f;
            finish (i, x[0] * gain, x[1] * gain);
        }
    }
    LiveShape live;

private:
    VoiceShaper<2> shaper;                                      // left, right
    std::array<DcBlocker, 2> dc;
    AliasModulation modulation;
    float gain = -1.0f, rate = 48000.0f;
    int untilControl = 0;
};

class DrumDesigner
{
public:
    static constexpr int numPads = 16, numGroups = 4;
    struct Group
    {
        float tune = 0.0f, level = 0.0f, pan = 0.0f;            // semitones on top of each pad's own; dB
        int note = 60, choke = 0;                               // plays all its pads as they are tuned
        bool across = false;                                    // also plays from 'low' to 'high', at a pitch that follows the key
        int low = 60, high = 127;
        float noiseFollow = 1.0f, filterFollow = 1.0f;          // how much of Tune, and of the key's distance from the note, they move by
        ShapeParams shape = PadParams::startingShape();
    };
    // With the keyboard split, each of 'count' groups has an equal number of whole octaves, and plays as tuned in the middle of them.
    struct Zone { int first, last, root; };
    static constexpr Zone zoneOf (int index, int count)
    {
        const int octaves = 10 / count, first = index * octaves * 12;
        return { first, index == count - 1 ? 127 : first + octaves * 12 - 1, first + octaves / 2 * 12 };
    }
    static constexpr int split = numGroups + 1;                 // as keyGroup

    struct Params
    {
        std::array<PadParams, numPads> pads;
        std::array<Group, numGroups> groups;
        ShapeParams all = PadParams::startingShape();           // crusher, filter and LFOs on the mix
        float level = 0.0f;                                     // dB, after those
        bool repeat = false;                                    // keys above and below the kit's notes play it again, whole octaves away
        bool keyboard = false;                                  // one instrument on every key: every pad in the kit, or one group
        int keyGroup = 0;                                       // which; 0 = the whole kit, at its own pitch on the root. A group has its own note for that. Or 'split'
        int root = 60;
        float noiseFollow = 1.0f, filterFollow = 1.0f;          // how much of the key's distance from the root they move by
    };

    void prepare (double sampleRate)
    {
        for (auto& pad : pads) pad.prepare (sampleRate);
        for (auto& bus : groupBus) bus.prepare (sampleRate);
        mix.prepare (sampleRate);
    }
    void reset()
    {
        for (auto& pad : pads) pad.reset();
        for (auto& bus : groupBus) bus.reset();
        mix.reset();
    }
    void setParams (const Params& p)
    {
        for (size_t i = 0; i < numPads; ++i) if (params.pads[i].on && ! p.pads[i].on) pads[i].choke();
        params = p;
        const auto gainOf = [] (float db) { return std::pow (10.0f, db / 20.0f); };
        targetGain = gainOf (p.level);
        grouped = 0;
        for (size_t g = 0; g < numGroups; ++g) groupGain[g] = gainOf (p.groups[g].level);
        for (size_t i = 0; i < numPads; ++i)
        {
            const int g = p.pads[i].group;
            pads[i].shift (g > 0 ? follow (p.groups[(size_t) g - 1], -1, p.groups[(size_t) g - 1].tune) : DrumPad::Key {});
            if (g > 0 && p.pads[i].on) grouped |= 1 << (g - 1);
        }
    }

    void midi (uint8_t status, uint8_t data1, uint8_t data2)
    {
        if ((status & 0xf0) == 0xb0 && data1 == 120) reset();
        if ((status & 0xf0) == 0xb0 && data1 == 123) for (auto& pad : pads) pad.allNotesOff();
        if ((status & 0xf0) == 0x80 || ((status & 0xf0) == 0x90 && data2 == 0)) for (auto& pad : pads) pad.noteOff (data1);
        if ((status & 0xf0) != 0x90 || data2 == 0) return;
        const int note = data1;
        const int place = params.repeat && ! params.keyboard ? folded (note) : note;
        const float velocity = (float) data2 / 127.0f;
        std::array<DrumPad::Key, numGroups> keys;
        int mask = 0;
        float shift = 0.0f;
        int count = 0, zone = 0;
        for (int g = 0; g < numGroups; ++g) count += (grouped >> g) & 1;
        for (size_t g = 0; g < numGroups; ++g)
        {
            const auto& group = params.groups[g];
            if (params.keyboard && params.keyGroup == split)
            {
                groupPlays[g] = false;
                if (((grouped >> g) & 1) == 0) continue;
                const auto z = zoneOf (zone++, count);
                groupPlays[g] = note >= z.first && note <= z.last;
                keys[g] = follow (group, note, (float) (note - z.root));
                continue;
            }
            const bool pitched = params.keyboard ? params.keyGroup == (int) g + 1 : group.across && note >= group.low && note <= group.high;
            keys[g] = follow (group, note, pitched ? (float) (note - group.note) : 0.0f);
            groupPlays[g] = pitched || (! params.keyboard && place == group.note);
        }
        const auto whole = [&]
        {
            const float semitones = (float) (note - params.root);
            return DrumPad::Key { note, semitones, params.noiseFollow * semitones / 12.0f, params.filterFollow * semitones / 12.0f };
        };
        const bool everything = params.keyboard && params.keyGroup == 0;
        const auto all = everything ? whole() : DrumPad::Key { note };
        for (int i = 0; i < numPads; ++i)                       // pads sharing a note are layers
        {
            const auto& p = params.pads[(size_t) i];
            if (everything || (p.group > 0 ? groupPlays[(size_t) p.group - 1] : ! params.keyboard && p.note == place)) mask |= 1 << i;
        }
        if (everything) { keys.fill (all); shift = all.filter; }
        strike (mask, velocity, all, keys, shift, ! params.keyboard);
    }

    // To hear one pad as it is tuned, with any others on its note; in a group or on a keyboard, by itself. There is no key to let go.
    void play (int pad, float velocity)
    {
        const auto& p = params.pads[(size_t) pad];
        int mask = 1 << pad;
        if (p.group == 0 && ! params.keyboard) for (int i = 0; i < numPads; ++i) if (params.pads[(size_t) i].group == 0 && params.pads[(size_t) i].note == p.note) mask |= 1 << i;
        strike (mask, velocity, {}, {}, 0.0f, ! params.keyboard);
    }
    void playGroup (int group, float velocity)
    {
        int mask = 0;
        for (int i = 0; i < numPads; ++i) if (group < 0 || params.pads[(size_t) i].group == group + 1) mask |= 1 << i;      // or the whole kit
        strike (mask, velocity, {}, {}, 0.0f, ! params.keyboard);
    }

private:
    static DrumPad::Key follow (const Group& g, int note, float semitones) { return { note, semitones, g.noiseFollow * semitones / 12.0f, g.filterFollow * semitones / 12.0f }; }
    // The key the kit has for one outside its notes, unless that plays a group at its own pitch.
    int folded (int note) const
    {
        int low = 128, high = -1;
        for (const auto& p : params.pads)
        {
            if (! p.on) continue;
            const auto* group = p.group > 0 ? &params.groups[(size_t) p.group - 1] : nullptr;
            if (group != nullptr && group->across)              // it has keys of its own
            {
                if (note == group->note || (note >= group->low && note <= group->high)) return note;
                continue;
            }
            const int own = group != nullptr ? group->note : p.note;
            low = std::min (low, own);
            high = std::max (high, own);
        }
        if (high < 0 || (note >= low && note <= high)) return note;
        const int span = ((high - low) / 12 + 1) * 12;
        return low + ((note - low) % span + span) % span;
    }
    int chokeOf (size_t pad) const { const auto& p = params.pads[pad]; return p.group > 0 ? params.groups[(size_t) p.group - 1].choke : p.choke; }

    void strike (int mask, float velocity, const DrumPad::Key& key, const std::array<DrumPad::Key, numGroups>& groupKeys, float shift, bool chokes)
    {
        const bool fromSilence = padsAwake() == 0;
        int struck = 0, silent = (1 << numGroups) - 1;
        bool any = false;
        for (size_t i = 0; i < numPads; ++i) if (const int g = params.pads[i].group; g > 0 && pads[i].isAwake()) silent &= ~(1 << (g - 1));
        for (size_t i = 0; i < numPads; ++i)
        {
            const auto& p = params.pads[i];
            if (! p.on || ((mask >> i) & 1) == 0) continue;
            if (const int choke = chokeOf (i); choke > 0 && chokes)
                for (size_t j = 0; j < numPads; ++j) if (((mask >> j) & 1) == 0 && chokeOf (j) == choke) pads[j].choke();
            pads[i].hit (p, velocity, p.group > 0 ? groupKeys[(size_t) p.group - 1] : key);
            if (p.group > 0) struck |= 1 << (p.group - 1);
            any = true;
        }
        if (! any) return;
        for (size_t g = 0; g < numGroups; ++g)
            if ((struck >> g) & 1)
            {
                groupShift[g] = groupKeys[g].filter;
                groupBus[g].noteOn (params.groups[g].shape, velocity, (silent >> g) & 1);
            }
        filterShift = shift;
        mix.noteOn (params.all, velocity, fromSilence);
    }

public:
    void render (float* left, float* right, int numSamples)
    {
        std::fill_n (left, numSamples, 0.0f);
        std::fill_n (right, numSamples, 0.0f);
        if (grouped == 0) renderPads (left, right, numSamples);
        else for (int from = 0; from < numSamples; from += chunk) renderGrouped (left + from, right + from, std::min (chunk, numSamples - from));
        mix.process (params.all, filterShift, targetGain, left, right, numSamples, [&] (int i, float l, float r) { left[i] = protect (l); right[i] = protect (r); });
    }

    const LiveShape& live (int pad) const { return pad < numPads ? pads[(size_t) pad].live : pad == numPads ? mix.live : groupBus[(size_t) (pad - numPads - 1)].live; }      // then All Pads, then the groups
    int padsAwake() const { return (int) std::count_if (pads.begin(), pads.end(), [] (auto& p) { return p.isAwake(); }); }

private:
    static constexpr int chunk = 64;
    void renderPad (size_t i, float* left, float* right, int numSamples)
    {
        if (auto& pad = pads[i]; pad.isAwake()) pad.render (params.pads[i], left, right, numSamples);
        else pad.rest (params.pads[i], numSamples);
    }
    void renderPads (float* left, float* right, int numSamples) { for (size_t i = 0; i < numPads; ++i) renderPad (i, left, right, numSamples); }
    void renderGrouped (float* left, float* right, int numSamples)
    {
        float buses[numGroups][2][chunk] {};
        for (size_t i = 0; i < numPads; ++i)
            if (const int g = params.pads[i].group; g > 0) renderPad (i, buses[g - 1][0], buses[g - 1][1], numSamples);
            else renderPad (i, left, right, numSamples);
        for (size_t g = 0; g < numGroups; ++g)
        {
            const auto& p = params.groups[g];
            if (((grouped >> g) & 1) == 0) continue;
            const float toLeft = std::min (1.0f, 1.0f - p.pan), toRight = std::min (1.0f, 1.0f + p.pan);
            groupBus[g].process (p.shape, groupShift[g] + p.filterFollow * p.tune / 12.0f, groupGain[g], buses[g][0], buses[g][1], numSamples, [&] (int i, float l, float r) { left[i] += l * toLeft; right[i] += r * toRight; });
        }
    }

    std::array<DrumPad, numPads> pads;
    std::array<MixBus, numGroups> groupBus;
    MixBus mix;
    Params params;
    std::array<float, numGroups> groupGain { 1.0f, 1.0f, 1.0f, 1.0f }, groupShift {};
    std::array<bool, numGroups> groupPlays {};
    int grouped = 0;                                            // one bit for each group with a pad in it
    float targetGain = 1.0f, filterShift = 0.0f;                // octaves, from the key
};
} // namespace psr
