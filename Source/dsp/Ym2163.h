// Register-level YM2163 "DSG" (Digital Sound Generator) core.
//
// The register map, traced wave ROM, envelope timings and rhythm approximations
// are ported from MadScient's DSGemuEngine (https://github.com/madscient/DSGemuEngine),
// MIT License, Copyright (c) 2026 MadScient; see THIRD_PARTY.md.
//
//   80-83  DV low 7 bits            84-87  KON | FD | B2 B1 | DV high 3 bits
//   88-8B  E2 E1 | SUS | - | W3-W1  8C-8F  - | VL2 VL1 | F4-F1 (output pins)
//   90     - | - | HHD HHO SDN HC BD (rhythm triggers)
//
// f = clock / (DV * 2^(3 - oct)); one step() is clock / 4, the 4-channel multiplex cycle.
// The interrupt timer and external rhythm-level registers (94-9F) are not modelled.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace psr
{
class Ym2163
{
public:
    static constexpr double clock = 1000000.0;     // the Rhythmic's 4 MHz crystal / 4
    static constexpr double nativeRate = clock / 4.0;
    static constexpr int numVoices = 4;

    void reset()
    {
        melody.fill ({});
        rhythm.fill ({});
        noise = 0x1234;
        snareClock = hatClock = 0.0f;
        snareNoise = hatNoise = 1.0f;
    }

    // The chip has a 7-bit DAC; fewer bits is a sound-design extra.
    void setDacBits (int bits) { dacScale = (float) (1 << (std::clamp (bits, 2, 7) - 1)); }

    // Not on the chip: divides the channel clock further, for notes below 122 Hz.
    void setExtraOctaves (int ch, int octavesDown)
    {
        auto& m = melody[(size_t) ch];
        if (m.extra != octavesDown) { m.extra = octavesDown; m.updateIncrement(); }
    }

    // Not on the chip: replaces its four fixed envelopes with an ADSR (linear, like the chip's own).
    struct Adsr { bool enabled = false; float attackMs = 1.0f, decayMs = 200.0f, sustain = 0.5f, releaseMs = 100.0f; };
    void setAdsr (const Adsr& a) { for (auto& m : melody) m.adsr = a; }

    // The digital drums' pitch and decay are fixed (and undocumented) on the chip.
    struct RhythmVoicing { float kickHz = 100.0f, kickMs = 250.0f, congaHz = 260.0f, congaMs = 180.0f, snareHz = 300.0f, snareMs = 130.0f, closedMs = 45.0f, openMs = 300.0f; };
    void setRhythmVoicing (const RhythmVoicing& v) { voicing = v; }

    // Not on the chip: moves drums that are already sounding.
    void setRhythmPitch (float hz) { for (int i : { bd, conga, sd }) rhythm[(size_t) i].increment = (float) (hz / nativeRate); }

    // Not on the chip: the speed of the drums' noise, 1 being its own.
    void setNoiseRate (float r) { noiseRate = std::clamp (r, 0.001f, 6.0f); }

    void write (int address, int data)
    {
        data &= 0x7f;
        const int index = address & 3;
        auto& m = melody[(size_t) index];
        switch (address & 0xfc)
        {
            case 0x80:
                m.divider = (m.divider & 0x380) | data;
                m.updateIncrement();
                break;

            case 0x84:
            {
                m.divider = (m.divider & 0x7f) | ((data & 7) << 7);
                m.octave = (data >> 3) & 3;
                m.updateIncrement();
                const bool on = (data & 0x40) != 0, damp = (data & 0x20) != 0;
                if (on && ! m.keyOn) m.start();
                if (! on && m.keyOn) m.release();
                if (damp && ! m.damp) m.releaseOver (5.0f);
                m.keyOn = on;
                m.damp = damp;
                break;
            }

            case 0x88:
                m.envelope = (data >> 5) & 3;
                m.sustain = (data & 0x10) != 0;
                m.wave = data & 7;
                break;

            case 0x8c:
                m.volume = (data >> 4) & 3;
                m.pins = data & 0x0f;
                break;

            case 0x90:
                if (data & 0x01) rhythm[bd].start (voicing.kickHz, voicing.kickMs);
                if (data & 0x02) rhythm[conga].start (voicing.congaHz, voicing.congaMs);
                if (data & 0x04) rhythm[sd].start (voicing.snareHz, voicing.snareMs);
                if (data & 0x08) rhythm[hh].start (0.0f, voicing.openMs);
                if (data & 0x10) rhythm[hh].start (0.0f, voicing.closedMs);
                break;

            default: break;
        }
    }

    // Advances one multiplex cycle. pins receives OR1-OR4 (added); the rhythm pins are summed.
    void step (float* pins, float& rhythmOut)
    {
        float drums[4];
        step (pins, drums);
        rhythmOut = drums[0] + drums[1] + drums[2] + drums[3];
    }

    // The same with the drums kept apart: kick, conga, snare, hat.
    void step (float* pins, float (&drums)[4])
    {
        for (auto& m : melody)
        {
            if (m.stage == Stage::off) continue;
            m.phase += m.increment;
            m.advanceEnvelope();
            if (m.volume == 3 || m.pins == 0) continue;

            const float level = (float) waveRom[m.wave][m.phase >> 27] / 32.0f * m.level
                                * (m.volume == 0 ? 1.0f : m.volume == 1 ? 0.5f : 0.25f);
            const float v = quantise (level);
            for (int p = 0; p < 4; ++p)
                if (m.pins & (1 << p)) pins[p] += v;
        }

        if ((snareClock += noiseRate) >= 12.0f) { snareClock -= 12.0f; snareNoise = nextNoise(); }
        if ((hatClock += noiseRate) >= 6.0f)    { hatClock -= 6.0f;    hatNoise = nextNoise(); }

        const float tones[] = { rhythm[bd].step(), rhythm[conga].step() };
        const float snare = rhythm[sd].step();
        drums[0] = quantise (tones[0]);
        drums[1] = quantise (tones[1]);
        drums[2] = quantise (0.5f * (snare + snareNoise * rhythm[sd].level));
        drums[3] = quantise (hatNoise * rhythm[hh].stepLevel());
    }

private:
    enum class Stage { off, attack, decay, hold, fade };
    enum { hh, bd, conga, sd };

    static float perMs (float ms) { return (float) (1000.0 / (nativeRate * ms)); }

    struct Melody
    {
        int divider = 0, octave = 0, extra = 0, wave = 0, envelope = 0, volume = 0, pins = 0;
        bool keyOn = false, damp = false, sustain = false;
        uint32_t phase = 0, increment = 0;
        Stage stage = Stage::off;
        float level = 0.0f, rate = 0.0f;
        Adsr adsr;

        void updateIncrement()
        {
            increment = divider == 0 ? 0u
                : (uint32_t) ((uint64_t (1) << 34) / ((uint64_t) divider << (3 - octave + extra)));
        }

        void start()
        {
            phase = 0;
            if (adsr.enabled) { rate = perMs (std::max (0.02f, adsr.attackMs)); level = 0.0f; stage = Stage::attack; return; }
            switch (envelope)
            {
                case 1:  level = 0.0f; rate = perMs (60.0f);         stage = Stage::attack; break;
                case 3:  level = 1.0f; rate = 0.0f;                  stage = Stage::hold;   break;
                default: level = 1.0f; rate = 0.5f * perMs (60.0f);  stage = Stage::decay;  break;
            }
        }

        void release()
        {
            if (adsr.enabled) { releaseOver (std::max (0.02f, adsr.releaseMs)); return; }
            if (envelope == 0 && sustain) return;             // the one combination that ignores key-off
            if (envelope == 3 && ! sustain) { stage = Stage::off; level = 0.0f; return; }
            releaseOver (sustain ? 1200.0f : envelope == 1 ? 120.0f : 60.0f);
        }

        void releaseOver (float ms)
        {
            if (stage == Stage::off) return;
            rate = level * perMs (ms);
            stage = Stage::fade;
        }

        void advanceEnvelope()
        {
            switch (stage)
            {
                case Stage::attack:
                    if ((level += rate) >= 1.0f) 
                    {
                        level = 1.0f;
                        stage = adsr.enabled ? Stage::decay : Stage::hold;
                        rate = perMs (std::max (0.02f, adsr.decayMs));
                    }
                    break;
                case Stage::decay:
                    if (adsr.enabled)                       // the sustain level follows the knob while held
                    {
                        level = std::max (adsr.sustain, level - rate);
                        break;
                    }
                    if ((level -= rate) <= 0.5f)
                    {
                        level = 0.5f;
                        stage = envelope == 0 ? Stage::fade : Stage::hold;
                        rate = 0.5f * perMs (1200.0f);
                    }
                    break;
                case Stage::fade:
                    if ((level -= rate) <= 0.0f) { level = 0.0f; stage = Stage::off; }
                    break;
                case Stage::off:
                case Stage::hold: break;
            }
        }
    };

    struct Rhythm
    {
        float phase = 0.0f, increment = 0.0f, level = 0.0f, rate = 0.0f;
        void start (float hz, float ms) { phase = 0.0f; increment = (float) (hz / nativeRate); level = 1.0f; rate = perMs (ms); }
        float stepLevel() { return level = std::max (0.0f, level - rate); }
        float step()
        {
            if ((phase += increment) >= 1.0f) phase -= 1.0f;
            stepLevel();
            return phase >= 0.5f ? level : -level;
        }
    };

    float quantise (float v) const { return std::round (std::clamp (v, -1.0f, 1.0f) * dacScale) / dacScale; }

    float nextNoise()
    {
        noise = (noise >> 1) | (((noise ^ (noise >> 5)) & 1u) << 22);
        return (noise & 1u) ? 1.0f : -1.0f;
    }

    // 32 words x 5 timbres, signed 6-bit. 0, 6 and 7 are undefined on the chip (silent).
    static constexpr int8_t waveRom[8][32] = {
        {},
        { -31,-29,-27,-25,-23,-21,-19,-17,-15,-13,-11,-9,-7,-5,-3,-1,1,3,5,7,9,11,13,15,17,19,21,23,25,27,29,31 },
        { -20,-20,-20,-20,-20,-20,-20,-20,4,4,4,4,4,4,4,4 },
        { -25,-25,-25,-25,-25,-25,-25,-25,-25,-25,-25,-25,-25,-25,-25,-25,25,25,25,25,25,25,25,25,25,25,25,25,25,25,25,25 },
        { -30,-30,-30,-30,-30,-30,-30,-30,12,12,12,12,12,12,12,12 },
        { -30,-30,-5,-5,0,0,5,5,10,10,31,31 },
        {}, {}
    };

    std::array<Melody, numVoices> melody {};
    std::array<Rhythm, 4> rhythm {};
    RhythmVoicing voicing;
    uint32_t noise = 0x1234;
    float snareClock = 0.0f, hatClock = 0.0f, noiseRate = 1.0f;
    float snareNoise = 1.0f, hatNoise = 1.0f, dacScale = 64.0f;
};
} // namespace psr
