// A playable instrument around one sound-chip core: MIDI, voice allocation, shaping.
//
// A Core supplies: numVoices, nativeRate, Params (with a ShapeParams 'shape'), and
//   reset()  setClock (ratio)  setParams (Params)  tick (float* voices)
//   static modulate (Params&, op, AliasLfo::OpTarget, change)  for LFO 2 and up, as AliasModulation::change gives it
//   keyOn (v, velocity)  keyOff (v)  setPitch (v, midiNote)
#pragma once
#include <atomic>
#include <cstdint>
#include "VoiceAllocator.h"
#include "VoiceShaper.h"

namespace psr
{
template <typename CoreType>
class ChipSynth
{
public:
    using Core = CoreType;
    using Params = typename Core::Params;
    static constexpr int N = Core::numVoices;

    void prepare (double sampleRate)
    {
        rate = sampleRate;
        shaper.prepare (sampleRate);
        reset();
    }

    void reset()
    {
        core.reset();
        voices.reset();
        shaper.reset();
        output.reset();
        modulation.reset();
        used.fill (false);
        untilControl = 0;
    }

    // Where the envelope and LFOs have taken an aliasing control, for the display. Any thread may ask.
    float live (int target) const { return moving[(size_t) target].load (std::memory_order_relaxed); }

    // And how far the newest note's mix envelope, and the aliasing LFOs, have got.
    using MixEnvelope = typename VoiceShaper<N>::MixEnvelope;
    MixEnvelope liveMixEnvelope() const { return { (int) mixPosition[0].load (std::memory_order_relaxed), mixPosition[1].load (std::memory_order_relaxed), mixPosition[2].load (std::memory_order_relaxed) }; }
    AliasModulation::Position liveLfo (size_t i) const
    {
        const auto& x = lfoPosition[i];
        return { x[0].load (std::memory_order_relaxed), x[1].load (std::memory_order_relaxed), x[2].load (std::memory_order_relaxed), x[3].load (std::memory_order_relaxed), x[4].load (std::memory_order_relaxed) };
    }

    void setParams (const Params& p) { params = p; untilControl = 0; }

    void midi (uint8_t status, uint8_t data1, uint8_t data2)
    {
        const float value = (float) data2 / 127.0f;
        const auto release = [this] (int v) { stop (v); };
        switch (status & 0xf0)
        {
            case 0x90:
                if (data2 > 0) { noteOn (data1, value); break; }
                [[fallthrough]];
            case 0x80: voices.noteOff (data1, release); break;
            case 0xb0:
                if (data1 == 1) shaper.setWheel (value);
                if (data1 == 64) voices.setPedal (data2 >= 64, release);
                if (data1 == 120) reset();
                if (data1 == 123) for (int v = 0; v < N; ++v) { voices[v].gate = voices[v].keyDown = false; stop (v); }
                break;
            case 0xe0: shaper.setBend ((float) (((data2 << 7) | data1) - 8192) / 8192.0f); break;
            default: break;
        }
    }

    void render (float* left, float* right, int numSamples)
    {
        for (int i = 0; i < numSamples; ++i)
        {
            if (--untilControl <= 0) control();
            float wet[N], dry[N];
            output.next ([this] (float* f) { core.tick (f); }, [this] (float* f) { clean.tick (f); }, wet, dry);
            shaper.process (wet, dry, left[i], right[i]);
        }
    }

private:
    void noteOn (int note, float velocity)
    {
        const auto& s = params.shape;
        core.setParams (params);
        bool playing = false;
        for (int i = 0; i < N; ++i) playing = playing || voices[i].gate;
        if (! playing) output.rejoin (s);
        const int v = voices.noteOn (note, velocity, std::clamp (s.voices, 1, N));
        core.keyOff (v);
        if (output.runsClean()) clean.keyOff (v);
        shaper.noteOn (v, (float) note, velocity, s);
        modulation.noteOn (s, ! playing);
        used[(size_t) v] = true;
        newest = v;
        control();
        core.keyOn (v, s.velocity ? velocity : 1.0f);
        if (output.runsClean()) clean.keyOn (v, s.velocity ? velocity : 1.0f);
    }

    void stop (int v)
    {
        core.keyOff (v);
        if (output.runsClean()) clean.keyOff (v);
        shaper.noteOff (v);
    }

    void control()
    {
        untilControl = VoiceShaper<N>::controlBlock;
        moved = params;
        moved.shape = modulation.apply (params.shape, 1000.0f * VoiceShaper<N>::controlBlock / (float) rate);
        for (auto& x : modulation.ops) if (x.op >= 0) Core::modulate (moved, x.op, x.target, x.change);
        const auto& s = moved.shape;
        const bool start = output.configure (Core::nativeRate, rate, s);
        core.setClock (output.clockRatio (s));
        core.setParams (moved);
        shaper.control (s);
        const auto show = [this] (int target, float x) { moving[(size_t) target].store (x, std::memory_order_relaxed); };
        using L = ShapeParams::AliasLfo;
        const auto store = [] (auto& to, std::initializer_list<float> from) { size_t i = 0; for (float x : from) to[i++].store (x, std::memory_order_relaxed); };
        const auto e = shaper.mixEnvelope (newest);
        store (mixPosition, { (float) e.stage, e.ms, e.level });
        for (size_t i = 0; i < ShapeParams::moreLfos; ++i) { const auto o = modulation.position (i); store (lfoPosition[i], { o.ms, o.cycles, o.phase, o.held, o.amount }); }
        show (L::mix, shaper.mix (newest));
        show (L::clock, s.chipClock);
        show (L::leak, s.leak);
        show (L::jitter, s.crushJitter);
        show (L::crushRate, s.crushRate);
        show (L::crushBits, std::clamp ((float) s.crushBits - s.bitsLost, 1.0f, 16.0f));
        for (int v = 0; v < N; ++v)
            if (used[(size_t) v]) core.setPitch (v, shaper.pitch (v));

        // The same notes on a chip with nothing wrong with it, for Mix to blend towards.
        if (! output.runsClean()) return;
        if (start) { clean.reset(); clean.setClock (1.0); }
        clean.setParams (moved);
        for (int v = 0; v < N; ++v)
        {
            if (used[(size_t) v]) clean.setPitch (v, shaper.pitch (v));
            if (start && voices[v].gate) clean.keyOn (v, params.shape.velocity ? voices[v].velocity : 1.0f);
        }
    }

    Core core, clean;
    Params params, moved;                                       // moved: with LFO 2 and up at work
    VoiceAllocator<N> voices;
    VoiceShaper<N> shaper;
    ChipOutput<N> output;
    AliasModulation modulation;
    std::array<bool, N> used {};
    std::array<std::atomic<float>, 7> moving {};                // by AliasLfo::Target
    std::array<std::atomic<float>, 3> mixPosition {};
    std::array<std::array<std::atomic<float>, 5>, ShapeParams::moreLfos> lfoPosition {};
    int newest = 0;                                             // voice
    double rate = 48000.0;
    int untilControl = 0;
};
} // namespace psr
