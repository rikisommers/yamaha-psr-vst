// Everything the original keyboards put around the sound chip, or that you wish they had:
// pitch modulation, a lo-fi converter, and a filter with its own envelope, per voice.
// Order: chip -> resampler -> converter -> filter -> LFO tremolo -> pan.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include "Resampler.h"

namespace psr
{
struct ShapeParams
{
    // Pitch
    int octave = 0, semitone = 0, bendRange = 2;
    float fine = 0.0f;                          // cents
    float glideMs = 0.0f, pitchEnv = 0.0f, pitchEnvMs = 80.0f;
    // Voices and output
    int voices = 16;
    bool velocity = true;
    float spread = 0.0f, level = -6.0f;         // dB
    // Filter
    enum FilterType { off, lowPass12, lowPass24, bandPass, highPass };
    int filterType = off;
    float cutoff = 2000.0f, resonance = 0.2f, filterEnv = 0.0f, keyTrack = 0.0f, filterVelocity = 0.0f;   // env, velocity: octaves
    float attackMs = 1.0f, decayMs = 300.0f, sustain = 0.0f, releaseMs = 200.0f;
    // LFO
    enum LfoShape { triangle, sine, saw, ramp, square, random };
    int lfoShape = triangle;
    float lfoRate = 5.5f, lfoDelayMs = 0.0f, lfoPitch = 0.0f, lfoFilter = 0.0f, lfoAmp = 0.0f;            // semitones, octaves, 0-1
    bool lfoSync = true;
    // Aliasing
    float chipClock = 100.0f;                   // percent
    int resampleMode = 0;                       // ResampleMode
    float leak = 0.0f;
    float crushRate = 50000.0f;                 // 50 kHz = bypass
    bool crushPrefilter = false;
    int crushBits = 16;                         // 16 = bypass
    float crushJitter = 0.0f, driveDb = 0.0f, crushMix = 1.0f;
    enum Overflow { none, clip, wrap, fold };
    int overflow = none;
    float mixEnv = 0.0f;                        // -1 to 1, added to crushMix by its own envelope on every note
    float mixAttackMs = 1.0f, mixDecayMs = 300.0f, mixSustain = 0.0f, mixReleaseMs = 200.0f;
    bool mixSmooth = false;                     // off: mix moves in steps of one control block
};

// Transparent below 0.8, then rounds off: experiments shouldn't hurt anyone's ears.
inline float protect (float x)
{
    const float a = std::abs (x);
    if (a <= 0.8f) return x;
    const float y = 0.8f + 0.2f * (1.0f - std::exp (-(a - 0.8f) * 5.0f));
    return x < 0.0f ? -y : y;
}

template <int N>
class VoiceShaper
{
public:
    static constexpr int controlBlock = 16;

    void prepare (double sampleRate)
    {
        rate = (float) sampleRate;
        for (auto& d : dc) d.prepare (sampleRate);
        reset();
    }

    void reset()
    {
        voices.fill ({});
        crushPhase = 1.0f;
        bend = wheel = 0.0f;
        lastPitch = -1000.0f;
        gain = -1.0f;
        for (auto& d : dc) d.reset();
    }

    void link() { linked = true; }              // voices are channels of one sound: random LFO steps move them together
    void setBend (float normalised) { bend = normalised; }
    void setWheel (float w)         { wheel = w; }

    void noteOn (int v, float note, float velocity, const ShapeParams& p)
    {
        auto& s = voices[(size_t) v];
        s.note = note;
        s.velocity = velocity;
        s.glide = p.glideMs > 0.5f && lastPitch > -999.0f ? lastPitch - note : 0.0f;
        lastPitch = note;
        s.pitchEnv = 1.0f;
        s.stage = s.mixStage = attack;
        s.age = 0.0f;
        if (p.lfoSync) s.lfoPhase = 0.0f;
    }

    void noteOff (int v) { if (auto& s = voices[(size_t) v]; s.stage != idle) s.stage = s.mixStage = release; }

    // Advances modulation by one control block.
    void control (const ShapeParams& p)
    {
        const float ms = 1000.0f * controlBlock / rate;
        const auto towards = [ms] (float timeMs) { return 1.0f - std::exp (-ms * 4.0f / std::max (0.1f, timeMs)); };
        const float glideStep = towards (p.glideMs), pitchStep = towards (p.pitchEnvMs), decayStep = towards (p.decayMs), releaseStep = towards (p.releaseMs),
                    mixDecayStep = towards (p.mixDecayMs), mixReleaseStep = towards (p.mixReleaseMs);

        targetGain = std::pow (10.0f, p.level / 20.0f);
        if (gain < 0.0f) gain = targetGain;
        drive = p.overflow == ShapeParams::none ? 1.0f : std::pow (10.0f, p.driveDb / 20.0f);
        crushStep = p.crushRate >= 49999.0f ? 2.0f : std::min (1.0f, p.crushRate / rate);
        quantiseSteps = p.crushBits >= 16 ? 0.0f : (float) (1 << (p.crushBits - 1));
        prefilterCoeff = 1.0f - std::exp (-2.0f * kPi * 0.4f * std::min (1.0f, crushStep));

        for (int v = 0; v < N; ++v)
        {
            auto& s = voices[(size_t) v];
            s.glide -= s.glide * glideStep;
            s.pitchEnv -= s.pitchEnv * pitchStep;
            s.age += ms;

            advance (s.stage, s.env, ms / std::max (0.1f, p.attackMs), p.sustain, decayStep, releaseStep);
            advance (s.mixStage, s.mixEnv, ms / std::max (0.1f, p.mixAttackMs), p.mixSustain, mixDecayStep, mixReleaseStep);
            s.mixTarget = std::clamp (p.crushMix + p.mixEnv * s.mixEnv, 0.0f, 1.0f);
            if (! p.mixSmooth || s.mix < 0.0f) s.mix = s.mixTarget;

            s.lfoPhase += p.lfoRate * ms * 0.001f;
            if (s.lfoPhase >= 1.0f)
            {
                s.lfoPhase -= std::floor (s.lfoPhase);
                random = random * 1664525u + 1013904223u;
                s.held = linked && v > 0 ? voices[0].held : (float) (random >> 16) / 32767.5f - 1.0f;
            }
            const float fade = p.lfoDelayMs < 1.0f ? 1.0f : std::clamp (s.age / p.lfoDelayMs - 1.0f, 0.0f, 1.0f);
            const float raw = lfoValue (p.lfoShape, s), lfo = raw * fade;

            s.pitch = s.note + s.glide + (float) (12 * p.octave + p.semitone) + p.fine * 0.01f + bend * (float) p.bendRange
                    + s.pitchEnv * p.pitchEnv + lfo * p.lfoPitch + raw * wheel * 0.5f;
            s.ampTarget = 1.0f - fade * p.lfoAmp * (0.5f - 0.5f * raw);

            const float octaves = p.filterEnv * s.env + p.keyTrack * (s.note - 60.0f) / 12.0f
                                + p.filterVelocity * (s.velocity - 1.0f) + lfo * p.lfoFilter;
            const float hz = std::clamp (p.cutoff * std::exp2 (octaves), 20.0f, std::min (20000.0f, rate * 0.45f));
            s.gTarget = std::tan (kPi * hz / rate);
            if (s.g < 0.0f) s.g = s.gTarget;

            const float place = N == 1 ? 0.0f : (v % 2 ? 1.0f : -1.0f) * (1.0f - (float) (v / 2) / (float) ((N + 1) / 2));
            s.left = 1.0f - p.spread * std::max (0.0f, place);
            s.right = 1.0f + p.spread * std::min (0.0f, place);
        }
        damping = 2.0f - 1.97f * std::sqrt (std::clamp (p.resonance, 0.0f, 1.0f));
        filterType = p.filterType;
        overflow = p.overflow;
        prefilter = p.crushPrefilter && crushStep < 1.0f;
        jitter = p.crushJitter;
        mixSmooth = p.mixSmooth;
    }

    float pitch (int v) const { return voices[(size_t) v].pitch; }      // MIDI note number, all modulation applied

    void process (const float* in, float& left, float& right)
    {
        const bool sample = crushClock();
        float l = 0.0f, r = 0.0f;
        for (int v = 0; v < N; ++v)
        {
            auto& s = voices[(size_t) v];
            const float x = shape (s, in[v], sample);
            l += x * s.left;
            r += x * s.right;
        }
        gain += (targetGain - gain) * 0.002f;
        left = protect (dc[0] (l * gain));
        right = protect (dc[1] (r * gain));
    }

    // Crusher, filter and tremolo only, in place. With neutral settings the signal passes unchanged.
    void insert (float* x)
    {
        const bool sample = crushClock();
        for (int v = 0; v < N; ++v) x[v] = shape (voices[(size_t) v], x[v], sample);
    }

private:
    enum Stage { idle, attack, decay, release };
    static void advance (Stage& stage, float& env, float attackStep, float sustain, float decayStep, float releaseStep)
    {
        switch (stage)
        {
            case attack:  if ((env += attackStep) >= 1.0f) { env = 1.0f; stage = decay; } break;
            case decay:   env += (sustain - env) * decayStep; break;
            case release: env -= env * releaseStep; break;
            case idle:    break;
        }
    }
    struct Voice
    {
        float note = 60.0f, velocity = 1.0f, pitch = 60.0f, glide = 0.0f, pitchEnv = 0.0f, age = 0.0f, env = 0.0f;
        float lfoPhase = 0.0f, held = 0.0f, amp = 1.0f, ampTarget = 1.0f, g = -1.0f, gTarget = 0.1f;
        float a1 = 0.0f, a2 = 0.0f, b1 = 0.0f, b2 = 0.0f, pre1 = 0.0f, pre2 = 0.0f, crushed = 0.0f, left = 1.0f, right = 1.0f;
        float mix = -1.0f, mixTarget = 1.0f, mixEnv = 0.0f;
        Stage stage = idle, mixStage = idle;
    };

    bool crushClock()                           // true when the converter takes a new sample
    {
        if (crushStep > 1.0f) return true;
        if ((crushPhase += crushStep * wobble) < 1.0f) return false;
        crushPhase -= 1.0f;
        random = random * 1664525u + 1013904223u;
        wobble = 1.0f + jitter * 0.9f * ((float) (random >> 16) / 32767.5f - 1.0f);
        return true;
    }

    float shape (Voice& s, float x, bool sample)
    {
        constexpr float smooth = 1.0f / controlBlock;
        if (prefilter)
        {
            s.pre1 += prefilterCoeff * (x - s.pre1);
            s.pre2 += prefilterCoeff * (s.pre1 - s.pre2);
        }
        if (sample) s.crushed = convert (prefilter ? s.pre2 : x);
        if (mixSmooth) s.mix += (s.mixTarget - s.mix) * smooth;
        x += s.mix * (s.crushed - x);

        s.g += (s.gTarget - s.g) * smooth;
        s.amp += (s.ampTarget - s.amp) * smooth;
        if (filterType != ShapeParams::off) x = filter (s, x);
        return x * s.amp;
    }

    static float lfoValue (int shape, const Voice& s)
    {
        const float p = s.lfoPhase;
        switch (shape)
        {
            case ShapeParams::sine:   return std::sin (2.0f * kPi * p);
            case ShapeParams::saw:    return 1.0f - 2.0f * p;
            case ShapeParams::ramp:   return 2.0f * p - 1.0f;
            case ShapeParams::square: return p < 0.5f ? 1.0f : -1.0f;
            case ShapeParams::random: return s.held;
            default:                  return p < 0.25f ? 4.0f * p : p < 0.75f ? 2.0f - 4.0f * p : 4.0f * p - 4.0f;
        }
    }

    float convert (float x) const
    {
        x *= drive;
        switch (overflow)
        {
            case ShapeParams::clip: x = std::clamp (x, -1.0f, 1.0f); break;
            case ShapeParams::wrap: x -= 2.0f * std::floor ((x + 1.0f) * 0.5f); break;       // two's-complement overflow
            case ShapeParams::fold:
            {
                const float t = (x + 1.0f) * 0.25f;
                x = 1.0f - 4.0f * std::abs (t - std::floor (t) - 0.5f);
                break;
            }
            default: break;
        }
        return quantiseSteps > 0.0f ? std::round (x * quantiseSteps) / quantiseSteps : x;
    }

    // Zero-delay-feedback state variable filter; the 24 dB mode adds a non-resonant second stage.
    float filter (Voice& s, float x) const
    {
        const auto stage = [&s] (float in, float& i1, float& i2, float k, float& band, float& low)
        {
            const float a = 1.0f / (1.0f + s.g * (s.g + k));
            band = a * (i1 + s.g * (in - i2));
            low = i2 + s.g * band;
            i1 = 2.0f * band - i1;
            i2 = 2.0f * low - i2;
            if (std::abs (i1) + std::abs (i2) < 1e-12f) i1 = i2 = 0.0f;
        };
        float band, low;
        stage (x, s.a1, s.a2, damping, band, low);
        switch (filterType)
        {
            case ShapeParams::bandPass: return band * std::max (damping, 0.25f);
            case ShapeParams::highPass: return x - damping * band - low;
            case ShapeParams::lowPass24: { const float first = low; stage (first, s.b1, s.b2, 1.414f, band, low); return low; }
            default: return low;
        }
    }

    std::array<Voice, N> voices {};
    std::array<DcBlocker, 2> dc;
    float rate = 48000.0f, bend = 0.0f, wheel = 0.0f, lastPitch = -1000.0f, gain = -1.0f, targetGain = 0.5f;
    float drive = 1.0f, crushStep = 2.0f, crushPhase = 1.0f, quantiseSteps = 0.0f, prefilterCoeff = 1.0f, jitter = 0.0f, wobble = 1.0f, damping = 1.4f;
    int filterType = 0, overflow = 0;
    bool prefilter = false, linked = false, mixSmooth = false;
    uint32_t random = 0x1234567u;
};
} // namespace psr
