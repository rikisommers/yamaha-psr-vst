// Discrete-transistor percussion: pulse-excited bridged-T resonators and gated LFSR noise.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include "Drums.h"
#include "Resampler.h"

namespace psr
{
struct AnalogDrumParams
{
    float kickTune = 48.0f, kickSweep = 180.0f, kickSweepMs = 40.0f, kickDecayMs = 120.0f, kickClick = 0.3f, kickLevel = 1.0f;
    float snareTune = 185.0f, snareDecayMs = 45.0f, snareNoise = 0.7f, snareNoiseMs = 70.0f, snareTone = 2500.0f, snareLevel = 1.0f;
    struct Tom { float tune, sweep = 1.3f, decayMs = 110.0f, level = 1.0f; };
    std::array<Tom, 3> toms { { { 93.6f }, { 130.0f }, { 182.0f } } };              // low, mid, high
    float hatTone = 6000.0f, hatClosedMs = 25.0f, hatOpenMs = 160.0f, hatLevel = 1.0f;
    float noiseClock = 25000.0f;
};

// 16-bit Galois LFSR. The average over the sample keeps clocks near the host rate from aliasing hard.
struct LfsrNoise
{
    uint16_t lfsr = 0xACE1u;
    float phase = 0.0f, value = 1.0f;

    float next (float step)                                     // step: clocks per sample, at most 1
    {
        const float before = phase;
        if ((phase += step) < 1.0f) return value;
        phase -= 1.0f;
        lfsr = (uint16_t) ((lfsr >> 1) ^ ((0u - (lfsr & 1u)) & 0xB400u));
        const float fresh = (lfsr & 1u) ? 1.0f : -1.0f;
        const float oldPart = (1.0f - before) / step;
        const float out = oldPart * value + (1.0f - oldPart) * fresh;
        value = fresh;
        return out;
    }
};

class AnalogDrumEngine
{
public:
    void prepare (double newRate) { rate = (float) newRate; reset(); }

    void reset()
    {
        kick = {}; snare = {}; toms.fill ({});
        snareNoise = {}; hat = {};
        noise = {};
        update (AnalogDrumParams (params));
    }

    void trigger (Drum d, float velocity)
    {
        const float v = 0.15f + 0.85f * velocity * velocity;
        const auto& p = params;
        switch (d)
        {
            case Drum::kick:      tunedTo[0] = p.kickTune; kick.trigger (rate, p.kickTune, std::max (p.kickTune, p.kickSweep), v); break;
            case Drum::snare:     tunedTo[1] = p.snareTune; snare.trigger (rate, p.snareTune, p.snareTune * 1.5f, v * 0.8f); snareNoise.trigger (v * p.snareNoise, p.snareNoiseMs); break;
            case Drum::rim:       tunedTo[1] = p.snareTune; snare.trigger (rate, p.snareTune * 2.5f, p.snareTune * 2.5f, v * 0.8f); break;
            case Drum::clap:      snareNoise.trigger (v, p.snareNoiseMs * 1.4f); break;
            case Drum::tomLow: case Drum::tomMid: case Drum::tomHigh:
            {
                const auto t = (size_t) d - (size_t) Drum::tomLow;
                tunedTo[2 + t] = p.toms[t].tune;
                toms[t].trigger (rate, p.toms[t].tune, p.toms[t].tune * p.toms[t].sweep, v);
                break;
            }
            case Drum::hatClosed: hat.trigger (v, p.hatClosedMs); break;   // shares one VCA, so closed chokes open
            case Drum::hatOpen:   hat.trigger (v, p.hatOpenMs); break;
            case Drum::cymbal:    hat.trigger (v, p.hatOpenMs * 3.0f); break;
            case Drum::none:      break;
        }
    }

    // With an LFO on a drum's tuning, what is already ringing goes along.
    void follow (const AnalogDrumParams& p)
    {
        const auto to = [] (BridgedT& drum, float& tuned, float hz) { if (hz != tuned && tuned > 0.0f) { drum.retune (drum.target * hz / tuned); tuned = hz; } };
        to (kick, tunedTo[0], p.kickTune);
        to (snare, tunedTo[1], p.snareTune);
        for (size_t t = 0; t < 3; ++t) to (toms[t], tunedTo[2 + t], p.toms[t].tune);
    }

    void update (const AnalogDrumParams& p)
    {
        params = p;
        kick.setup (rate, p.kickSweepMs, p.kickDecayMs);
        snare.setup (rate, 12.0f, p.snareDecayMs);
        for (size_t t = 0; t < 3; ++t) toms[t].setup (rate, 50.0f, p.toms[t].decayMs);
        snareNoise.setup (rate, p.snareTone);
        hat.setup (rate, p.hatTone);
        noiseStep = std::min (1.0f, p.noiseClock / rate);
    }

    // Adds to out: kick, snare, mid tom, hats, low tom, high tom.
    void next (float* out)
    {
        const auto& p = params;

        const float n = noise.next (noiseStep);
        out[0] += kick.next (p.kickClick) * p.kickLevel;
        out[1] += (snare.next (0.1f) + snareNoise.next (n)) * p.snareLevel;
        out[4] += toms[0].next (0.05f) * p.toms[0].level * 0.8f;
        out[2] += toms[1].next (0.05f) * p.toms[1].level * 0.8f;
        out[5] += toms[2].next (0.05f) * p.toms[2].level * 0.8f;
        out[3] += hat.next (n) * p.hatLevel * 0.7f;
    }

    static float decayCoeff (float rate, float ms) { return std::exp (-1000.0f / (rate * std::max (0.1f, ms))); }

    // Zero-delay-feedback SVF band-pass pinged by a ~1 ms pulse. The decay time is held
    // constant during the sweep; Q = pi * f * decay (about 18 for the default kick).
    struct BridgedT
    {
        float target = 100.0f, sweep = 0.0f, sweepCoeff = 0.0f, tau = 0.1f, invRate = 1.0f / 48000.0f;
        float ic1 = 0.0f, ic2 = 0.0f, drive = 0.0f, click = 0.0f;
        int pulse = 0;

        void setup (float rate, float sweepMs, float decayMs)
        {
            invRate = 1.0f / rate;
            sweepCoeff = decayCoeff (rate, sweepMs * 0.4f);     // ~92% settled after sweepMs
            tau = decayMs * 0.001f;
        }

        void trigger (float rate, float hz, float startHz, float level)
        {
            target = hz;
            sweep = startHz - hz;
            const float width = std::min (0.001f, 0.4f / startHz);
            pulse = std::max (1, (int) (width * rate));
            drive = level / (2.0f * std::sin (kPi * startHz * (float) pulse / rate));   // peak ~ level at any pitch
            click = level;
        }

        void retune (float hz) { sweep += target - hz; target = hz; }   // glides there at the sweep rate

        float next (float clickAmount)
        {
            if (pulse == 0 && std::abs (ic1) + std::abs (ic2) < 1e-6f) { ic1 = ic2 = 0.0f; return 0.0f; }
            const float f = std::min (target + sweep, 0.4f / invRate);
            sweep *= sweepCoeff;
            const float in = pulse > 0 ? drive : 0.0f;
            const float leak = pulse > 0 ? click * clickAmount : 0.0f;
            if (pulse > 0) --pulse;

            const float g = std::tan (kPi * f * invRate);
            const float k = std::min (2.0f, 1.0f / (kPi * f * tau));
            const float a1 = 1.0f / (1.0f + g * (g + k));
            const float v1 = a1 * (ic1 + g * (in - ic2));
            const float v2 = ic2 + g * v1;
            ic1 = 2.0f * v1 - ic1;
            ic2 = 2.0f * v2 - ic2;
            return v1 + leak;
        }
    };

    struct NoiseVca
    {
        float env = 0.0f, coeff = 0.0f, rate = 48000.0f, hp = 0.0f, lp = 0.0f;
        void trigger (float level, float ms) { env = level; coeff = decayCoeff (rate, ms); }
        void setup (float newRate, float hz) { rate = newRate; hp = 1.0f - std::exp (-2.0f * kPi * std::min (hz, rate * 0.45f) / rate); }
        float next (float in)
        {
            lp += hp * (in - lp);
            if (env < 1e-5f) return 0.0f;
            const float out = (in - lp) * env;
            env *= coeff;
            return out;
        }
    };

private:
    AnalogDrumParams params;
    BridgedT kick, snare;
    std::array<BridgedT, 3> toms {};
    std::array<float, 5> tunedTo {};                            // kick, snare, toms, when they were last hit
    NoiseVca snareNoise, hat;
    LfsrNoise noise;
    float rate = 48000.0f, noiseStep = 0.5f;
};
} // namespace psr
