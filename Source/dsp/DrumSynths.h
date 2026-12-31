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
        self().resetSources();
        untilControl = 0;
    }
    void setParams (const Params& p) { params = p; untilControl = 0; }

    void midi (uint8_t status, uint8_t data1, uint8_t data2)
    {
        if ((status & 0xf0) == 0xb0 && data1 == 120) reset();
        if ((status & 0xf0) != 0x90 || data2 == 0) return;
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
        }
    }

protected:
    void ping (int bus, float velocity) { shaper.noteOn (bus, 60.0f, velocity, params.shape); }
    void pingFx (int drum, float velocity) { for (int i = 0; i < Sources; ++i) drumFx[(size_t) drum].noteOn (i, 60.0f, velocity, params.fx[(size_t) drum]); }
    void applyFx (int drum, float* sources) { drumFx[(size_t) drum].insert (sources); }

    Params params;
    double rate = 48000.0;

private:
    Derived& self() { return static_cast<Derived&> (*this); }
    void control()
    {
        untilControl = VoiceShaper<Buses>::controlBlock;
        self().updateSources();
        shaper.control (params.shape);
        for (size_t i = 0; i < (size_t) Drums; ++i) drumFx[i].control (params.fx[i]);
    }

    VoiceShaper<Buses> shaper;
    std::array<VoiceShaper<Sources>, (size_t) Drums> drumFx;
    int untilControl = 0;
};

// Toms have settings and effects each. The low and high ones come last in fx, so older numbering holds.
struct FmDrumParams : FmDrumCore::Params
{
    enum { tomLowFx = FmDrumCore::numVoices, tomHighFx, numFx };
    std::array<ShapeParams, numFx> fx;
};

class FmDrumSynth : public DrumSynth<FmDrumSynth, FmDrumParams, 3, FmDrumParams::numFx, 1>
{
public:
    void resetSources() { core.reset(); output.reset(); }
    void updateSources()
    {
        const bool start = output.configure (FmDrumCore::nativeRate, rate, params.shape);
        core.setClock (output.clockRatio (params.shape));
        core.setParams (params);
        if (start) { clean.reset(); clean.setClock (1.0); }
        if (output.runsClean()) clean.setParams (params);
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
        output.next ([this] (float* f) { core.tick (f); }, [this] (float* f) { clean.tick (f); }, drums, params.shape.crushMix);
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
};

class RhythmicDrumSynth : public DrumSynth<RhythmicDrumSynth, RhythmicDrumParams, 5, RhythmicDrumParams::numFx, 2>
{
public:
    void resetSources() { analog.prepare (rate); chip.reset(); output.reset(); }
    void updateSources()
    {
        analog.update (params.analog);
        chip.setDacBits (params.dacBits);
        if (output.configure (Ym2163::nativeRate, rate, params.shape)) clean.reset();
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
        auto voicing = params.digital;
        if (d == Drum::tomLow || d == Drum::tomHigh)
        {
            const auto& conga = d == Drum::tomLow ? params.congaLow : params.congaHigh;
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
        output.next ([&] (float* f) { step (chip, f); }, [&] (float* f) { step (clean, f); }, parts, params.shape.crushMix);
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
