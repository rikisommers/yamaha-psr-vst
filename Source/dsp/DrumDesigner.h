// Sixteen independent drum pads, any of which can be left out of the kit. Each picks one of three sources and has its own pitch sweep,
// filter, LFO, aliasing and level:  source -> velocity -> VoiceShaper -> amp envelope -> pan.
// The mix of all pads then goes through one more crusher, filter and LFO, so they can distort together.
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
    float velocity = 1.0f, pan = 0.0f;
    int note = 36, choke = 0;                                       // choke group, 0 = none
    bool on = true;                                                 // in the kit
    ShapeParams shape;
};

class DrumPad
{
public:
    void prepare (double sampleRate)
    {
        rate = (float) sampleRate;
        shaper.prepare (sampleRate);
        clear();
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
        amp = 0.0f;
        fade = 1.0f;
        fadeStep = 0.0f;
    }

    bool isAwake() const { return awake; }
    void choke() { fadeStep = 1000.0f / (5.0f * rate); }        // 5 ms

    void hit (const PadParams& p, float midiVelocity)
    {
        if (stale) clear();                                     // it was cut off mid-sound
        const float v = 1.0f - p.velocity * (1.0f - midiVelocity);
        gain = v * v;
        fmOutput.rejoin (p.shape);
        chipOutput.rejoin (p.shape);
        awake = true;
        age = quiet = 0;
        fade = 1.0f;
        fadeStep = 0.0f;
        stage = attack;
        if (p.attackMs < 0.1f) amp = 1.0f;
        holdLeft = p.holdMs * 0.001f * rate;

        shaper.noteOn (0, 69.0f + 12.0f * std::log2 (p.tune / 440.0f), v, p.shape);
        control (p);
        untilControl = VoiceShaper<1>::controlBlock;

        switch (p.engine)
        {
            case PadParams::analog:
                tone.trigger (rate, hz, hz, p.toneLevel);
                burstsLeft = p.bursts - 1;
                untilBurst = burstGap();
                noiseVca.trigger (p.noiseLevel, burstsLeft > 0 ? burstMs : p.noiseMs);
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
            const float level = std::max (std::abs (wet), std::abs (dry));
            shaper.process (&wet, &dry, l, r);
            advanceAmp();
            l *= amp * fade;
            left[i] += l * panLeft;
            right[i] += l * panRight;

            // Sleep once nothing is left. The first seconds don't count: slow attacks start silent.
            ++age;
            quiet = level < 1e-4f && std::abs (l) < 1e-4f ? quiet + 1 : 0;
            if ((float) age > 3.0f * rate && (float) quiet > 0.2f * rate) awake = false;
            if (fade <= 0.0f || (stage == decay && amp < 1e-5f)) { awake = false; stale = true; }
        }
    }

private:
    static constexpr float burstMs = 7.0f;
    int burstGap() const { return (int) (0.011f * rate); }

    void control (const PadParams& p)
    {
        shaper.control (p.shape);
        hz = std::clamp (440.0f * std::exp2 ((shaper.pitch (0) - 69.0f) / 12.0f), 8.0f, 12000.0f);
        const double clock = ChipOutput<1>::clockRatio (p.shape);
        switch (p.engine)
        {
            case PadParams::analog:
                tone.setup (rate, 1.0f, p.toneMs);
                tone.retune (hz);
                noiseVca.setup (rate, p.noiseTone);
                noiseStep = std::min (1.0f, p.noiseClock / rate);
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
                if (chipOutput.configure (Ym2163::nativeRate, rate, p.shape)) chipClean.reset();
                if (! chipOutput.runsClean()) break;
                v.kickHz = v.snareHz = hz;
                chipClean.setRhythmVoicing (v);
                chipClean.setRhythmPitch (hz);
                chipClean.setDacBits (p.dacBits);
                break;
            }
        }

        attackStep = 1000.0f / (rate * std::max (0.1f, p.attackMs));
        decayCoeff = p.decayMs >= PadParams::maxDecayMs ? 1.0f : std::exp (-4000.0f / (rate * std::max (1.0f, p.decayMs)));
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
            noiseVca.trigger (p.noiseLevel, --burstsLeft > 0 ? burstMs : p.noiseMs);
        }
        wet = dry = tone.next (p.click) + noiseVca.next (noise.next (noiseStep));
    }

    void advanceAmp()
    {
        switch (stage)
        {
            case attack: if ((amp += attackStep) >= 1.0f) { amp = 1.0f; stage = hold; } break;
            case hold:   if (--holdLeft <= 0.0f && decayCoeff < 1.0f) stage = decay; break;
            case decay:  amp *= decayCoeff; break;
        }
        fade = std::max (0.0f, fade - fadeStep);
    }

    enum Stage { attack, hold, decay };
    AnalogDrumEngine::BridgedT tone;
    AnalogDrumEngine::NoiseVca noiseVca;
    LfsrNoise noise;
    FmDrumCore fmCore, fmClean;
    FmDrumCore::Params fmParams;
    Ym2163 chip, chipClean;
    ChipOutput<1> fmOutput, chipOutput;
    VoiceShaper<1> shaper;

    Stage stage = attack;
    float rate = 48000.0f, hz = 60.0f, gain = 1.0f, noiseStep = 0.5f;
    float amp = 0.0f, attackStep = 1.0f, decayCoeff = 1.0f, holdLeft = 0.0f, fade = 1.0f, fadeStep = 0.0f, panLeft = 1.0f, panRight = 1.0f;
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
        ShapeParams all;                                        // crusher, filter and LFO on the mix
        float level = 0.0f;                                     // dB, after those
    };

    void prepare (double sampleRate)
    {
        for (auto& pad : pads) pad.prepare (sampleRate);
        mix.link();
        mix.prepare (sampleRate);
        for (auto& d : dc) d.prepare (sampleRate);
        untilControl = 0;
        gain = -1.0f;
    }
    void reset()
    {
        for (auto& pad : pads) pad.clear();
        mix.reset();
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
        if ((status & 0xf0) != 0x90 || data2 == 0) return;
        const float velocity = (float) data2 / 127.0f;
        bool any = false;
        for (int i = 0; i < numPads; ++i)                       // pads sharing a note are layers
        {
            const auto& p = params.pads[(size_t) i];
            if (! p.on || p.note != data1) continue;
            if (p.choke > 0)
                for (int j = 0; j < numPads; ++j)
                    if (params.pads[(size_t) j].choke == p.choke && params.pads[(size_t) j].note != data1) pads[(size_t) j].choke();
            pads[(size_t) i].hit (p, velocity);
            any = true;
        }
        if (any) for (int side = 0; side < 2; ++side) mix.noteOn (side, 60.0f, velocity, params.all);
    }

    void render (float* left, float* right, int numSamples)
    {
        std::fill_n (left, numSamples, 0.0f);
        std::fill_n (right, numSamples, 0.0f);
        for (int i = 0; i < numPads; ++i)
            if (pads[(size_t) i].isAwake()) pads[(size_t) i].render (params.pads[(size_t) i], left, right, numSamples);
        if (gain < 0.0f) gain = targetGain;
        for (int i = 0; i < numSamples; ++i)
        {
            if (--untilControl <= 0)
            {
                mix.control (params.all);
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

    int padsAwake() const { return (int) std::count_if (pads.begin(), pads.end(), [] (auto& p) { return p.isAwake(); }); }

private:
    std::array<DrumPad, numPads> pads;
    VoiceShaper<2> mix;                                         // left, right
    std::array<DcBlocker, 2> dc;
    Params params;
    float gain = -1.0f, targetGain = 1.0f;
    int untilControl = 0;
};
} // namespace psr
