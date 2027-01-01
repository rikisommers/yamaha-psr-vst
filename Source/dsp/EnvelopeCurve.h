// The shapes of the envelopes, for drawing. Each function describes one note: key down, held for a
// while, key up. Not used for sound; the tests compare the curves with what the chips really do.
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>
#include "DsgCore.h"
#include "FmChips.h"

namespace psr
{
struct EnvelopeCurve
{
    struct Point { float seconds, level; };                     // level 0-1; for the FM chips 1 is full and 0 is range dB below
    static constexpr float range = 48.0f, longest = 4.0f;       // no part is drawn for more than this many seconds
    std::vector<Point> points;                                  // joined by straight lines
    float keyUp = -1.0f;                                        // -1: the sound doesn't wait for the key

    float end() const { return points.empty() ? 0.0f : points.back().seconds; }
    float at (float t) const
    {
        for (size_t i = 1; i < points.size(); ++i)
            if (t < points[i].seconds)
            {
                const auto &a = points[i - 1], &b = points[i];
                return a.level + (b.level - a.level) * std::clamp ((t - a.seconds) / std::max (1e-9f, b.seconds - a.seconds), 0.0f, 1.0f);
            }
        return points.empty() ? 0.0f : points.back().level;
    }
    void add (float seconds, float level) { points.push_back ({ seconds, level }); }
    void approach (float target, float ms, float seconds)       // exponential, as VoiceShaper does it: 98% there after ms
    {
        const auto from = points.back();
        for (int i = 1; i <= 24; ++i)
        {
            const float t = seconds * (float) (i * i) / 576.0f;
            add (from.seconds + t, target + (from.level - target) * std::exp (-4000.0f * t / std::max (0.1f, ms)));
        }
    }
};

// Filter and mix envelopes. A negative release means there is no key-up.
inline EnvelopeCurve timedCurve (float attackMs, float decayMs, float sustain, float releaseMs)
{
    EnvelopeCurve c;
    c.add (0, 0);
    c.add (std::max (0.1f, attackMs) * 0.001f, 1);
    c.approach (sustain, decayMs, decayMs * 0.0013f);
    if (releaseMs < 0.0f) return c;
    c.keyUp = c.end() * 1.15f;
    c.add (c.keyUp, c.points.back().level);
    c.approach (0, releaseMs, releaseMs * 0.0013f);
    return c;
}

// A Drum Designer pad's amp envelope. A negative decay means it never fades, and a negative release that it ignores the key.
inline EnvelopeCurve holdCurve (float attackMs, float holdMs, float decayMs, float releaseMs = -1.0f)
{
    EnvelopeCurve c;
    c.add (0, attackMs < 0.1f ? 1.0f : 0.0f);
    c.add (attackMs * 0.001f, 1);
    c.add (c.end() + holdMs * 0.001f, 1);
    if (decayMs < 0.0f) c.add (c.end() + std::max (0.2f, c.end()), 1);
    else                c.approach (0, decayMs, decayMs * (releaseMs < 0.0f ? 0.0013f : 0.0002f));       // let go on the way down
    if (releaseMs < 0.0f) return c;
    c.keyUp = c.end();
    c.approach (0, releaseMs, releaseMs * 0.0013f);
    return c;
}

// The Rhythmic 6: four fixed envelopes and an ADSR, all made of straight lines.
inline EnvelopeCurve dsgCurve (const DsgCore::Params& p)
{
    EnvelopeCurve c;
    const float full = 1.0f;
    float release = p.sustain ? 1.2f : p.envelope == 1 ? 0.12f : 0.06f;
    switch (p.envelope)
    {
        case 0:
            c.add (0, full); c.add (0.06f, 0.5f);
            if (p.sustain) { c.add (1.26f, 0); return c; }      // ignores the key
            c.keyUp = 0.6f;
            c.add (c.keyUp, 0.275f);
            break;
        case 1: c.add (0, 0); c.add (0.06f, full); c.keyUp = 0.3f; c.add (c.keyUp, full); break;
        case 2: c.add (0, full); c.add (0.06f, 0.5f); c.keyUp = 0.3f; c.add (c.keyUp, 0.5f); break;
        case 3: c.add (0, full); c.keyUp = 0.3f; c.add (c.keyUp, full); if (! p.sustain) release = 0.0f; break;
        default:
            c.add (0, 0);
            c.add (p.attackMs * 0.001f, full);
            c.add (c.end() + p.decayMs * 0.001f * (1.0f - p.sustainLevel), p.sustainLevel);
            c.keyUp = c.end() + std::max (0.05f, 0.3f * c.end());
            c.add (c.keyUp, p.sustainLevel);
            release = p.releaseMs * 0.001f;
            break;
    }
    c.add (c.keyUp + release, 0);
    c.add (c.end() + 0.1f * c.end(), 0);                        // some silence, so that a sudden stop shows
    return c;
}

// ---- The FM chips -----------------------------------------------------------------------------
// Rates are the chips' internal 6-bit ones. Falls are straight lines in dB; rises are curved.
struct FmEnvelope
{
    double clock = 49715.9;                                     // envelope steps per second
    int attack = 60, decay = 32, sustain = 0, release = 32, reverb = -1;    // reverb: takes over from release 18 dB down
    float sustainDb = 6.0f, silentDb = 96.0f;
    int silent = 1023;                                          // where the attack starts, in the chip's own steps
    bool oneShot = false;

    // Average steps per second, each of them 0.09375 dB on the way down
    double speed (int rate) const { return rate <= 0 ? 0.0 : clock * std::exp2 ((rate >> 2) - 11) * (rate >= 60 ? 4 : 4 + (rate & 3)) / 8.0; }

    EnvelopeCurve curve() const
    {
        EnvelopeCurve c;
        const auto level = [] (float db) { return std::clamp (1.0f - db / EnvelopeCurve::range, 0.0f, 1.0f); };
        float t = 0.0f, db = 0.0f;
        // Falls for up to 'limit' seconds, or until 'target' dB down.
        const auto fall = [&] (int rate, float target, float limit)
        {
            const float slope = (float) speed (rate) * 0.09375f;
            const float time = slope > 0.0f ? std::min (limit, std::max (0.0f, target - db) / slope) : limit;
            if (db < EnvelopeCurve::range && db + slope * time > EnvelopeCurve::range) c.add (t + (EnvelopeCurve::range - db) / slope, 0);
            t += time;
            db = std::min (target, db + slope * time);
            if (db >= silentDb - 0.01f) db = 96.0f;
            c.add (t, level (db));
        };

        if (attack <= 0) { c.add (0, 0); c.add (1, 0); return c; }              // never starts
        if (attack >= 62) c.add (0, 1);
        else
        {
            const int increment = attack < 48 ? 1 : 1 << ((attack >> 2) - 12);
            const float step = (float) (increment / speed (attack));
            const float stepDb = silent < 1023 ? 0.375f : 0.09375f;
            c.add (0, 0);
            for (int a = silent; a > 0 && t < EnvelopeCurve::longest;)
            {
                a = std::max (0, a + ((~a * increment) >> 4));
                t += step;
                c.add (t, level (stepDb * (float) a));
            }
        }
        fall (decay, std::min (sustainDb, silentDb), EnvelopeCurve::longest);
        if (oneShot) { if (db < silentDb) fall (sustain, silentDb, EnvelopeCurve::longest); return c; }

        const float fade = speed (sustain) > 0.0 ? (float) ((silentDb - db) / (speed (sustain) * 0.09375)) : 0.0f;
        if (db < silentDb) fall (sustain, silentDb, fade > 0.0f ? std::min (2.0f, fade) : std::max (0.15f, 0.4f * t));
        if (db >= silentDb) return c;
        c.keyUp = t;
        if (speed (release) <= 0.0) { fall (0, silentDb, 0.3f * t); return c; }
        if (reverb >= 0 && db < 18.0f) fall (release, 18.0f, EnvelopeCurve::longest);
        fall (reverb >= 0 ? reverb : release, silentDb, EnvelopeCurve::longest);
        return c;
    }
};

// Both at middle C: on a real chip higher notes run faster, by as much as Key Rate says.
inline EnvelopeCurve opqCurve (const OpqOperator& o, bool reverb, double clockRatio)
{
    const auto rate = [ksr = 15 >> (o.keyScaleRate ^ 3)] (int raw) { return raw == 0 ? 0 : std::min (63, raw + ksr); };
    FmEnvelope e;
    e.clock = OpqCore::nativeRate * clockRatio / 3.0;
    e.attack = rate (o.attack * 2);
    e.decay = rate (o.decay * 2);
    e.sustain = rate (o.sustainRate * 2);
    e.release = rate (o.release * 4 + 2);
    e.reverb = reverb ? 20 : -1;
    e.sustainDb = o.sustainLevel == 15 ? 93.0f : 3.0f * (float) o.sustainLevel;
    return e.curve();
}

struct OpllEnvelope { int attack = 15, decay = 8, sustainLevel = 2, release = 7; bool held = false, keyScaleRate = false, carrier = true, chipSustain = false, drum = false; };
inline EnvelopeCurve opllCurve (const OpllEnvelope& o, double clockRatio)
{
    const auto rate = [ksr = o.keyScaleRate ? 7 : 1] (int raw) { return raw == 0 ? 0 : std::min (63, raw * 4 + ksr); };
    FmEnvelope e;
    e.clock = OpllCore::nativeRate * clockRatio;
    e.attack = rate (o.attack);
    e.decay = rate (o.decay);
    e.sustain = o.held ? 0 : rate (o.release);
    e.release = ! o.carrier ? 0 : rate (o.chipSustain ? 5 : o.held ? o.release : 7);     // the modulator doesn't notice key-up
    e.sustainDb = 3.0f * (float) o.sustainLevel;
    e.silentDb = 46.5f;
    e.silent = 127;
    e.oneShot = o.drum;
    return e.curve();
}
} // namespace psr
