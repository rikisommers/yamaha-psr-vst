// Everything the original keyboards put around the sound chip, or that you wish they had:
// pitch modulation, a lo-fi converter, and a filter with its own envelope, per voice.
// Order: chip -> resampler -> converter -> filter -> LFO tremolo -> pan.
#pragma once
#include <algorithm>
#include <array>
#include <atomic>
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
    float lfoRate = 5.5f, lfoDelayMs = 0.0f, lfoAttackMs = 0.0f, lfoPitch = 0.0f, lfoFilter = 0.0f, lfoAmp = 0.0f;            // semitones, octaves, 0-1
    float lfoAmount = 1.0f;                     // of all three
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
    float mixEnv = 0.0f;                        // how much of crushMix its envelope controls: 1 all of it, -1 all of it upside down
    float mixAttackMs = 1.0f, mixDecayMs = 300.0f, mixSustain = 0.0f, mixReleaseMs = 200.0f;
    bool mixSmooth = false;                     // off: mix moves in steps of one control block
    float bitsLost = 0.0f;                      // taken off crushBits by the LFOs below, in fractions too
    float pitchMoved = 0.0f, levelLost = 0.0f;  // and what they do to the pitch in semitones, and to the level in dB
    // More LFOs, numbered from 2 on the panel; the first two are there from the start. On the aliasing controls they add between nothing and 'amount',
    // except that for mix they work like its envelope: crushMix is always the most there can be, and 0 is none.
    // For the crusher's rate and bits a positive amount means more crushing, so a lower number; 1 is the whole range.
    struct AliasLfo
    {
        enum Target { none, mix, clock, leak, jitter, crushRate, crushBits };
        int target = none, shape = triangle;    // target: while module is aliasing
        enum Module { aliasing, filter, pitch, oper, otherLfo, source, place };      // source: a drum pad's engine, or one drum of a drum machine, 'op'; place: a pad's level, pan and envelopes
        enum OpTarget { multiple, opPitch, level, attackTime, decayTime, sustainLevel, releaseTime, detune, sustainFade };
        enum LfoTarget { lfoSpeed, lfoDepth };
        int lfo = 0, lfoTarget = lfoSpeed;      // lfo 0 is the one above, the others are aliasLfos[lfo - 1]. It may be this one
        bool on = true;
        bool oneWay = false;                    // from the knob to one side of it, as on the aliasing controls, instead of both ways
        int module = aliasing, filterTarget = 0, op = 0, opTarget = multiple;              // filterTarget: cutoff, resonance
        std::array<int, 3> sourceTarget {};     // one for each engine the pad can have; a drum machine uses the first
        int placeTarget = 0;
        bool aliasOneWay = true;                // the same as oneWay, for the aliasing controls
        float rate = 1.0f, amount = 0.5f;
        bool movesPitch() const { return module == pitch || (module == oper && opTarget == opPitch); }
        float semitones() const { return 24.0f * amount * amount * amount; }               // fine at the low end, for vibrato
        bool sync = false;                      // on: every note restarts it
        float delayMs = 0.0f, attackMs = 0.0f;  // stays at the knob's value, then fades in. Without sync, only from a note played in silence
        bool goesOneWay() const { return module == aliasing ? aliasOneWay : oneWay || (module == oper && opTarget == level); }
        bool reaches (int aliasingTarget) const { return on && module == aliasing && target == aliasingTarget; }
        float fade (float ms) const { return ms < delayMs ? 0.0f : ms - delayMs >= attackMs ? 1.0f : (ms - delayMs) / attackMs; }
    };
    static constexpr size_t moreLfos = 7;
    std::array<AliasLfo, moreLfos> aliasLfos = startingLfos();
    static std::array<AliasLfo, moreLfos> startingLfos() { std::array<AliasLfo, moreLfos> x; for (size_t i = 2; i < moreLfos; ++i) x[i].on = false; return x; }

    // Hosts keep parameters as fractions of their range, so 100 % can come back as 99.99999.
    double clockRatio() const { return std::abs (chipClock - 100.0f) < 0.01f ? 1.0 : std::clamp (chipClock, 5.0f, 200.0f) * 0.01; }
    static float share (float amount, float wave) { return 1.0f - std::max (0.0f, amount) + amount * wave; }     // of crushMix; wave 0-1
    bool moves (int target) const { for (auto& o : aliasLfos) if (o.reaches (target)) return true; return false; }
    // Mix blends towards the clean sound, and at another chip clock that takes a second chip. This says when to run it:
    // early, because it can't join a note halfway without a new attack.
    bool needsCleanChip() const { return clockRatio() != 1.0 || crushMix < 1.0f || mixEnv != 0.0f || moves (AliasLfo::clock) || moves (AliasLfo::mix); }
};

// Transparent below 0.8, then rounds off: experiments shouldn't hurt anyone's ears.
inline float protect (float x)
{
    const float a = std::abs (x);
    if (a <= 0.8f) return x;
    const float y = 0.8f + 0.2f * (1.0f - std::exp (-(a - 0.8f) * 5.0f));
    return x < 0.0f ? -y : y;
}

// What an LFO does to a knob. 'change' is a share of its range.
namespace knob
{
    inline void add (float& x, float change, float lo, float hi)  { x = std::clamp (x + change * (hi - lo), lo, hi); }
    inline void octaves (float& x, float by, float lo, float hi)  { x = std::clamp (x * std::exp2 (by), lo, hi); }
    inline void step (int& x, float change, int lo, int hi)       { x = (int) std::round (std::clamp ((float) x + change * (float) (hi - lo), (float) lo, (float) hi)); }
    // An attenuation or rate that counts the other way; an attack never gets as slow as silence.
    inline void attack (int& x, float change, int fastest)        { const int slowest = std::min (x, 1); step (x, -change, 0, fastest); x = std::max (x, slowest); }
}

inline float lfoValue (int shape, float p, float held)          // -1 to 1
{
    switch (shape)
    {
        case ShapeParams::sine:   return std::sin (2.0f * kPi * p);
        case ShapeParams::saw:    return 1.0f - 2.0f * p;
        case ShapeParams::ramp:   return 2.0f * p - 1.0f;
        case ShapeParams::square: return p < 0.5f ? 1.0f : -1.0f;
        case ShapeParams::random: return held;
        default:                  return p < 0.25f ? 4.0f * p : p < 0.75f ? 2.0f - 4.0f * p : 4.0f * p - 4.0f;
    }
}

// LFO 2 and up, shared by all voices. One that moves another LFO does so a control block later, so they may go in circles. Triangle and sine set out from the knob's own value.
class AliasModulation
{
public:
    struct OpChange { int op = -1, target = 0; float change = 0.0f; };                  // op -1: none
    static constexpr size_t N = ShapeParams::moreLfos;
    std::array<OpChange, N> ops {};                             // for the core to carry out, after apply()
    void reset() { *this = {}; }
    void noteOn (const ShapeParams& p, bool fromSilence)
    {
        for (size_t i = 0; i < N; ++i)
        {
            const auto& o = p.aliasLfos[i];
            if (o.sync) phase[i] = 0.0f;
            if (o.sync || (fromSilence && o.delayMs + o.attackMs > 0.0f)) age[i] = cycles[i] = 0.0f;
        }
    }
    struct Position { float ms = 0.0f, cycles = 0.0f, phase = 0.0f, held = 0.0f, amount = 0.0f; };     // since it started; whole cycles since the delay; amount as other LFOs have it
    Position position (size_t i) const { return { age[i], cycles[i], phase[i], held[i], amounts[i] }; }
    ShapeParams apply (ShapeParams p, float ms)
    {
        auto lfos = p.aliasLfos;
        const auto pushed = push;
        push = {};
        for (size_t i = 0; i < N; ++i)
        {
            auto& o = lfos[i];
            ops[i].op = -1;
            if (! o.on) { phase[i] = held[i] = age[i] = cycles[i] = amounts[i] = 0.0f; continue; }
            if (const auto& by = pushed[i + 1]; by.rate != 0.0f)   o.rate = std::clamp (o.rate * std::exp2 (10.0f * by.rate), 0.02f, 60.0f);
            if (const auto& by = pushed[i + 1]; by.amount != 0.0f) o.amount = std::clamp (o.amount + 2.0f * by.amount, -1.0f, 1.0f);
            amounts[i] = o.amount;
            const bool waiting = age[i] < o.delayMs;
            const float fade = o.fade (age[i]);
            age[i] += ms;
            if (o.module != ShapeParams::AliasLfo::aliasing)
            {
                const float x = change (o, phase[i], held[i]) * fade;
                if (o.module == ShapeParams::AliasLfo::pitch)    p.pitchMoved += x;
                else if (o.module == ShapeParams::AliasLfo::oper)
                {
                    size_t same = 0;                            // one that is already moving the same thing
                    while (same < i && (ops[same].op != o.op || ops[same].target != o.opTarget)) ++same;
                    if (same < i) ops[same].change += x; else ops[i] = { o.op, o.opTarget, x };
                }
                else if (o.module == ShapeParams::AliasLfo::source || o.module == ShapeParams::AliasLfo::place) ops[i] = { o.op, (int) i, x };
                else if (o.module == ShapeParams::AliasLfo::otherLfo)
                {
                    auto& to = push[(size_t) std::clamp (o.lfo, 0, (int) N)];
                    (o.lfoTarget == ShapeParams::AliasLfo::lfoSpeed ? to.rate : to.amount) += x;
                }
                else if (o.filterTarget == 0)                    p.cutoff = std::clamp (p.cutoff * std::exp2 (10.0f * x), 20.0f, 20000.0f);
                else                                             p.resonance = std::clamp (p.resonance + x, 0.0f, 1.0f);
            }
            o.amount *= fade;
            const float add = change (o, phase[i], held[i]);
            switch (o.module == ShapeParams::AliasLfo::aliasing ? o.target : ShapeParams::AliasLfo::none)
            {
                case ShapeParams::AliasLfo::mix:    p.crushMix = o.goesOneWay() ? p.crushMix * (1.0f - std::max (0.0f, o.amount) + add) : std::clamp (p.crushMix + add, 0.0f, 1.0f); break;
                case ShapeParams::AliasLfo::clock:  p.chipClock = std::clamp (p.chipClock + 100.0f * add, 5.0f, 200.0f); break;
                case ShapeParams::AliasLfo::leak:   p.leak = std::clamp (p.leak + add, 0.0f, 1.0f); break;
                case ShapeParams::AliasLfo::jitter: p.crushJitter = std::clamp (p.crushJitter + add, 0.0f, 1.0f); break;
                case ShapeParams::AliasLfo::crushRate:  p.crushRate = std::clamp (p.crushRate * std::pow (0.01f, add), 500.0f, 50000.0f); break;
                case ShapeParams::AliasLfo::crushBits:   p.bitsLost += 15.0f * add; break;
                default: break;
            }
            if (waiting && o.sync) continue;
            if ((phase[i] += o.rate * ms * 0.001f) >= 1.0f)
            {
                if (! waiting) cycles[i] += std::floor (phase[i]);
                phase[i] -= std::floor (phase[i]);
                random = random * 1664525u + 1013904223u;
                held[i] = (float) (random >> 16) / 32767.5f - 1.0f;
            }
        }
        if (push[0].rate != 0.0f) p.lfoRate = std::clamp (p.lfoRate * std::exp2 (10.0f * push[0].rate), 0.05f, 60.0f);
        if (push[0].amount != 0.0f)                             // its three depths, in proportion
        {
            const float scale = std::max (0.0f, 1.0f + push[0].amount);
            p.lfoPitch = std::min (p.lfoPitch * scale, 24.0f); p.lfoFilter = std::min (p.lfoFilter * scale, 5.0f); p.lfoAmp = std::min (p.lfoAmp * scale, 1.0f);
        }
        return p;
    }
    // Semitones for a pitch, otherwise a share of the knob's range. Swings both ways by up to
    // half of it, or with oneWay from the knob to one side by up to all of it. Levels: they go down from the knob, by up to all of it, or up if the amount is negative.
    static float change (const ShapeParams::AliasLfo& o, float phase, float held)
    {
        if (o.goesOneWay()) return offset (o, phase, held, o.movesPitch() ? o.semitones() : o.amount);
        return (o.movesPitch() ? o.semitones() : 0.5f * o.amount) * lfoValue (o.shape, phase, held);
    }
    // From 0 to 'amount'.
    static float offset (const ShapeParams::AliasLfo& o, float phase, float held) { return offset (o, phase, held, o.amount); }
    static float offset (const ShapeParams::AliasLfo& o, float phase, float held, float size)
    {
        const float at = o.shape == ShapeParams::triangle || o.shape == ShapeParams::sine ? phase + 0.75f : phase;
        return size * (0.5f + 0.5f * lfoValue (o.shape, at - std::floor (at), held));
    }
private:
    struct Push { float rate = 0.0f, amount = 0.0f; };
    std::array<Push, N + 1> push {};                            // from the last control block: what LFOs do to LFO 1, 2, 3...
    std::array<float, N> phase {}, held {}, age {}, cycles {}, amounts {};
    uint32_t random = 0x7654321u;
};

// The output of a chip with all its aliasing, and beside it the same notes without any.
template <int N>
class ChipOutput
{
public:
    void reset() { aliased.reset(); plain.reset(); twin = apart = false; }

    // True when the clean chip has to be started, with whatever notes are being held.
    bool configure (double nativeRate, double rate, const ShapeParams& s)
    {
        const double clock = clockRatio (s);
        aliased.configure (nativeRate, clock, rate, (ResampleMode) s.resampleMode, s.leak);
        plain.configure (nativeRate, 1.0, rate, ResampleMode::clean, 0.0f);
        const bool was = twin;
        if (! apart && clock != 1.0) { apart = true; plain.follow (aliased); }
        twin = apart || s.needsCleanChip();
        differs = apart || s.resampleMode != 0 || s.leak > 0.0f;
        return twin && ! was;
    }
    static double clockRatio (const ShapeParams& s) { return s.clockRatio(); }
    bool runsClean() const { return twin; }
    // Before a fresh note: if the clock is back to normal, one chip will do for both again, exactly in step.
    void rejoin (const ShapeParams& s) { if (s.clockRatio() == 1.0 && ! s.moves (ShapeParams::AliasLfo::clock)) apart = false; }

    // Both ticks add one native-rate sample to each channel of a zeroed frame.
    template <typename Tick, typename CleanTick>
    void next (Tick&& tick, CleanTick&& cleanTick, float* wet, float* dry)
    {
        const bool idle = twin && ! apart;                      // at the same clock both chips would say the same
        aliased.next ([&] (float* f) { tick (f); if (idle) { float unused[N] {}; cleanTick (unused); } }, wet);
        if (apart)        plain.next (cleanTick, dry);
        else if (differs) plain.read (aliased, dry);
        else              std::copy_n (wet, N, dry);
    }
    // The same, already mixed.
    template <typename Tick, typename CleanTick>
    void next (Tick&& tick, CleanTick&& cleanTick, float* out, float mix)
    {
        float dry[N];
        next (tick, cleanTick, out, dry);
        if (differs) for (int i = 0; i < N; ++i) out[i] = dry[i] + mix * (out[i] - dry[i]);
    }

private:
    Resampler<N> aliased, plain;
    bool twin = false, apart = false, differs = false;
};

// LFO 1 on a note of this age: nothing during the delay, then in over the attack.
inline float lfoFade (float ms, float delayMs, float attackMs)
{
    if (delayMs >= 1.0f && ms < delayMs) return 0.0f;
    return attackMs < 1.0f ? 1.0f : std::clamp (ms / attackMs - (delayMs < 1.0f ? 0.0f : delayMs / attackMs), 0.0f, 1.0f);
}

template <int N>
class VoiceShaper
{
public:
    static constexpr int controlBlock = 16;
    enum Stage { idle, attack, decay, release };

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
        s.age = s.mixAge = 0.0f;
        if (p.lfoSync) s.lfoPhase = 0.0f;
    }

    void noteOff (int v) { if (auto& s = voices[(size_t) v]; s.stage != idle && s.stage != release) { s.stage = s.mixStage = release; s.mixAge = 0.0f; } }

    // Advances modulation by one control block.
    void control (const ShapeParams& p)
    {
        const float ms = 1000.0f * controlBlock / rate;
        const auto towards = [ms] (float timeMs) { return 1.0f - std::exp (-ms * 4.0f / std::max (0.1f, timeMs)); };
        const float glideStep = towards (p.glideMs), pitchStep = towards (p.pitchEnvMs), decayStep = towards (p.decayMs), releaseStep = towards (p.releaseMs),
                    mixDecayStep = towards (p.mixDecayMs), mixReleaseStep = towards (p.mixReleaseMs);

        targetGain = std::pow (10.0f, p.level / 20.0f);
        const float lost = p.levelLost > 0.0f ? std::pow (10.0f, -p.levelLost / 20.0f) : 1.0f;
        if (gain < 0.0f) gain = targetGain;
        drive = p.overflow == ShapeParams::none ? 1.0f : std::pow (10.0f, p.driveDb / 20.0f);
        crushStep = p.crushRate >= 49999.0f ? 2.0f : std::min (1.0f, p.crushRate / rate);
        const float bits = std::max (1.0f, (float) p.crushBits - p.bitsLost);
        quantiseSteps = bits >= 16.0f ? 0.0f : std::exp2 (bits - 1.0f);
        prefilterCoeff = 1.0f - std::exp (-2.0f * kPi * 0.4f * std::min (1.0f, crushStep));

        for (int v = 0; v < N; ++v)
        {
            auto& s = voices[(size_t) v];
            s.glide -= s.glide * glideStep;
            s.pitchEnv -= s.pitchEnv * pitchStep;
            s.age += ms;

            advance (s.stage, s.env, ms / std::max (0.1f, p.attackMs), p.sustain, decayStep, releaseStep);
            const auto before = s.mixStage;
            s.mixAge += ms;
            advance (s.mixStage, s.mixEnv, ms / std::max (0.1f, p.mixAttackMs), p.mixSustain, mixDecayStep, mixReleaseStep);
            if (s.mixStage != before) s.mixAge = 0.0f;
            s.mixTarget = std::clamp (p.crushMix * ShapeParams::share (p.mixEnv, s.mixEnv), 0.0f, 1.0f);
            if (! p.mixSmooth || s.mix < 0.0f) s.mix = s.mixTarget;

            s.lfoPhase += p.lfoRate * ms * 0.001f;
            if (s.lfoPhase >= 1.0f)
            {
                s.lfoPhase -= std::floor (s.lfoPhase);
                random = random * 1664525u + 1013904223u;
                s.held = linked && v > 0 ? voices[0].held : (float) (random >> 16) / 32767.5f - 1.0f;
            }
            const float fade = lfoFade (s.age, p.lfoDelayMs, p.lfoAttackMs);
            const float raw = lfoValue (p.lfoShape, s.lfoPhase, s.held), lfo = raw * fade * p.lfoAmount;

            s.pitch = s.note + s.glide + (float) (12 * p.octave + p.semitone) + p.fine * 0.01f + bend * (float) p.bendRange
                    + s.pitchEnv * p.pitchEnv + lfo * p.lfoPitch + raw * wheel * 0.5f + p.pitchMoved;
            s.ampTarget = (1.0f - fade * p.lfoAmount * p.lfoAmp * (0.5f - 0.5f * raw)) * lost;

            const float octaves = p.filterEnv * s.env + p.keyTrack * (s.note - 60.0f) / 12.0f
                                + p.filterVelocity * (s.velocity - 1.0f) + lfo * p.lfoFilter;
            const float hz = std::clamp (p.cutoff * std::exp2 (octaves), 20.0f, std::min (20000.0f, rate * 0.45f));
            s.cutoff = hz;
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

    // Where the filter is, with everything that moves it; and LFO 1, for the display.
    float cutoff (int v) const { return voices[(size_t) v].cutoff; }
    struct LfoState { float ms = 0.0f, phase = 0.0f, held = 0.0f; };                    // ms since the note
    LfoState lfo (int v) const { const auto& s = voices[(size_t) v]; return { s.age, s.lfoPhase, s.held }; }
    float mix (int v) const { return std::max (0.0f, voices[(size_t) v].mixTarget); }
    struct MixEnvelope { int stage = idle; float ms = 0.0f, level = 0.0f; };            // ms since the stage began
    MixEnvelope mixEnvelope (int v) const { const auto& s = voices[(size_t) v]; return { s.mixStage, s.mixAge, s.mixEnv }; }
    float pitch (int v) const { return voices[(size_t) v].pitch; }      // MIDI note number, all modulation applied

    // 'dry' is what Mix at 0 gives, and 'wet' goes through the converter.
    void process (const float* wet, const float* dry, float& left, float& right)
    {
        const bool sample = crushClock();
        float l = 0.0f, r = 0.0f;
        for (int v = 0; v < N; ++v)
        {
            auto& s = voices[(size_t) v];
            const float x = shape (s, wet[v], dry[v], sample);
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
        for (int v = 0; v < N; ++v) x[v] = shape (voices[(size_t) v], x[v], x[v], sample);
    }

private:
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
        float lfoPhase = 0.0f, held = 0.0f, cutoff = 0.0f, amp = 1.0f, ampTarget = 1.0f, g = -1.0f, gTarget = 0.1f;
        float a1 = 0.0f, a2 = 0.0f, b1 = 0.0f, b2 = 0.0f, pre1 = 0.0f, pre2 = 0.0f, crushed = 0.0f, left = 1.0f, right = 1.0f;
        float mix = -1.0f, mixTarget = 1.0f, mixEnv = 0.0f, mixAge = 0.0f;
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

    float shape (Voice& s, float x, float dry, bool sample)
    {
        constexpr float smooth = 1.0f / controlBlock;
        if (prefilter)
        {
            s.pre1 += prefilterCoeff * (x - s.pre1);
            s.pre2 += prefilterCoeff * (s.pre1 - s.pre2);
        }
        if (sample) s.crushed = convert (prefilter ? s.pre2 : x);
        if (mixSmooth) s.mix += (s.mixTarget - s.mix) * smooth;
        x = dry + s.mix * (s.crushed - dry);

        s.g += (s.gTarget - s.g) * smooth;
        s.amp += (s.ampTarget - s.amp) * smooth;
        if (filterType != ShapeParams::off) x = filter (s, x);
        return x * s.amp;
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
        store (controls, { shaper.cutoff (0), shaper.mix (0), s.chipClock, s.leak, s.crushJitter, s.crushRate, std::clamp ((float) s.crushBits - s.bitsLost, 1.0f, 16.0f) });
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
} // namespace psr
