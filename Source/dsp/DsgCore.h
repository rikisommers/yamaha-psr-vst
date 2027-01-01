// The Rhythmic 6's YM2163 as a ChipSynth core.
#pragma once
#include "VoiceShaper.h"
#include "Ym2163.h"

namespace psr
{
class DsgCore
{
public:
    static constexpr int numVoices = 4;
    static constexpr double nativeRate = Ym2163::nativeRate;
    struct Params
    {
        int wave = 1;                                           // 0-4: strings, organ, clarinet, piano, harpsichord
        int envelope = 3;                                       // 0-3 the chip's own, 4 = ADSR below
        bool sustain = false;
        float attackMs = 2.0f, decayMs = 400.0f, sustainLevel = 0.5f, releaseMs = 150.0f;
        int dacBits = 7;
        ShapeParams shape;
    };

    void reset() { chip.reset(); on.fill (false); divider.fill (1023); octave.fill (0); velocity.fill (1.0f); }
    void setClock (double ratio) { clock = ratio; }

    static void modulate (Params&, int, int, float) {}          // it has no operators
    void setParams (const Params& p)
    {
        params = p;
        chip.setDacBits (p.dacBits);
        chip.setAdsr ({ p.envelope == 4, p.attackMs, p.decayMs, p.sustainLevel, p.releaseMs });
        for (int v = 0; v < numVoices; ++v) writeTimbre (v);    // held notes follow the panel, as on the real keyboard
    }

    void keyOn (int v, float newVelocity)
    {
        velocity[(size_t) v] = newVelocity;
        writeTimbre (v);
        on[(size_t) v] = true;
        writeKey (v);
    }
    void keyOff (int v) { on[(size_t) v] = false; writeKey (v); }

    void setPitch (int v, float note)
    {
        // The CPU uses the highest octave setting whose 10-bit divider still fits.
        double period = Ym2163::clock * clock / (440.0 * std::exp2 ((note - 69.0) / 12.0));
        int shift = 0;
        while (period > 1023.0) { period *= 0.5; ++shift; }
        divider[(size_t) v] = std::clamp ((int) std::lround (period), 1, 1023);
        octave[(size_t) v] = 3 - std::min (shift, 3);
        chip.setExtraOctaves (v, std::max (0, shift - 3));      // below the chip's 122 Hz limit
        chip.write (0x80 + v, divider[(size_t) v] & 0x7f);
        writeKey (v);
    }

    void tick (float* out) { float rhythm = 0.0f; chip.step (out, rhythm); }

private:
    void writeTimbre (int v)
    {
        const int volume = velocity[(size_t) v] > 0.6f ? 0 : velocity[(size_t) v] > 0.3f ? 1 : 2;     // only 0 / -6 / -12 dB exist
        chip.write (0x88 + v, ((params.envelope & 3) << 5) | (params.sustain ? 0x10 : 0) | (params.wave + 1));
        chip.write (0x8c + v, (volume << 4) | (1 << v));
    }
    void writeKey (int v) { chip.write (0x84 + v, (on[(size_t) v] ? 0x40 : 0) | (octave[(size_t) v] << 3) | (divider[(size_t) v] >> 7)); }

    Ym2163 chip;
    Params params;
    std::array<bool, numVoices> on {};
    std::array<int, numVoices> divider {}, octave {};
    std::array<float, numVoices> velocity {};
    double clock = 1.0;
};
} // namespace psr
