// The two drum machines: YM2413 rhythm mode, and the Rhythmic 6's analog + YM2163 percussion.
#pragma once
#include "AnalogDrumEngine.h"
#include "FmChips.h"
#include "Ym2163.h"

namespace psr
{
// Shared MIDI and shaping for a drum core:
//   each drum's sources -> that drum's own effects (Params::fx) -> buses -> the effects for all drums (Params::shape)
// The chips' clock and output conversion act before any of this, so they are common to all drums.
// LFO 2 and up are those of Params::shape. They move the effects for all drums, each other, or one drum's own controls: Params::move.
// Values that all drums have, last in the list of what can be moved:
enum DrumEffect { fxCutoff, fxResonance, fxCrushRate, fxCrushBits, fxDrive, fxCrushMix };
inline void moveEffect (ShapeParams& s, int effect, float change)
{
    switch (effect)
    {
        case fxCutoff:    knob::octaves (s.cutoff, 10.0f * change, 20.0f, 20000.0f); break;
        case fxResonance: knob::add (s.resonance, change, 0.0f, 1.0f); break;
        case fxCrushRate: knob::octaves (s.crushRate, 10.0f * change, 500.0f, 50000.0f); break;
        case fxCrushBits: knob::step (s.crushBits, change, 1, 16); break;
        case fxDrive:     knob::add (s.driveDb, change, 0.0f, 36.0f); break;
        case fxCrushMix:  knob::add (s.crushMix, change, 0.0f, 1.0f); break;
        default: break;
    }
}

template <typename Derived, typename ParamsType, int Buses, int Drums, int Sources>
class DrumSynth
{
public:
    using Params = ParamsType;

    void prepare (double sampleRate)
    {
        rate = sampleRate;
        shaper.prepare (sampleRate);
        for (auto& fx : drumFx) fx.prepare (sampleRate);
        reset();
    }
    void reset()
    {
        shaper.reset();
        for (auto& fx : drumFx) fx.reset();
        modulation.reset();
        moved = params;
        quiet = 0;
        self().resetSources();
        untilControl = 0;
    }
    void setParams (const Params& p) { params = p; untilControl = 0; }

    // Where the LFOs have taken the controls for all drums, and how far they have got. Any thread may ask.
    float live (int target) const { return shown.control (target); }
    AliasModulation::Position liveLfo (size_t i) const { return shown.lfo (i); }

    void midi (uint8_t status, uint8_t data1, uint8_t data2)
    {
        if ((status & 0xf0) == 0xb0 && data1 == 120) reset();
        if ((status & 0xf0) != 0x90 || data2 == 0) return;
        modulation.noteOn (params.shape, (double) quiet > 0.2 * rate);
        control();
        const float velocity = params.shape.velocity ? (float) data2 / 127.0f : 1.0f;
        self().hit (drumForNote (data1), velocity);
    }

    void render (float* left, float* right, int numSamples)
    {
        for (int i = 0; i < numSamples; ++i)
        {
            if (--untilControl <= 0) control();
            float buses[Buses] {};
            self().next (buses);
            shaper.process (buses, buses, left[i], right[i]);
            quiet = std::abs (left[i]) + std::abs (right[i]) < 1e-4f ? std::min (quiet + 1, 1 << 30) : 0;
        }
    }

protected:
    void ping (int bus, float velocity) { shaper.noteOn (bus, 60.0f, velocity, moved.shape); }
    void pingFx (int drum, float velocity) { for (int i = 0; i < Sources; ++i) drumFx[(size_t) drum].noteOn (i, 60.0f, velocity, moved.fx[(size_t) drum]); }
    void applyFx (int drum, float* sources) { drumFx[(size_t) drum].insert (sources); }

    bool movesDrums() const { for (auto& x : modulation.ops) if (x.op >= 0) return true; return false; }

    Params params, moved;                                       // moved: with LFO 2 and up at work
    double rate = 48000.0;

private:
    Derived& self() { return static_cast<Derived&> (*this); }
    void control()
    {
        untilControl = VoiceShaper<Buses>::controlBlock;
        moved = params;
        moved.shape = modulation.apply (params.shape, 1000.0f * VoiceShaper<Buses>::controlBlock / (float) rate);
        for (auto& x : modulation.ops) if (x.op >= 0) moved.move (x.op, params.shape.aliasLfos[(size_t) x.target].sourceTarget[0], x.change);
        self().updateSources();
        shaper.control (moved.shape);
        for (size_t i = 0; i < (size_t) Drums; ++i) drumFx[i].control (moved.fx[i]);
        shown.show (shaper, modulation, moved.shape);
    }

    VoiceShaper<Buses> shaper;
    std::array<VoiceShaper<Sources>, (size_t) Drums> drumFx;
    AliasModulation modulation;
    LiveShape shown;
    int untilControl = 0, quiet = 0;                            // quiet: samples without sound
};

// Toms have settings and effects each. The low and high ones come last in fx, so older numbering holds.
struct FmDrumParams : FmDrumCore::Params
{
    enum { tomLowFx = FmDrumCore::numVoices, tomHighFx, numFx };
    std::array<ShapeParams, numFx> fx;

    enum Drum { kickDrum, kickModulator, snareDrum, lowTom, midTom, highTom, hatDrum, cymbalDrum, numDrums };
    enum Value { tuneValue, levelValue, multValue, attackValue, decayValue, sustainValue, releaseValue, feedbackValue, effectValues, numValues = effectValues + 6 };
    // 'change' is a share of the knob's range, upwards on the panel; for Tune, 1 is four octaves. Nothing happens if the drum has no such control.
    void move (int drum, int value, float change)
    {
        static constexpr FmDrumOperator Params::* ops[] = { &Params::kick, &Params::kickMod, &Params::snare, &Params::tomLow, &Params::tom, &Params::tomHigh, &Params::hat, &Params::cymbal };
        static constexpr int effects[] = { FmDrumCore::kick, -1, FmDrumCore::snare, tomLowFx, FmDrumCore::tom, tomHighFx, FmDrumCore::hat, FmDrumCore::cymbal };
        static constexpr float Params::* tunes[] = { &Params::kickTune, nullptr, &Params::snareTune, &Params::tomLowTune, &Params::tomTune, &Params::tomHighTune, nullptr, nullptr };
        if (drum < 0 || drum >= numDrums) return;
        if (value >= effectValues) { if (effects[drum] >= 0) moveEffect (fx[(size_t) effects[drum]], value - effectValues, change); return; }
        auto& o = this->*ops[drum];
        switch (value)
        {
            case tuneValue:
                if (tunes[drum] == nullptr) break;
                if (const float middle = drum == lowTom ? -6.0f : drum == highTom ? 6.0f : 0.0f; true)
                { auto& t = this->*tunes[drum]; t = std::clamp (t + 48.0f * change, middle - 24.0f, middle + 36.0f); }
                break;
            case levelValue:    knob::step (o.level, -change, 0, drum == kickModulator ? 63 : 15); break;
            case multValue:     knob::step (o.mult, change, 0, 15); break;
            case attackValue:   knob::attack (o.attack, change, 15); break;
            case decayValue:    knob::step (o.decay, -change, 0, 15); break;
            case sustainValue:  knob::step (o.sustainLevel, -change, 0, 15); break;
            case releaseValue:  knob::step (o.release, -change, 0, 15); break;
            case feedbackValue: if (drum == kickDrum) knob::step (kickFeedback, change, 0, 7); break;
            default: break;
        }
    }
};

class FmDrumSynth : public DrumSynth<FmDrumSynth, FmDrumParams, 3, FmDrumParams::numFx, 1>
{
public:
    void resetSources() { core.reset(); output.reset(); }
    void updateSources()
    {
        const bool start = output.configure (FmDrumCore::nativeRate, rate, moved.shape);
        core.setClock (output.clockRatio (moved.shape));
        core.setParams (moved);
        if (start) { clean.reset(); clean.setClock (1.0); }
        if (output.runsClean()) clean.setParams (moved);
    }
    void hit (Drum d, float velocity)
    {
        output.rejoin (params.shape);
        const int voice = core.trigger (d, velocity);
        if (output.runsClean()) clean.trigger (d, velocity);
        if (voice < 0) return;
        pingFx (voice == FmDrumCore::tom ? tomFx() : voice, velocity);
        ping (busOf[voice], velocity);
    }
    void next (float* buses)
    {
        float drums[FmDrumParams::numFx] {};
        output.next ([this] (float* f) { core.tick (f); }, [this] (float* f) { clean.tick (f); }, drums, moved.shape.crushMix);
        if (tomFx() != FmDrumCore::tom) std::swap (drums[tomFx()], drums[FmDrumCore::tom]);
        for (int d = 0; d < FmDrumParams::numFx; ++d)           // all of them, so that filters ring out
        {
            applyFx (d, drums + d);
            buses[busOf[d]] += drums[d];
        }
    }

private:
    int tomFx() const { return core.lastTom() == Drum::tomLow ? (int) FmDrumParams::tomLowFx : core.lastTom() == Drum::tomHigh ? (int) FmDrumParams::tomHighFx : (int) FmDrumCore::tom; }
    static constexpr int busOf[] = { 0, 1, 1, 2, 2, 2, 2 };     // as the chip pairs them: kick | snare + hat | toms + cymbal
    FmDrumCore core, clean;
    ChipOutput<FmDrumCore::numVoices> output;
};

struct RhythmicDrumParams
{
    AnalogDrumParams analog;
    Ym2163::RhythmVoicing digital;                              // its conga plays the mid tom and the rim
    struct Conga { float hz = Ym2163::RhythmVoicing().congaHz, ms = Ym2163::RhythmVoicing().congaMs; } congaLow, congaHigh;
    float analogLevel = 0.0f, digitalLevel = -60.0f;            // dB; the keyboard itself never used the chip's drums
    int dacBits = 7;
    ShapeParams shape;
    enum { kickFx, snareFx, tomMidFx, hatsFx, tomLowFx, tomHighFx, numFx };
    std::array<ShapeParams, numFx> fx;

    enum Drum { kickDrum, snareDrum, lowTom, midTom, highTom, hatDrum, numDrums };
    enum Value { tuneValue, decayValue, levelValue, sweepValue, sweepTimeValue, clickValue, noiseValue, bodyValue, toneValue, openValue, digitalTuneValue, digitalDecayValue, digitalOpenValue, effectValues, numValues = effectValues + 6 };
    // As in FmDrumParams; 1 is ten octaves for times and filter frequencies.
    void move (int drum, int value, float change)
    {
        static constexpr int effects[] = { kickFx, snareFx, tomLowFx, tomMidFx, tomHighFx, hatsFx };
        if (drum < 0 || drum >= numDrums) return;
        if (value >= effectValues) { moveEffect (fx[(size_t) effects[drum]], value - effectValues, change); return; }
        auto& a = analog;
        auto& d = digital;
        const auto time = [change] (float& x, float lo, float hi) { knob::octaves (x, 10.0f * change, lo, hi); };
        const auto tune = [change] (float& x, float lo, float hi) { knob::octaves (x, 4.0f * change, lo, hi); };
        const auto add = [change] (float& x, float lo, float hi) { knob::add (x, change, lo, hi); };
        if (drum == kickDrum)
            switch (value)
            {
                case tuneValue:         tune (a.kickTune, 30, 160); break;
                case decayValue:        time (a.kickDecayMs, 15, 1500); break;
                case levelValue:        add (a.kickLevel, 0, 1.5f); break;
                case sweepValue:        tune (a.kickSweep, 30, 1200); break;
                case sweepTimeValue:    time (a.kickSweepMs, 5, 400); break;
                case clickValue:        add (a.kickClick, 0, 1); break;
                case digitalTuneValue:  tune (d.kickHz, 30, 600); break;
                case digitalDecayValue: time (d.kickMs, 10, 2000); break;
                default: break;
            }
        else if (drum == snareDrum)
            switch (value)
            {
                case tuneValue:         tune (a.snareTune, 80, 600); break;
                case decayValue:        time (a.snareNoiseMs, 10, 1000); break;
                case levelValue:        add (a.snareLevel, 0, 1.5f); break;
                case noiseValue:        add (a.snareNoise, 0, 1.5f); break;
                case bodyValue:         time (a.snareDecayMs, 5, 500); break;
                case toneValue:         time (a.snareTone, 200, 12000); break;
                case digitalTuneValue:  tune (d.snareHz, 60, 2000); break;
                case digitalDecayValue: time (d.snareMs, 10, 2000); break;
                default: break;
            }
        else if (drum == hatDrum)
            switch (value)
            {
                case decayValue:        time (a.hatClosedMs, 5, 300); break;
                case levelValue:        add (a.hatLevel, 0, 1.5f); break;
                case toneValue:         time (a.hatTone, 500, 14000); break;
                case openValue:         time (a.hatOpenMs, 30, 2000); break;
                case digitalDecayValue: time (d.closedMs, 5, 500); break;
                case digitalOpenValue:  time (d.openMs, 20, 3000); break;
                default: break;
            }
        else
        {
            static constexpr float pitches[] = { 0.72f, 1.0f, 1.4f };
            const size_t t = (size_t) (drum - lowTom);
            auto& tom = a.toms[t];
            switch (value)
            {
                case tuneValue:         tune (tom.tune, 50 * pitches[t], 600 * pitches[t]); break;
                case decayValue:        time (tom.decayMs, 15, 1500); break;
                case levelValue:        add (tom.level, 0, 1.5f); break;
                case sweepValue:        add (tom.sweep, 1, 6); break;
                case digitalTuneValue:  tune (drum == lowTom ? congaLow.hz : drum == highTom ? congaHigh.hz : d.congaHz, 60, 2000); break;
                case digitalDecayValue: time (drum == lowTom ? congaLow.ms : drum == highTom ? congaHigh.ms : d.congaMs, 10, 2000); break;
                default: break;
            }
        }
    }
};

class RhythmicDrumSynth : public DrumSynth<RhythmicDrumSynth, RhythmicDrumParams, 5, RhythmicDrumParams::numFx, 2>
{
public:
    void resetSources() { analog.prepare (rate); chip.reset(); output.reset(); }
    void updateSources()
    {
        if (movesDrums()) analog.follow (moved.analog);
        analog.update (moved.analog);
        chip.setDacBits (params.dacBits);
        if (output.configure (Ym2163::nativeRate, rate, moved.shape)) clean.reset();
        if (output.runsClean()) clean.setDacBits (params.dacBits);
        const auto gain = [] (float db) { return db <= -59.9f ? 0.0f : std::pow (10.0f, db / 20.0f); };
        analogGain = gain (params.analogLevel);
        digitalGain = gain (params.digitalLevel);
    }

    void hit (Drum d, float velocity)
    {
        output.rejoin (params.shape);
        int fx = 0, bit = 0;                                    // YM2163 trigger bits: kick 1, conga 2, snare 4, open 8, closed 16
        switch (d)
        {
            case Drum::kick:                            fx = P::kickFx;    bit = 0x01; break;
            case Drum::snare: case Drum::clap:          fx = P::snareFx;   bit = 0x04; break;
            case Drum::rim:                             fx = P::snareFx;   bit = 0x02; break;
            case Drum::tomLow:                          fx = P::tomLowFx;  bit = 0x02; break;
            case Drum::tomMid:                          fx = P::tomMidFx;  bit = 0x02; break;
            case Drum::tomHigh:                         fx = P::tomHighFx; bit = 0x02; break;
            case Drum::hatClosed:                       fx = P::hatsFx;    bit = 0x10; break;
            case Drum::hatOpen: case Drum::cymbal:      fx = P::hatsFx;    bit = 0x08; break;
            case Drum::none:                            return;
        }
        analog.trigger (d, velocity);
        auto voicing = moved.digital;
        if (d == Drum::tomLow || d == Drum::tomHigh)
        {
            const auto& conga = d == Drum::tomLow ? moved.congaLow : moved.congaHigh;
            voicing.congaHz = conga.hz;
            voicing.congaMs = conga.ms;
        }
        chip.setRhythmVoicing (voicing);
        chip.write (0x90, bit);
        if (output.runsClean()) { clean.setRhythmVoicing (voicing); clean.write (0x90, bit); }
        if (bit == 0x02) congaFx = fx;                          // the chip's one conga plays all toms and the rim
        pingFx (fx, velocity);
        ping (busOf[fx], velocity);
        ping (4, velocity);
    }

    void next (float* buses)
    {
        float parts[4], drums[P::numFx] {};                     // parts: kick, conga, snare, hat
        analog.next (drums);
        const auto step = [] (Ym2163& c, float* f) { float pins[4] {}, d[4]; c.step (pins, d); std::copy_n (d, 4, f); };
        output.next ([&] (float* f) { step (chip, f); }, [&] (float* f) { step (clean, f); }, parts, moved.shape.crushMix);
        float digital[P::numFx] { parts[0], parts[2], 0.0f, parts[3] };
        digital[congaFx] += parts[1];
        for (int d = 0; d < P::numFx; ++d)
        {
            float sources[2] { drums[d] * analogGain, digital[d] * digitalGain * 0.6f };
            applyFx (d, sources);
            buses[busOf[d]] += sources[0];
            buses[4] += sources[1];
        }
    }

private:
    using P = RhythmicDrumParams;
    static constexpr int busOf[] = { 0, 1, 2, 3, 2, 2 };        // kick, snare, toms, hats; 4 is all the digital drums
    AnalogDrumEngine analog;
    Ym2163 chip, clean;
    ChipOutput<4> output;
    float analogGain = 1.0f, digitalGain = 0.0f;
    int congaFx = P::tomMidFx;
};
} // namespace psr
