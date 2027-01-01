// Sixteen independent drum pads, any of which can be left out of the kit. Each picks one of three sources and has its own pitch sweep,
// filter, LFOs, aliasing with an envelope on its mix, and level:  source -> velocity -> VoiceShaper -> amp envelope -> pan.
// The mix of all pads then goes through one more crusher, filter and set of LFOs, so they can distort together.
// As a kit each pad has its own note; as a keyboard the whole kit is one instrument, played at any pitch.
#pragma once
#include <atomic>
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
    bool on = true;                                                 // in the kit
    ShapeParams shape = startingShape();
    static ShapeParams startingShape() { ShapeParams s; for (auto& o : s.aliasLfos) o.on = false; return s; }

    // What LFO 2 and up can move on each engine.
    enum AnalogTarget { toneTarget, toneDecayTarget, clickTarget, noiseTarget, noiseDecayTarget, noiseToneTarget, noiseClockTarget };
    enum FmTarget { opMult, opAttack, opDecay, opSustain, opRelease, modLevel, modMult, modAttack, modDecay, modSustain, modRelease, feedbackTarget };
    enum DigitalTarget { chipDecayTarget, dacBitsTarget };
    bool moves (Engine e, int target) const
    {
        if (engine == e) for (auto& o : shape.aliasLfos) if (o.on && o.module == ShapeParams::AliasLfo::source && o.sourceTarget[(size_t) e] == target) return true;
        return false;
    }
    // 'change' is a share of the knob's range, upwards on the panel; 1 is ten octaves for times and frequencies.
    void move (int target, float change)
    {
        const auto add = [change] (float& x, float lo, float hi) { x = std::clamp (x + change * (hi - lo), lo, hi); };
        const auto scale = [change] (float& x, float lo, float hi) { x = std::clamp (x * std::exp2 (10.0f * change), lo, hi); };
        const auto step = [] (int& x, float by, int lo, int hi) { x = (int) std::round (std::clamp ((float) x + by * (float) (hi - lo), (float) lo, (float) hi)); };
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
                case opAttack:  { const int slowest = std::min (o.attack, 1); step (o.attack, -change, 0, 15); o.attack = std::max (o.attack, slowest); break; }     // 0 would be silent
                case opDecay:   step (o.decay, -change, 0, 15); break;
                case opSustain: step (o.sustainLevel, -change, 0, 15); break;
                case opRelease: step (o.release, -change, 1, 15); break;
                default: break;
            }
        }
    }
};

// Where the envelopes and LFOs have taken things, for the display. Any thread may ask.
class LiveShape
{
public:
    bool awake() const { return running.load (std::memory_order_relaxed); }
    float control (int target) const { return load (controls, (size_t) target); }              // as AliasLfo::Target, and 0 for the filter's cutoff
    VoiceShaper<1>::MixEnvelope mixEnvelope() const { return { (int) load (mix, 0), load (mix, 1), load (mix, 2) }; }
    VoiceShaper<1>::LfoState lfo1() const { return { load (first, 0), load (first, 1), load (first, 2) }; }
    AliasModulation::Position lfo (size_t i) const { const auto& x = lfos[i]; return { load (x, 0), load (x, 1), load (x, 2), load (x, 3), load (x, 4) }; }

    void sleep() { running.store (false, std::memory_order_relaxed); }
    void showLfos (const AliasModulation& m) { for (size_t i = 0; i < lfos.size(); ++i) { const auto o = m.position (i); store (lfos[i], { o.ms, o.cycles, o.phase, o.held, o.amount }); } }
    template <int N> void show (const VoiceShaper<N>& shaper, const AliasModulation& m, const ShapeParams& s)
    {
        showLfos (m);
        const auto e = shaper.mixEnvelope (0);
        const auto o = shaper.lfo (0);
        store (mix, { (float) e.stage, e.ms, e.level });
        store (first, { o.ms, o.phase, o.held });
        store (controls, { shaper.cutoff (0), shaper.mix (0), s.chipClock, s.leak, s.crushJitter, s.crushRate, std::max (1.0f, (float) s.crushBits - s.bitsLost) });
        running.store (true, std::memory_order_relaxed);
    }

private:
    template <size_t M> static void store (std::array<std::atomic<float>, M>& to, std::initializer_list<float> from) { size_t i = 0; for (float x : from) to[i++].store (x, std::memory_order_relaxed); }
    template <size_t M> static float load (const std::array<std::atomic<float>, M>& from, size_t i) { return from[i].load (std::memory_order_relaxed); }
    std::array<std::array<std::atomic<float>, 5>, ShapeParams::moreLfos> lfos {};
    std::array<std::atomic<float>, 3> mix {}, first {};
    std::array<std::atomic<float>, 7> controls {};
    std::atomic<bool> running { false };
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
        if (p.attackMs < 0.1f) amp = 1.0f;
        holdLeft = p.holdMs * 0.001f * rate;

        shaper.noteOn (0, 69.0f + 12.0f * std::log2 (p.tune / 440.0f) + key.semitones, v, p.shape);
        // A level that an LFO moves is applied afterwards, so that it can rise from nothing.
        toneFollows = p.moves (PadParams::analog, PadParams::toneTarget);
        noiseFollows = p.moves (PadParams::analog, PadParams::noiseTarget);
        control (p);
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
        for (auto& x : modulation.ops) if (x.op >= 0) moved.move (knobs.shape.aliasLfos[(size_t) x.target].sourceTarget[(size_t) knobs.engine], x.change);
        if (key.noise != 0.0f)
        {
            const float ratio = std::exp2 (key.noise);
            moved.noiseTone = std::clamp (moved.noiseTone * ratio, 20.0f, 14000.0f);
            moved.noiseClock *= ratio;
        }
        if (key.filter != 0.0f) moved.shape.cutoff *= std::exp2 (key.filter);
        if (letGo && stage != release && knobs.releaseMs < PadParams::maxDecayMs) stage = release;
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
                chip.setNoiseRate (std::exp2 (key.noise));
                if (chipOutput.configure (Ym2163::nativeRate, rate, p.shape)) chipClean.reset();
                if (! chipOutput.runsClean()) break;
                v.kickHz = v.snareHz = hz;
                chipClean.setRhythmVoicing (v);
                chipClean.setRhythmPitch (hz);
                chipClean.setDacBits (p.dacBits);
                chipClean.setNoiseRate (std::exp2 (key.noise));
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
    Key key;
    bool letGo = false;
    float rate = 48000.0f, hz = 60.0f, gain = 1.0f, noiseStep = 0.5f;
    float amp = 0.0f, attackStep = 1.0f, decayCoeff = 1.0f, releaseCoeff = 1.0f, holdLeft = 0.0f, fade = 1.0f, fadeStep = 0.0f, panLeft = 1.0f, panRight = 1.0f;
    int fmVoice = 0, burstsLeft = 0, untilBurst = 0, untilControl = 0, age = 0, quiet = 0;
    bool awake = false, stale = false;
};

class DrumDesigner
{
public:
    static constexpr int numPads = 16;
    struct Params
    {
        std::array<PadParams, numPads> pads;
        ShapeParams all = PadParams::startingShape();           // crusher, filter and LFOs on the mix
        float level = 0.0f;                                     // dB, after those
        bool keyboard = false;                                  // every pad in the kit plays on every key, at its own pitch on the root
        int root = 60;
        float noiseFollow = 1.0f, filterFollow = 1.0f;          // how much of the key's distance from the root they move by
    };

    void prepare (double sampleRate)
    {
        for (auto& pad : pads) pad.prepare (sampleRate);
        mix.link();
        mix.prepare (sampleRate);
        modulation.reset();
        rate = (float) sampleRate;
        for (auto& d : dc) d.prepare (sampleRate);
        untilControl = 0;
        gain = -1.0f;
    }
    void reset()
    {
        for (auto& pad : pads) pad.reset();
        mix.reset();
        modulation.reset();
        for (auto& d : dc) d.reset();
        untilControl = 0;
    }
    void setParams (const Params& p)
    {
        for (size_t i = 0; i < numPads; ++i) if (params.pads[i].on && ! p.pads[i].on) pads[i].choke();
        params = p;
        targetGain = std::pow (10.0f, p.level / 20.0f);
    }

    void midi (uint8_t status, uint8_t data1, uint8_t data2)
    {
        if ((status & 0xf0) == 0xb0 && data1 == 120) reset();
        if ((status & 0xf0) == 0xb0 && data1 == 123) for (auto& pad : pads) pad.allNotesOff();
        if ((status & 0xf0) == 0x80 || ((status & 0xf0) == 0x90 && data2 == 0)) for (auto& pad : pads) pad.noteOff (data1);
        if ((status & 0xf0) != 0x90 || data2 == 0) return;
        const float semitones = params.keyboard ? (float) (data1 - params.root) : 0.0f;
        strike (data1, (float) data2 / 127.0f, { data1, semitones, params.noiseFollow * semitones / 12.0f, params.filterFollow * semitones / 12.0f });
    }

    // To hear one pad as it is tuned, with any others on its note; on a keyboard, by itself. There is no key to let go.
    void play (int pad, float velocity) { strike (params.pads[(size_t) pad].note, velocity, {}, params.keyboard ? pad : -1); }

private:
    void strike (int note, float velocity, const DrumPad::Key& key, int only = -1)
    {
        bool any = false;
        const bool fromSilence = padsAwake() == 0;
        for (int i = 0; i < numPads; ++i)                       // pads sharing a note are layers
        {
            const auto& p = params.pads[(size_t) i];
            if (! p.on || (only >= 0 && i != only) || (! params.keyboard && p.note != note)) continue;
            if (p.choke > 0 && ! params.keyboard)
                for (int j = 0; j < numPads; ++j)
                    if (params.pads[(size_t) j].choke == p.choke && params.pads[(size_t) j].note != note) pads[(size_t) j].choke();
            pads[(size_t) i].hit (p, velocity, key);
            any = true;
        }
        if (! any) return;
        filterShift = key.filter;
        for (int side = 0; side < 2; ++side) mix.noteOn (side, 60.0f, velocity, params.all);
        modulation.noteOn (params.all, fromSilence);
    }

public:
    void render (float* left, float* right, int numSamples)
    {
        std::fill_n (left, numSamples, 0.0f);
        std::fill_n (right, numSamples, 0.0f);
        for (int i = 0; i < numPads; ++i)
            if (auto& pad = pads[(size_t) i]; pad.isAwake()) pad.render (params.pads[(size_t) i], left, right, numSamples);
            else pad.rest (params.pads[(size_t) i], numSamples);
        if (gain < 0.0f) gain = targetGain;
        for (int i = 0; i < numSamples; ++i)
        {
            if (--untilControl <= 0)
            {
                auto moved = modulation.apply (params.all, 1000.0f * VoiceShaper<2>::controlBlock / rate);
                if (filterShift != 0.0f) moved.cutoff *= std::exp2 (filterShift);
                mix.control (moved);
                liveAll.show (mix, modulation, moved);
                untilControl = VoiceShaper<2>::controlBlock;
            }
            float x[2] { left[i], right[i] };
            mix.insert (x);
            for (size_t side = 0; side < 2; ++side)             // lopsided drums pick up an offset when driven
            {
                const float centred = dc[side] (x[side]);
                if (params.all.overflow != ShapeParams::none) x[side] = centred;
            }
            gain += (targetGain - gain) * 0.002f;
            left[i] = protect (x[0] * gain);
            right[i] = protect (x[1] * gain);
        }
    }

    const LiveShape& live (int pad) const { return pad < numPads ? pads[(size_t) pad].live : liveAll; }
    int padsAwake() const { return (int) std::count_if (pads.begin(), pads.end(), [] (auto& p) { return p.isAwake(); }); }

private:
    std::array<DrumPad, numPads> pads;
    VoiceShaper<2> mix;                                         // left, right
    std::array<DcBlocker, 2> dc;
    Params params;
    AliasModulation modulation;
    LiveShape liveAll;
    float gain = -1.0f, targetGain = 1.0f, rate = 48000.0f, filterShift = 0.0f;       // octaves, from the key
    int untilControl = 0;
};
} // namespace psr
