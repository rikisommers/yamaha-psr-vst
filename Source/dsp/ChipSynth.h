// A playable instrument around one sound-chip core: MIDI, voice allocation, shaping.
//
// A Core supplies: numVoices, nativeRate, Params (with a ShapeParams 'shape'), and
//   reset()  setClock (ratio)  setParams (Params)  tick (float* voices)
//   keyOn (v, velocity)  keyOff (v)  setPitch (v, midiNote)
#pragma once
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
        resampler.reset();
        used.fill (false);
        untilControl = 0;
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
            float frame[N];
            resampler.next ([this] (float* f) { core.tick (f); }, frame);
            shaper.process (frame, left[i], right[i]);
        }
    }

private:
    void noteOn (int note, float velocity)
    {
        const auto& s = params.shape;
        core.setParams (params);
        const int v = voices.noteOn (note, velocity, std::clamp (s.voices, 1, N));
        core.keyOff (v);
        shaper.noteOn (v, (float) note, velocity, s);
        used[(size_t) v] = true;
        control();
        core.keyOn (v, s.velocity ? velocity : 1.0f);
    }

    void stop (int v)
    {
        core.keyOff (v);
        shaper.noteOff (v);
    }

    void control()
    {
        const auto& s = params.shape;
        untilControl = VoiceShaper<N>::controlBlock;
        const double clock = std::clamp (s.chipClock, 5.0f, 200.0f) * 0.01;
        core.setClock (clock);
        resampler.configure (Core::nativeRate * clock, rate, (ResampleMode) s.resampleMode, s.leak);
        core.setParams (params);
        shaper.control (s);
        for (int v = 0; v < N; ++v)
            if (used[(size_t) v]) core.setPitch (v, shaper.pitch (v));
    }

    Core core;
    Params params;
    VoiceAllocator<N> voices;
    VoiceShaper<N> shaper;
    Resampler<N> resampler;
    std::array<bool, N> used {};
    double rate = 48000.0;
    int untilControl = 0;
};
} // namespace psr
