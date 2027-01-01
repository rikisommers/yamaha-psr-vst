// Headless checks of the portable DSP layer:  EngineTests [tuning|aliasing|drums|behaviour|designer]
#include "../Source/dsp/ChipSynth.h"
#include "../Source/dsp/DrumDesigner.h"
#include "../Source/dsp/DrumSynths.h"
#include "../Source/dsp/DsgCore.h"
#include "../Source/dsp/EnvelopeCurve.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <new>
#include <string>
#include <vector>

static bool countAllocations = false;
static int allocations = 0;
void* operator new (std::size_t n) { if (countAllocations) ++allocations; if (void* p = std::malloc (n)) return p; throw std::bad_alloc(); }
void operator delete (void* p) noexcept { std::free (p); }
void operator delete (void* p, std::size_t) noexcept { std::free (p); }

using namespace psr;
using Opll = ChipSynth<OpllCore>;
using Opq = ChipSynth<OpqCore>;
using Dsg = ChipSynth<DsgCore>;

static int failures = 0;
static char text[240];
static void check (bool ok, const std::string& what) { std::printf ("%s  %s\n", ok ? "ok  " : "FAIL", what.c_str()); if (! ok) ++failures; }

template <typename Synth>
struct Rig
{
    explicit Rig (const typename Synth::Params& p, double sr = 48000.0) : rate (sr) { synth->setParams (p); synth->prepare (sr); }
    void midi (int a, int b, int c) { synth->midi ((uint8_t) a, (uint8_t) b, (uint8_t) c); }
    std::vector<float> run (double seconds)
    {
        std::vector<float> l ((size_t) (seconds * rate)), r (l.size());
        synth->render (l.data(), r.data(), (int) l.size());
        return l;
    }
    double rate;
    std::unique_ptr<Synth> synth = std::make_unique<Synth>();
};

static float peak (const std::vector<float>& x) { float p = 0; for (float v : x) p = std::max (p, std::abs (v)); return p; }
static float rms (const std::vector<float>& x) { double s = 0; for (float v : x) s += v * v; return (float) std::sqrt (s / (double) x.size()); }

// Power at one frequency (Blackman-windowed single-bin DFT).
static double power (const std::vector<float>& x, double hz, double rate)
{
    double re = 0, im = 0;
    const double n = (double) x.size();
    for (size_t i = 0; i < x.size(); ++i)
    {
        const double u = 2 * M_PI * (double) i / n, w = 0.42 - 0.5 * std::cos (u) + 0.08 * std::cos (2 * u), a = 2 * M_PI * hz / rate * (double) i;
        re += w * x[i] * std::cos (a); im += w * x[i] * std::sin (a);
    }
    return re * re + im * im;
}

static double fundamental (const std::vector<float>& x, double rate, double expected)
{
    double best = expected, bestPower = -1;
    for (double width : { 40.0, 4.0, 0.4 })
    {
        const double centre = best;
        for (int i = -12; i <= 12; ++i)
        {
            const double f = centre * std::exp2 (width * i / 12.0 / 1200.0), p = power (x, f, rate);
            if (p > bestPower) { bestPower = p; best = f; }
        }
    }
    return best;
}

template <typename Synth>
static void tuning (const char* name, typename Synth::Params p)
{
    p.shape.spread = 0;
    for (double clock : { 100.0, 40.0 })
        for (double rate : { 44100.0, 96000.0 })
            for (int note : { 40, 57, 69, 81 })
            {
                p.shape.chipClock = (float) clock;
                Rig<Synth> rig (p, rate);
                rig.midi (0x90, note, 127);
                const float level = rms (rig.run (0.1));
                const double expected = 440.0 * std::exp2 ((note - 69) / 12.0);
                const double cents = 1200.0 * std::log2 (fundamental (rig.run (0.25), rate, expected) / expected);
                std::snprintf (text, sizeof text, "%s note %d @ %.0f, clock %.0f%%: %+.1f cents, rms %.3f", name, note, rate, clock, cents, level);
                check (std::abs (cents) < (clock < 100 ? 6.0 : 3.0) && level > 0.01f, text);
            }
}

// Energy between the harmonics relative to the energy on them, in dB.
template <typename Synth>
static double inharmonic (typename Synth::Params p, int note)
{
    p.shape.spread = 0;
    Rig<Synth> rig (p);
    rig.midi (0x90, note, 127);
    rig.run (0.2);
    const auto x = rig.run (0.17);
    const double f0 = fundamental (x, 48000, 440.0 * std::exp2 ((note - 69) / 12.0));
    double on = 0, off = 0;
    for (int h = 1; h * f0 < 20000; ++h)
    {
        on += power (x, h * f0, 48000);
        for (double d : { 0.12, 0.2, 0.28, 0.36, 0.44, 0.5, 0.56, 0.64, 0.72, 0.8, 0.88 }) off += power (x, (h - 1 + d) * f0 + (h == 1 ? 20 : 0), 48000);
    }
    return 10 * std::log10 (off / on);
}

template <typename Synth>
static void aliasing (const char* name, const typename Synth::Params& base, int note)
{
    const auto measure = [&] (auto edit) { auto p = base; edit (p.shape); return inharmonic<Synth> (p, note); };
    const double clean = measure ([] (ShapeParams&) {});
    const double leak = measure ([] (ShapeParams& s) { s.leak = 1.0f; });
    const double stepped = measure ([] (ShapeParams& s) { s.resampleMode = 2; });
    const double crushed = measure ([] (ShapeParams& s) { s.crushRate = 7000; });
    const double soft = measure ([] (ShapeParams& s) { s.crushRate = 7000; s.crushPrefilter = true; });
    std::snprintf (text, sizeof text, "%s inharmonic energy: clean %.0f dB, leak %.0f, stepped %.0f, crush 7 kHz %.0f, pre-filtered %.0f", name, clean, leak, stepped, crushed, soft);
    check (clean < -45 && stepped > clean + 6 && leak > clean + 3 && crushed > clean + 20 && soft < crushed, text);
}

// Mix at 0 is the clean sound whatever else is set, in every engine, and can be moved during a note.
static void mixCoversEverything()
{
    using Edit = void (*) (ShapeParams&);
    static constexpr std::pair<const char*, Edit> settings[] = {
        { "Chip Clock", [] (ShapeParams& s) { s.chipClock = 23; } }, { "Linear", [] (ShapeParams& s) { s.resampleMode = 1; } }, { "Stepped", [] (ShapeParams& s) { s.resampleMode = 2; } },
        { "Leak", [] (ShapeParams& s) { s.leak = 1; } }, { "Crush Rate", [] (ShapeParams& s) { s.crushRate = 5000; s.crushJitter = 0.5f; } }, { "Overflow", [] (ShapeParams& s) { s.overflow = 2; s.driveDb = 20; } },
        { "all at once", [] (ShapeParams& s) { s.chipClock = 40; s.resampleMode = 2; s.crushRate = 7000; s.crushBits = 6; s.overflow = 3; s.driveDb = 12; } } };
    const auto level = [] (const std::vector<float>& a, const std::vector<float>& b)       // of the difference
    { std::vector<float> d; for (size_t i = 0; i < a.size(); ++i) d.push_back (a[i] - b[i]); return 20 * std::log10 (rms (d) / rms (a) + 1e-9f); };

    const auto each = [&] (const char* engine, auto rig, auto params, auto shapeOf, int note)
    {
        using R = decltype (rig);
        float quietest = 100, loudest = -200;
        for (auto& [name, edit] : settings)
        {
            auto wet = params;
            edit (shapeOf (wet));
            auto dry = wet;
            shapeOf (dry).crushMix = 0;
            const auto play = [&] (const auto& p) { auto r = std::make_unique<R> (p); r->midi (0x90, note, 110); return r->run (0.4); };
            const auto clean = play (params);
            quietest = std::min (quietest, level (clean, play (wet)));
            loudest = std::max (loudest, level (clean, play (dry)));
        }
        std::snprintf (text, sizeof text, "%s: every aliasing control changes the sound (%.0f dB or more), and Mix 0 undoes it (%.0f dB)", engine, quietest, loudest);
        check (quietest > -60 && loudest < -90, text);
    };
    const auto whole = [] (auto& p) -> ShapeParams& { return p.shape; };
    const auto pad = [] (DrumDesigner::Params& p) -> ShapeParams& { return p.pads[0].shape; };
    { Opq::Params p; p.patch = opqPresets[0].patch; each ("YM3806", Rig<Opq> (p), p, whole, 60); }
    { Opll::Params p; each ("YM2413", Rig<Opll> (p), p, whole, 60); }
    { Dsg::Params p; each ("Rhythmic 6", Rig<Dsg> (p), p, whole, 60); }
    { FmDrumParams p; each ("FM drums", Rig<FmDrumSynth> (p), p, whole, 36); }
    { RhythmicDrumParams p; p.analogLevel = -60; p.digitalLevel = 0; each ("Rhythmic 6 digital drums", Rig<RhythmicDrumSynth> (p), p, whole, 36); }
    for (int engine : { PadParams::fm, PadParams::digital })
    {
        DrumDesigner::Params p;
        for (auto& x : p.pads) x.on = false;
        p.pads[0].on = true; p.pads[0].note = 36; p.pads[0].engine = engine; p.pads[0].tune = 200; p.pads[0].shape.level = -6;
        each (engine == PadParams::fm ? "Drum Designer FM pad" : "Drum Designer digital pad", Rig<DrumDesigner> (p), p, pad, 36);
    }

    // The knob is the most there can be: at 0 the envelope and LFOs bring nothing in, and at 1 they need no room made for them.
    {
        Opq::Params plain, mod;
        plain.patch = mod.patch = opqPresets[0].patch;
        float most = -200, least = 100;
        for (float amount : { -1.0f, -0.5f, 0.5f, 1.0f }) for (int how = 0; how < 3; ++how) for (float knob : { 0.0f, 1.0f })
        {
            mod.shape = plain.shape;
            mod.shape.chipClock = 25; mod.shape.crushRate = 6000; mod.shape.crushMix = knob;
            if (how != 1) { mod.shape.mixEnv = amount; mod.shape.mixSustain = 0.5f; }
            if (how != 0) { auto& o = mod.shape.aliasLfos[0]; o.target = ShapeParams::AliasLfo::mix; o.amount = amount; o.rate = 5; }
            Rig<Opq> a (plain), b (mod);
            for (auto* r : { &a, &b }) r->midi (0x90, 60, 110);
            const float d = level (a.run (0.4), b.run (0.4));
            if (knob == 0.0f) most = std::max (most, d); else least = std::min (least, d);
        }
        std::snprintf (text, sizeof text, "with any envelope or LFO, Mix 0 has no effect (%.0f dB) and Mix 1 does (%.0f dB or more)", most, least);
        check (most < -90 && least > -30, text);
    }

    // Turned down in the middle of a note: what's left must be the note as it would have been, not a new attack.
    Opq::Params p, wet;
    p.patch = wet.patch = opqPresets[0].patch;
    for (auto& [name, edit] : settings)
    {
        wet.shape = p.shape;
        edit (wet.shape);
        if (wet.shape.chipClock != 100.0f) continue;            // two chips never run in step
        Rig<Opq> a (p), b (wet);
        for (auto* r : { &a, &b }) { r->midi (0x90, 60, 110); r->run (0.7); }
        wet.shape.crushMix = 0;
        b.synth->setParams (wet);
        a.run (0.2); b.run (0.2);                               // the output's DC blocker settles
        const auto x = a.run (0.2), y = b.run (0.2);
        std::snprintf (text, sizeof text, "Mix turned to 0 during a note, %s: %.0f dB from clean", name, level (x, y));
        check (level (x, y) < -60, text);
    }

    // A chip clock that was moved and put back leaves nothing behind.
    wet.shape = p.shape;
    wet.shape.crushRate = 5000; wet.shape.crushMix = 0.5f;
    auto moved = wet;
    moved.shape.chipClock = 30;
    Rig<Opq> fresh (wet), returned (moved);
    for (auto* r : { &fresh, &returned }) { r->midi (0x90, 60, 110); r->run (0.3); r->midi (0x80, 60, 0); r->run (4); r->synth->setParams (wet); r->run (0.01); }
    for (auto* r : { &fresh, &returned }) r->midi (0x90, 60, 110);
    const auto first = fresh.run (0.4), second = returned.run (0.4);
    const float back = 20 * std::log10 (rms (second) / rms (first));
    std::snprintf (text, sizeof text, "half-mixed sound after moving Chip Clock and putting it back: %+.2f dB", back);
    check (std::abs (back) < 0.2f, text);

    // The algorithm diagram: in every mix of operators, one is heard exactly when the drawn arrows lead from it to the output.
    {
        int right = 0, wrong = 0;
        for (int algorithm = 0; algorithm < 8; ++algorithm)
        {
            std::array<std::vector<float>, 16> sounds;
            for (int on = 0; on < 16; ++on)
            {
                Opq::Params q;
                q.patch.algorithm = algorithm; q.patch.feedback = 0;
                for (int n = 0; n < 4; ++n) { auto& o = q.patch.ops[(size_t) n]; o.mult = n + 1; o.level = on >> n & 1 ? 20 : 127; }
                Rig<Opq> rig (q);
                rig.midi (0x90, 60, 110);
                sounds[(size_t) on] = rig.run (0.05);
            }
            for (int on = 1; on < 16; ++on) for (int n = 0; n < 4; ++n)
            {
                if (! (on >> n & 1)) continue;
                int reached = 1 << n;
                for (int from = 0; from < 4; ++from) for (int to = from + 1; to < 4; ++to)
                    if ((reached >> from & 1) && (on >> to & 1) && opqFeeds (algorithm, from, to)) reached |= 1 << to;
                const auto &a = sounds[(size_t) on], &b = sounds[(size_t) (on & ~(1 << n))];
                float difference = 0;
                for (size_t i = 0; i < a.size(); ++i) difference = std::max (difference, std::abs (a[i] - b[i]));
                ((difference > 0.002f) == ((reached & opqCarriers[algorithm]) != 0) ? right : wrong)++;
            }
        }
        std::snprintf (text, sizeof text, "the algorithm diagram agrees with the sound in %d cases, and not in %d", right, wrong);
        check (wrong == 0 && right == 256, text);
    }

    // LFO 2 and 3 on the rest of the synth: the first half of a square wave must sound like the knob set there by hand.
    {
        using L = ShapeParams::AliasLfo;
        const auto matches = [&] (const char* name, auto params, int module, int target, int op, float amount, auto byHand)
        {
            using Synth = std::conditional_t<std::is_same_v<decltype (params), Opq::Params>, Opq, Opll>;
            params.shape.filterType = ShapeParams::lowPass12; params.shape.cutoff = 1500; params.shape.resonance = 0.3f;
            auto moved = params, set = params;
            auto& o = moved.shape.aliasLfos[1];
            o.module = module; o.op = op; o.amount = amount; o.rate = 1; o.shape = ShapeParams::square; o.sync = true;
            (module == L::filter ? o.filterTarget : o.opTarget) = target;
            byHand (set);
            Rig<Synth> plain (params), a (moved), b (set);
            for (auto* r : { &plain, &a, &b }) r->midi (0x90, 60, 110);
            auto x = a.run (0.3), y = b.run (0.3), z = plain.run (0.3);
            for (auto* r : { &plain, &a, &b }) r->midi (0x80, 60, 0);            // and the release
            for (auto [r, to] : { std::pair { &a, &x }, { &b, &y }, { &plain, &z } }) { const auto more = r->run (0.15); to->insert (to->end(), more.begin(), more.end()); }
            std::snprintf (text, sizeof text, "%s: %.0f dB from the knob set by hand, %.0f dB from no LFO", name, level (y, x), level (z, x));
            check (level (y, x) < -50 && level (z, x) > -30, text);
        };
        const float octave = std::cbrt (0.5f);                  // the amount for 12 semitones
        Opq::Params q;
        q.patch = opqPresets[0].patch;
        q.patch.algorithm = 5;                                  // op 1 modulates, the others are heard
        for (auto& o : q.patch.ops) { o = {}; o.level = 30; o.decay = 20; }          // quick enough to reach the sustain stage
        matches ("LFO 3 on Cutoff", q, L::filter, 0, 0, -0.4f, [] (auto& p) { p.shape.cutoff = 375; });
        matches ("LFO 3 on Resonance", q, L::filter, 1, 0, 1.0f, [] (auto& p) { p.shape.resonance = 0.8f; });
        matches ("LFO 3 on Pitch", q, L::pitch, 0, 0, octave, [] (auto& p) { p.shape.octave = 1; });
        for (int n = 0; n < 4; ++n)
        {
            char name[64];
            const auto each = [&] (const char* what, int target, float amount, auto edit)
            { std::snprintf (name, sizeof name, "LFO 3 on operator %d %s", n + 1, what); matches (name, q, L::oper, target, n, amount, [&] (auto& p) { edit (p.patch.ops[(size_t) n]); }); };
            each ("Multiple", L::multiple, 0.4f, [] (auto& o) { o.mult += 3; });
            each ("Pitch", L::opPitch, octave, [] (auto& o) { o.pitch = 12; });
            each ("Level", L::level, 0.2f, [] (auto& o) { o.level = 55; });
            each ("Attack", L::attackTime, 0.8f, [] (auto& o) { o.attack = 19; });
            each ("Decay", L::decayTime, 0.8f, [] (auto& o) { o.decay = 8; });
            each ("Sustain", L::sustainLevel, -0.8f, [] (auto& o) { o.sustainLevel = 8; });
            each ("Release", L::releaseTime, 0.8f, [] (auto& o) { o.release = 1; });
            each ("Sus Fade", L::sustainFade, -0.8f, [] (auto& o) { o.sustainRate = 12; });
            each ("Detune", L::detune, 1.0f, [] (auto& o) { o.detune = std::min (31, o.detune + 31); });
        }
        Opll::Params m;
        m.patch = OpllPatch::fromRegisters (opllRom[4].registers);
        m.patch.mod = m.patch.car = {};
        m.patch.mod.decay = m.patch.car.decay = 7;
        m.patch.mod.held = false;                               // with Hold on, this chip has no use for a modulator's release
        m.patch.modLevel = 20;
        matches ("LFO 3 on the YM2413's Pitch", m, L::pitch, 0, 0, octave, [] (auto& p) { p.shape.octave = 1; });
        matches ("LFO 3 on the modulator's Multiple", m, L::oper, L::multiple, 0, 0.4f, [] (auto& p) { p.patch.mod.mult = 4; });
        matches ("LFO 3 on the modulator's Pitch", m, L::oper, L::opPitch, 0, octave, [] (auto& p) { p.patch.mod.pitch = 12; });
        matches ("LFO 3 on the modulator's Level", m, L::oper, L::level, 0, -0.2f, [] (auto& p) { p.patch.modLevel = 7; });
        matches ("LFO 3 on the carrier's Multiple", m, L::oper, L::multiple, 1, 0.4f, [] (auto& p) { p.patch.car.mult = 4; });
        matches ("LFO 3 on the carrier's Pitch", m, L::oper, L::opPitch, 1, octave, [] (auto& p) { p.patch.car.pitch = 12; });
        for (int op : { 0, 1 })
        {
            char name[64];
            const auto each = [&] (const char* what, int target, float amount, auto edit)
            { std::snprintf (name, sizeof name, "LFO 3 on the %s's %s", op == 0 ? "modulator" : "carrier", what); matches (name, m, L::oper, target, op, amount, [&] (auto& p) { edit (op == 0 ? p.patch.mod : p.patch.car); }); };
            each ("Attack", L::attackTime, 1.0f, [] (auto& o) { o.attack = 8; });
            each ("Decay", L::decayTime, 0.8f, [] (auto& o) { o.decay = 1; });
            each ("Sustain", L::sustainLevel, -0.8f, [] (auto& o) { o.sustainLevel = 10; });
            each ("Release", L::releaseTime, 0.8f, [] (auto& o) { o.release = 0; });
        }
        m.patch.car.attack = 9;                                 // the level takes a millisecond to settle
        matches ("LFO 3 on the carrier's Level", m, L::oper, L::level, 1, 0.25f, [] (auto& p) { p.shape.level -= 12; });
    }

    // One Way, more LFOs, and LFOs on LFOs
    {
        using L = ShapeParams::AliasLfo;
        Opq::Params q;
        q.patch = opqPresets[0].patch;
        q.patch.algorithm = 5;
        q.patch.ops[1].mult = 0;
        const auto listen = [] (const Opq::Params& p, double skip = 0.0) { Rig<Opq> r (p); r.midi (0x90, 60, 110); if (skip > 0.0) r.run (skip); return r.run (0.3); };
        const auto with = [&] (size_t n, auto edit) { auto p = q; auto& o = p.shape.aliasLfos[n]; o.on = true; o.rate = 1; o.sync = true; o.shape = ShapeParams::square; edit (o); return p; };

        // Triangle on a Multiple of 0: every step up and down in turn, with no gap; both ways it is stuck at 0 half the time.
        for (bool oneWay : { false, true })
        {
            auto p = with (0, [&] (auto& o) { o.shape = ShapeParams::triangle; o.module = L::oper; o.op = 1; o.amount = 1; o.oneWay = oneWay; });
            AliasModulation m;
            m.noteOn (p.shape, true);
            std::array<int, 16> spent {};
            int jumps = 0, last = 0;
            for (int i = 0; i < 1000; ++i)
            {
                m.apply (p.shape, 1.0f);
                auto moved = p;
                OpqCore::modulate (moved, 1, L::multiple, m.ops[0].change);
                const int mult = moved.patch.ops[1].mult;
                jumps += std::abs (mult - last) > 1;
                last = mult;
                ++spent[(size_t) mult];
            }
            std::snprintf (text, sizeof text, "a triangle on Multiple 0, %s: at 0 for %.0f %% of the time, highest %d, %d jumps", oneWay ? "One Way" : "both ways", spent[0] * 0.1, (int) (std::find_if (spent.rbegin(), spent.rend(), [] (int n) { return n > 0; }).base() - spent.begin()) - 1, jumps);
            check (jumps == 0 && (oneWay ? spent[0] < 60 && spent[15] > 20 : spent[0] > 500), text);
        }

        const auto plain = listen (q);
        const auto up = with (1, [] (auto& o) { o.module = L::oper; o.op = 1; o.amount = 0.2f; o.oneWay = true; });
        auto byHand = q; byHand.patch.ops[1].mult = 3;
        std::snprintf (text, sizeof text, "One Way on Multiple, high half: %.0f dB from the knob set by hand", level (listen (byHand), listen (up)));
        check (level (listen (byHand), listen (up)) < -50, text);
        {
            auto p = q; p.shape.filterType = ShapeParams::lowPass12; p.shape.cutoff = 500;
            const auto later = listen (p, 0.55);
            auto& o = p.shape.aliasLfos[0]; o.sync = o.oneWay = true; o.shape = ShapeParams::square; o.rate = 1; o.module = L::filter; o.amount = 0.3f;
            const float back = level (later, listen (p, 0.55));
            o.oneWay = false;
            const float both = level (later, listen (p, 0.55));
            std::snprintf (text, sizeof text, "on Cutoff, low half: %.0f dB from no LFO with One Way, %.0f dB both ways", back, both);
            check (back < -60 && both > -20, text);
        }

        const auto gone = with (5, [] (auto& o) { o.module = L::pitch; o.amount = 0.5f; o.on = false; }), last = with (6, [] (auto& o) { o.module = L::pitch; o.amount = 0.5f; });
        check (listen (gone) == plain && level (plain, listen (last)) > -20, "an LFO that isn't there does nothing; LFO 8 works like the others");

        // A square on LFO 2's Amount and Rate, against LFO 2 with that Amount and Rate
        const auto slow = [] (auto& o) { o.shape = ShapeParams::sine; o.module = L::pitch; o.amount = 0.2f; o.rate = 4; };
        const auto base = with (0, slow);
        for (int target : { (int) L::lfoSpeed, (int) L::lfoDepth })
        {
            auto driven = base, set = base;
            auto& o = driven.shape.aliasLfos[3];
            o.on = o.sync = o.oneWay = true; o.shape = ShapeParams::square; o.rate = 1; o.module = L::otherLfo; o.lfo = 1; o.lfoTarget = target; o.amount = 0.1f;
            if (target == L::lfoSpeed) set.shape.aliasLfos[0].rate = 8; else set.shape.aliasLfos[0].amount = 0.4f;
            const auto x = listen (driven);
            std::snprintf (text, sizeof text, "LFO 5 on LFO 2's %s: %.0f dB from the knob set by hand, %.0f dB from no LFO 5", target == L::lfoSpeed ? "Rate" : "Amount", level (listen (set), x), level (listen (base), x));
            check (level (listen (set), x) < -25 && level (listen (base), x) > level (listen (set), x) + 15, text);
        }
        // LFO 1's depths
        {
            auto p = q; p.shape.lfoPitch = 1; p.shape.lfoRate = 4;
            auto driven = p, set = p; set.shape.lfoPitch = 1.5f;
            auto& o = driven.shape.aliasLfos[0];
            o.sync = o.oneWay = true; o.shape = ShapeParams::square; o.rate = 1; o.module = L::otherLfo; o.lfo = 0; o.lfoTarget = L::lfoDepth; o.amount = 0.5f;
            const auto x = listen (driven);
            std::snprintf (text, sizeof text, "LFO 2 on LFO 1's Amount: %.0f dB from its Pitch set by hand, %.0f dB from no LFO 2", level (listen (set), x), level (listen (p), x));
            check (level (listen (set), x) < -25 && level (listen (p), x) > level (listen (set), x) + 15, text);
        }
        // All seven in a circle and on themselves, as hard as they go
        {
            auto p = q;
            for (size_t n = 0; n < ShapeParams::moreLfos; ++n)
            {
                auto& o = p.shape.aliasLfos[n];
                o.on = true; o.rate = 60; o.amount = n % 2 ? -1.0f : 1.0f; o.shape = (int) n % 6; o.module = L::otherLfo; o.lfo = n == 3 ? 4 : (int) ((n + 1) % 8); o.lfoTarget = (int) n % 2; o.oneWay = n % 3 == 0;
            }
            p.shape.lfoPitch = 12; p.shape.lfoFilter = 3; p.shape.lfoAmp = 1;
            Rig<Opq> a (p), b (p);
            for (auto* r : { &a, &b }) r->midi (0x90, 60, 110);
            const auto x = a.run (3), y = b.run (3);
            float peak = 0; for (float v : x) peak = std::isfinite (v) ? std::max (peak, std::abs (v)) : 99.0f;
            check (x == y && peak > 0.01f && peak <= 1.0f, "LFOs moving each other in a circle stay bounded, and repeat");
        }
    }

    // LFO 2 and 3 with Delay and Attack: nothing until the delay is over, then gradually more
    {
        for (bool sync : { true, false })
        {
            Opq::Params q;
            q.patch = opqPresets[2].patch;
            Rig<Opq> still (q);
            auto& o = q.shape.aliasLfos[0];
            o.target = ShapeParams::AliasLfo::crushBits; o.amount = 0.8f; o.rate = 20; o.delayMs = 300; o.attackMs = 600; o.sync = sync;
            Rig<Opq> late (q);
            const auto next = [&] (double seconds) { const auto a = still.run (seconds), b = late.run (seconds); return level (a, b); };
            next (1);                                           // running free before the note
            for (auto* r : { &still, &late }) r->midi (0x90, 60, 110);
            const float waiting = next (0.29); next (0.06);
            const float early = next (0.1); next (0.5);
            const float full = next (0.3);
            for (auto* r : { &still, &late }) r->midi (0x90, 64, 110);           // a second key, with the first still down
            const float again = next (0.25);
            std::snprintf (text, sizeof text, "LFO Delay and Attack, Key Sync %s: %.0f dB, then %.0f, then %.0f; on a second key %.0f", sync ? "on" : "off", waiting, early, full, again);
            check (waiting < -120 && early > -100 && full > early + 6 && (sync ? again < full - 10 : again > full - 6), text);
        }
    }

    // LFO 2 and 3
    const auto wobble = [&] (int target, float amount, Edit edit)
    {
        Opq::Params q;
        q.patch = opqPresets[2].patch;
        edit (q.shape);
        Rig<Opq> still (q);
        auto& o = q.shape.aliasLfos[1];
        o.target = target; o.amount = amount; o.rate = 1; o.shape = ShapeParams::square;
        Rig<Opq> moving (q);
        for (auto* r : { &still, &moving }) r->midi (0x90, 60, 110);
        const auto on = std::pair { still.run (0.49), moving.run (0.49) };
        still.run (0.25); moving.run (0.25);
        const auto off = std::pair { still.run (0.2), moving.run (0.2) };
        return std::pair { level (on.first, on.second), level (off.first, off.second) };
    };
    const auto mix = wobble (ShapeParams::AliasLfo::mix, 1, [] (ShapeParams& s) { s.crushRate = 5000; });
    const auto leak = wobble (ShapeParams::AliasLfo::leak, 1, [] (ShapeParams&) {});
    const auto jitter = wobble (ShapeParams::AliasLfo::jitter, 1, [] (ShapeParams& s) { s.crushRate = 5000; });
    const auto clock = wobble (ShapeParams::AliasLfo::clock, -0.7f, [] (ShapeParams&) {});
    // From "Off", with nothing else set
    const auto rate = wobble (ShapeParams::AliasLfo::crushRate, 0.5f, [] (ShapeParams&) {}), bits = wobble (ShapeParams::AliasLfo::crushBits, 0.8f, [] (ShapeParams&) {});
    std::snprintf (text, sizeof text, "a square LFO on Crush Rate: %.0f dB of change on its high half, %.0f on its low; on Bits %.0f and %.0f", rate.first, rate.second, bits.first, bits.second);
    check (rate.first > -30 && rate.second < -80 && bits.first > -40 && bits.second < -80, text);
    std::snprintf (text, sizeof text, "a square LFO on Mix leaves the full effect on its high half (%.0f dB off) and takes it away on its low (%.0f dB); Leak %.0f and %.0f; Jitter %.0f; Chip Clock %.0f", mix.first, mix.second, leak.first, leak.second, jitter.first, clock.first);
    check (mix.first < -80 && mix.second > -40 && leak.first > -60 && leak.second < -80 && jitter.first > -40 && clock.first > -40, text);
}

// The graphs' curves against the loudness of a plain sine from the chips, through a note and its release.
static void envelopeCurves()
{
    const auto follow = [] (const char* name, const EnvelopeCurve& curve, double rate, auto tick, auto keyUp)
    {
        const double up = curve.keyUp >= 0 ? curve.keyUp : 1e9, seconds = std::min (3.0f, curve.end());
        std::vector<float> x;
        for (int i = 0; i < (int) (seconds * rate); ++i)
        {
            if (i == (int) (up * rate)) keyUp();
            x.push_back (tick());
        }
        const int window = (int) (rate / 1046.5022);            // two cycles' worth of peaks at 523 Hz
        std::vector<float> loud;
        for (size_t i = 0; i + (size_t) window * 2 < x.size(); i += (size_t) window * 2) { float p = 0; for (int k = 0; k < window * 2; ++k) p = std::max (p, std::abs (x[i + (size_t) k])); loud.push_back (p); }
        const float top = *std::max_element (loud.begin(), loud.end());
        double error = 0; int count = 0;
        for (size_t i = 0; i < loud.size(); ++i)
        {
            const float t = (float) (((double) i + 0.5) * window * 2 / rate), expected = curve.at (t);
            const float got = std::clamp (1.0f + 20.0f * std::log10 (loud[i] / top + 1e-9f) / EnvelopeCurve::range, 0.0f, 1.0f);
            if (expected < 0.15f && got < 0.15f) continue;      // the DACs' own steps get in the way down there
            error += std::abs (got - expected) * EnvelopeCurve::range; ++count;
        }
        error /= std::max (1, count);
        std::snprintf (text, sizeof text, "%s graph: %.1f dB from the chip on average over %.2f s", name, error, seconds);
        check (count > 10 && error < 1.5, text);
    };

    const auto opq = [&] (const char* name, OpqOperator o, bool reverb, double clock)
    {
        OpqCore core;
        OpqCore::Params p;
        p.patch.algorithm = 7; p.patch.feedback = 0; p.reverb = reverb;
        OpqOperator off; off.level = 127;
        p.patch.ops = { off, off, off, o };
        core.reset(); core.setClock (clock); core.setParams (p);
        const double rate = OpqCore::nativeRate * clock;
        core.setPitch (0, 60); core.keyOn (0, 1);
        follow (name, opqCurve (o, reverb, clock), rate, [&] { float f[OpqCore::numVoices] {}; core.tick (f); return f[0]; }, [&] { core.keyOff (0); });
    };
    opq ("YM3806 piano", { 2, 0, 0, 31, 12, 6, 4, 6, 1 }, false, 1);
    opq ("YM3806 pad", { 2, 0, 0, 12, 10, 0, 2, 4, 0 }, false, 1);
    opq ("YM3806 with key rate 3", { 2, 0, 0, 14, 9, 5, 5, 5, 3 }, false, 1);
    opq ("YM3806 reverb", { 2, 0, 0, 25, 14, 0, 2, 9, 0 }, true, 1);

    const auto opll = [&] (const char* name, OpllEnvelope e, double clock)
    {
        OpllCore core;
        OpllCore::Params p;
        p.patch.modLevel = 63; p.patch.feedback = 0; p.patch.mod.attack = 0;
        auto& c = p.patch.car;
        c = {};
        c.mult = 2; c.attack = e.attack; c.decay = e.decay; c.sustainLevel = e.sustainLevel; c.release = e.release; c.held = e.held; c.keyScaleRate = e.keyScaleRate;
        c.halfSine = c.tremolo = c.vibrato = false; c.keyScaleLevel = 0;
        p.sustain = e.chipSustain;
        core.reset(); core.setClock (clock); core.setParams (p);
        core.setPitch (0, 60); core.keyOn (0, 1);
        follow (name, opllCurve (e, clock), OpllCore::nativeRate * clock, [&] { float f[OpllCore::numVoices] {}; core.tick (f); return f[0]; }, [&] { core.keyOff (0); });
    };
    opll ("YM2413 held", { 6, 6, 4, 6, true, false }, 1);
    opll ("YM2413 percussive", { 15, 7, 3, 4, false, true }, 1);
    opll ("YM2413 chip sustain", { 9, 5, 2, 8, true, false, true, true }, 1);
    opll ("YM2413 at half clock", { 8, 8, 4, 7, true, false }, 0.5);

    // The Rhythmic 6's are linear, so compare plain levels.
    for (int envelope = 0; envelope < 5; ++envelope)
        for (bool sustain : { false, true })
        {
            DsgCore::Params p;
            p.envelope = envelope; p.sustain = sustain; p.attackMs = 80; p.decayMs = 300; p.sustainLevel = 0.4f; p.releaseMs = 200;
            const auto curve = dsgCurve (p);
            DsgCore core;
            core.reset(); core.setClock (1); core.setParams (p); core.setPitch (0, 72); core.keyOn (0, 1);
            const double rate = DsgCore::nativeRate;
            const int window = (int) (rate / 261.6), total = (int) (curve.end() * rate), up = curve.keyUp < 0 ? -1 : (int) (curve.keyUp * rate);
            std::vector<float> loud;
            float most = 0;
            for (int i = 0; i < total; ++i)
            {
                if (i == up) core.keyOff (0);
                float f[DsgCore::numVoices] {};
                core.tick (f);
                most = std::max (most, std::abs (f[0]));
                if (i % window == window - 1) { loud.push_back (most); most = 0; }
            }
            const float top = *std::max_element (loud.begin(), loud.end());
            double error = 0;
            for (size_t i = 0; i < loud.size(); ++i) error += std::abs (loud[i] / top - curve.at ((float) (((double) i + 0.5) * window / rate)));
            error /= (double) loud.size();
            std::snprintf (text, sizeof text, "Rhythmic 6 graph, envelope %d%s: %.1f%% from the chip on average", envelope, sustain ? " with Sustain" : "", 100 * error);
            check (error < 0.04, text);
        }

    // The filter's, mix's and pads' run on the same arithmetic as their curves; check the landmarks.
    const auto c = timedCurve (100, 400, 0.5f, 200);
    check (std::abs (c.at (0.05f) - 0.5f) < 0.01f && std::abs (c.at (0.1f) - 1) < 0.01f && std::abs (c.at (0.5f) - 0.509f) < 0.01f && std::abs (c.at (c.keyUp + 0.05f) - 0.18f) < 0.02f && c.at (99) < 0.01f, "filter and mix graphs land where their times say");
}

// The mix envelope: aliasing that fades with each key press, and again on the next one.
static void mixEnvelope()
{
    auto p = Opq::Params {};
    p.patch = opqPresets[0].patch;
    const auto difference = [&] (auto edit)                     // from the plain sound, early in the first note, late in it, early in the second
    {
        auto wet = p;
        edit (wet.shape);
        Rig<Opq> a (p), b (wet);
        std::array<float, 3> out {};
        for (int part = 0; part < 4; ++part)
        {
            if (part % 2 == 0) for (auto* r : { &a, &b }) { r->midi (0x80, 60, 0); r->midi (0x90, 60, 110); }
            auto x = a.run (part % 2 ? 0.5 : 0.04);
            const auto y = b.run (part % 2 ? 0.5 : 0.04);
            const size_t from = part % 2 ? x.size() * 3 / 4 : 0;
            std::vector<float> d;
            for (size_t i = from; i < x.size(); ++i) d.push_back (y[i] - x[i]);
            if (part < 3) out[(size_t) part] = rms (d);
        }
        return out;
    };
    const auto falling = [] (ShapeParams& s) { s.crushRate = 5000; s.mixEnv = 1; s.mixDecayMs = 200; };
    const auto d = difference (falling), smooth = difference ([&] (ShapeParams& s) { falling (s); s.mixSmooth = true; });
    std::snprintf (text, sizeof text, "mix envelope: aliasing %.4f as a key goes down, %.6f once it has decayed, %.4f on the next key", d[0], d[1], d[2]);
    check (d[0] > 0.003f && d[1] < 0.02f * d[0] && d[2] > 0.5f * d[0], text);
    const auto rising = difference ([] (ShapeParams& s) { s.crushRate = 5000; s.crushMix = 1; s.mixEnv = -1; s.mixDecayMs = 200; });
    check (rising[1] > 0.0005f, "a negative amount takes the aliasing away at first, then lets it back");
    check (smooth[0] > 0.003f && smooth != d, "smoothing changes the steps, and is off unless asked for");
    const auto none = difference ([] (ShapeParams& s) { s.mixSmooth = true; });
    check (none[0] == 0 && none[1] == 0, "with neutral aliasing none of this touches the sound");
}

template <typename Synth>
static void drums (const char* kit, const typename Synth::Params& p)
{
    static const std::pair<int, const char*> hits[] = { { 36, "kick" }, { 38, "snare" }, { 37, "rim" }, { 39, "clap" }, { 41, "low tom" }, { 45, "mid tom" }, { 48, "high tom" }, { 42, "closed hat" }, { 46, "open hat" }, { 49, "cymbal" } };
    for (auto& [note, name] : hits)
    {
        Rig<Synth> rig (p);
        rig.run (0.05);
        rig.midi (0x99, note, 120);
        const float first = peak (rig.run (0.1));
        rig.run (0.9);
        rig.midi (0x99, note, 120);
        const float second = peak (rig.run (0.1));
        std::snprintf (text, sizeof text, "%s %s peak %.3f, retrigger %.3f", kit, name, first, second);
        check (first > 0.03f && first <= 1.0f && second > 0.5f * first, text);
    }
}

template <typename Synth>
static void performance (const char* name, typename Synth::Params p)
{
    p.shape.filterType = ShapeParams::lowPass24;
    p.shape.crushRate = 9000;
    if constexpr (std::is_same_v<Synth, FmDrumSynth> || std::is_same_v<Synth, RhythmicDrumSynth>)
        for (auto& fx : p.fx) { fx.filterType = ShapeParams::lowPass24; fx.crushRate = 9000; fx.lfoFilter = 1; }
    Rig<Synth> rig (p, 48000);
    std::vector<float> l (480), r (480);
    allocations = 0;
    countAllocations = true;
    const auto start = std::chrono::steady_clock::now();
    for (int b = 0; b < 300; ++b)
    {
        rig.midi (0x90, 36 + (b * 7) % 48, 100);
        p.shape.chipClock = 60.0f + (float) (b % 100);
        rig.synth->setParams (p);
        rig.synth->render (l.data(), r.data(), 480);
        rig.midi (0x80, 36 + ((b - 5) * 7 + 480) % 48, 0);
    }
    const double ms = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - start).count();
    countAllocations = false;
    std::snprintf (text, sizeof text, "%s: %d allocations, %.1f%% of one core", name, allocations, ms / 30.0);
    check (allocations == 0, text);
}

// Heavy effects on one drum must change that drum and leave every other one exactly as it was.
template <typename Synth>
static void drumEffects (const char* kit, typename Synth::Params base, const std::vector<std::pair<int, int>>& notesOfDrums)
{
    const auto play = [] (const typename Synth::Params& p, int note) { Rig<Synth> rig (p); rig.midi (0x99, note, 120); return rig.run (0.25); };
    bool separate = true, audible = true;
    for (size_t fx = 0; fx < base.fx.size(); ++fx)
    {
        auto p = base;
        p.fx[fx].filterType = ShapeParams::lowPass24; p.fx[fx].cutoff = 150; p.fx[fx].crushRate = 3000; p.fx[fx].lfoAmp = 0.5f;
        for (auto& [note, drum] : notesOfDrums)
        {
            const bool same = play (base, note) == play (p, note);
            if (drum == (int) fx) audible = audible && ! same;
            else if (! same) { separate = false; std::printf ("      note %d changed with drum %d\n", note, (int) fx); }
        }
    }
    check (audible && separate, std::string (kit) + ": each drum's effects change that drum only");
}

static void lfoOne()
{
    // LFO 1 waits for Delay and then fades in over Attack. With both the same it is what Delay alone used to do.
    bool same = true, apart = true;
    for (float ms = 0; ms < 2000; ms += 0.333f)
    {
        same = same && lfoFade (ms, 300, 300) == std::clamp (ms / 300.0f - 1.0f, 0.0f, 1.0f) && lfoFade (ms, 0, 0) == 1.0f;
        apart = apart && std::abs (lfoFade (ms, 400, 1000) - std::clamp ((ms - 400) / 1000.0f, 0.0f, 1.0f)) < 1e-5f && std::abs (lfoFade (ms, 0, 500) - std::min (1.0f, ms / 500)) < 1e-5f && lfoFade (ms, 500, 0) == (ms < 500 ? 0.0f : 1.0f);
    }
    check (same && apart, "LFO 1's Delay and Attack");
}

static void designer()
{
    using Pad = PadParams;
    const auto one = [] (auto edit) { DrumDesigner::Params p; for (auto& pad : p.pads) pad.note = 0; p.pads[0].note = 36; edit (p); return p; };

    // Tune means the same thing on all three engines.
    const auto tuned = [&] (const char* name, auto edit)
    {
        Rig<DrumDesigner> rig (one ([&] (auto& p) { p.pads[0].tune = 220; edit (p.pads[0]); }));
        rig.midi (0x99, 36, 127);
        rig.run (0.03);
        const double hz = fundamental (rig.run (0.25), 48000, 220);
        std::snprintf (text, sizeof text, "%s pad tuned to 220 Hz plays %.2f Hz", name, hz);
        check (std::abs (hz - 220) < 1.0, text);
    };
    tuned ("analog", [] (Pad& p) { p.toneMs = 800; p.click = 0; });
    tuned ("FM", [] (Pad& p) { p.engine = Pad::fm; p.feedback = 0; p.mod.level = 63; p.op.decay = 3; p.op.release = 3; });
    tuned ("digital", [] (Pad& p) { p.engine = Pad::digital; p.chipMs = 1500; });
    tuned ("digital at 40% clock", [] (Pad& p) { p.engine = Pad::digital; p.chipMs = 600; p.shape.chipClock = 40; });

    const auto level = [&] (const Pad& pad, int velocity = 127) { Rig<DrumDesigner> rig (one ([&] (auto& p) { p.pads[0] = pad; p.pads[0].note = 36; })); rig.midi (0x99, 36, velocity); return peak (rig.run (0.2)); };
    for (int type = 0; type < 5; ++type) { Pad p; p.engine = Pad::fm; p.fmType = type; const float a = level (p); std::snprintf (text, sizeof text, "FM type %d peak %.3f", type, a); check (a > 0.05f && a < 1.0f, text); }
    for (int type = 0; type < 3; ++type) { Pad p; p.engine = Pad::digital; p.chipType = type; const float a = level (p); std::snprintf (text, sizeof text, "digital type %d peak %.3f", type, a); check (a > 0.05f && a < 1.0f, text); }
    {
        Pad soft, fixed;
        fixed.velocity = 0;
        check (level (soft, 40) < 0.3f * level (soft) && std::abs (level (fixed, 40) - level (fixed)) < 0.01f, "velocity amount scales the response");
    }
    {
        // A sweep starts high and lands on the tuned pitch.
        Rig<DrumDesigner> rig (one ([] (auto& p) { p.pads[0].tune = 110; p.pads[0].toneMs = 900; p.pads[0].shape.pitchEnv = 24; p.pads[0].shape.pitchEnvMs = 150; }));
        rig.midi (0x99, 36, 127);
        const auto start = rig.run (0.02);
        rig.run (0.3);
        const double end = fundamental (rig.run (0.25), 48000, 110);
        int crossings = 0;
        for (size_t i = 1; i < start.size(); ++i) crossings += (start[i] >= 0) != (start[i - 1] >= 0);
        std::snprintf (text, sizeof text, "sweep: about %.0f Hz at first, then %.1f Hz", crossings / 0.04, end);
        check (crossings >= 10 && std::abs (end - 110) < 1.0, text);
    }
    {
        // Pad 2 chokes pad 1; pad 3 is in no group; pad 4 shares pad 1's note.
        auto p = one ([] (auto& x) { for (int i = 0; i < 3; ++i) { x.pads[(size_t) i].note = 36 + i; x.pads[(size_t) i].toneMs = 1500; } x.pads[0].choke = x.pads[1].choke = 1; x.pads[1].toneLevel = 0; x.pads[1].click = 0; });
        Rig<DrumDesigner> rig (p);
        rig.midi (0x99, 36, 127); rig.run (0.1);
        rig.midi (0x99, 38, 127); rig.run (0.1);
        check (rig.synth->padsAwake() == 2, "pads outside the group don't choke");
        rig.midi (0xb9, 120, 0);
        rig.midi (0x99, 36, 127); const float ringing = rms (rig.run (0.1));
        rig.midi (0x99, 37, 127); rig.run (0.03);
        std::snprintf (text, sizeof text, "choke: %.3f ringing, %.5f after", ringing, rms (rig.run (0.1)));
        check (ringing > 0.05f && rms (rig.run (0.1)) < 1e-3f, text);
        rig.midi (0x99, 36, 127);
        check (rms (rig.run (0.1)) > 0.5f * ringing, "a choked pad plays again");

        p.pads[3] = p.pads[2]; p.pads[3].note = 36;
        Rig<DrumDesigner> layers (p);
        layers.midi (0x99, 36, 127); layers.run (0.02);
        check (layers.synth->padsAwake() == 2, "pads sharing a note play together");
        layers.midi (0x99, 0, 127); layers.run (0.02);
        check (layers.synth->padsAwake() == DrumDesigner::numPads - 2, "every pad on a note plays");
    }
    {
        Rig<DrumDesigner> rig (one ([] (auto& p) { p.pads[0].toneMs = 1500; p.pads[0].holdMs = 50; p.pads[0].decayMs = 100; p.pads[0].shape.level = 0; }));
        rig.midi (0x99, 36, 127);
        const float body = peak (rig.run (0.05));
        rig.run (0.1);
        check (peak (rig.run (0.05)) < 0.05f * body, "amp decay shortens a long sound");
        rig.run (0.5);
        check (rig.synth->padsAwake() == 0, "finished pads stop using the processor");
    }
    {
        // Keyboard: every pad in the kit on every key, moved by its distance from the root. The same MIDI as a kit plays only the pads on that note.
        const auto keys = [&] (auto edit) { return one ([&] (auto& p) { p.keyboard = true; p.pads[0].tune = 220; p.pads[0].click = 0; for (size_t i = 1; i < p.pads.size(); ++i) p.pads[i].on = false; edit (p); }); };
        std::string heard;
        bool tuned = true;
        for (int engine = 0; engine < 3; ++engine)
            for (int key : { 48, 60, 67, 84 })
            {
                Rig<DrumDesigner> rig (keys ([&] (auto& p) { auto& x = p.pads[0]; x.engine = engine; x.toneMs = 900; x.chipMs = 1500; x.feedback = 0; x.mod.level = 63; x.op.decay = x.op.release = 3; }));
                rig.midi (0x90, key, 127);
                rig.run (0.03);
                const double want = 220 * std::exp2 ((key - 60) / 12.0), cents = 1200 * std::log2 (fundamental (rig.run (0.25), 48000, want) / want);
                std::snprintf (text, sizeof text, " %.1f", cents);
                heard += text;
                tuned = tuned && std::abs (cents) < 8;
            }
        check (tuned, "keyboard: all engines on 4 keys, cents off:" + heard);

        auto layered = keys ([] (auto& p) { for (size_t i = 0; i < 3; ++i) { p.pads[i].on = true; p.pads[i].note = 36 + (int) i; p.pads[i].choke = (int) i % 2; p.pads[i].toneMs = 900; } });
        Rig<DrumDesigner> all (layered), alone (layered);
        all.midi (0x90, 72, 127); all.run (0.05);
        alone.synth->play (1, 1.0f); alone.run (0.05);
        layered.keyboard = false;
        Rig<DrumDesigner> kit (layered);
        kit.midi (0x90, 37, 127); kit.run (0.05);
        check (all.synth->padsAwake() == 3 && alone.synth->padsAwake() == 1 && kit.synth->padsAwake() == 1, "a key plays every pad in the kit, a pad's own button only that one, and a kit one pad per note");

        // Noise and filters follow as far as they are asked to. Where half the power lies, by key:
        const auto centre = [&] (int engine, int key, float noise, float filter, bool onAll = false)
        {
            Rig<DrumDesigner> rig (keys ([&] (auto& p)
            {
                auto& x = p.pads[0];
                x.engine = engine; x.chipType = Pad::chipNoise; x.chipMs = 2000; x.toneLevel = 0; x.noiseLevel = 1; x.noiseMs = 2000; x.noiseClock = 3000; x.noiseTone = 200;
                p.noiseFollow = noise; p.filterFollow = filter;
                if (engine == Pad::digital || filter > 0 || onAll) { auto& s = onAll ? p.all : x.shape; s.filterType = ShapeParams::bandPass; s.cutoff = 1500; s.resonance = 0.8f; }
                if (filter > 0 || onAll) x.noiseClock = 40000;
            }));
            rig.midi (0x90, key, 127);
            const auto x = rig.run (0.5);
            double weighted = 0, total = 0;
            for (double hz = 100; hz < 16000; hz *= 1.03) { const double e = power (x, hz, 48000) * hz; total += e; weighted += e * std::log2 (hz); }
            return weighted / total;
        };
        const double clock = centre (0, 72, 1, 0) - centre (0, 60, 1, 0), still = centre (0, 72, 0, 0) - centre (0, 60, 0, 0),
                     cutoff = centre (0, 72, 0, 1) - centre (0, 60, 0, 1), half = centre (0, 72, 0, 0.5f) - centre (0, 60, 0, 0.5f), whole = centre (0, 72, 0, 1, true) - centre (0, 60, 0, 1, true);
        std::snprintf (text, sizeof text, "an octave up moves noise by %.2f octaves (%.2f at 0 %%), a filter by %.2f (%.2f at 50 %%), All Pads' by %.2f", clock, still, cutoff, half, whole);
        check (clock > 0.6 && std::abs (still) < 0.1 && std::abs (cutoff - 1) < 0.25 && std::abs (half - 0.5) < 0.2 && std::abs (whole - 1) < 0.25, text);

        const auto digital = [&] (int key, float follow)
        {
            Rig<DrumDesigner> rig (keys ([&] (auto& p) { auto& x = p.pads[0]; x.engine = Pad::digital; x.chipType = Pad::chipNoise; x.chipMs = 2000; p.noiseFollow = follow; }));
            rig.midi (0x90, key, 127);
            const auto x = rig.run (0.3);
            int crossings = 0;
            for (size_t i = 1; i < x.size(); ++i) crossings += (x[i] >= 0) != (x[i - 1] >= 0);
            return crossings;
        };
        const int root = digital (60, 1), low = digital (36, 1), fixed = digital (36, 0);
        std::snprintf (text, sizeof text, "digital noise two octaves down: %d crossings, %d on the root, %d when it doesn't follow", low, root, fixed);
        check (low < root / 2 && fixed == root, text);
    }
    {
        // Release: off, a note's length makes no difference; on, letting go fades it, from any stage and on every engine.
        const auto after = [&] (int engine, float releaseMs, bool letGo, float attackMs = 0.0f, bool ownButton = false)
        {
            Rig<DrumDesigner> rig (one ([&] (auto& p) { auto& x = p.pads[0]; x.engine = engine; x.tune = 200; x.toneMs = 2000; x.chipMs = 2000; x.op.decay = x.op.release = 2; x.releaseMs = releaseMs; x.attackMs = attackMs; }));
            if (ownButton) rig.synth->play (0, 1.0f); else rig.midi (0x90, 36, 127);
            rig.run (0.05);
            rig.midi (0x80, 40, 0);                             // another key
            rig.run (0.05);
            if (letGo) rig.midi (0x90, 36, 0);
            rig.run (0.1);
            return rms (rig.run (0.05));
        };
        bool right = true;
        for (int engine = 0; engine < 3; ++engine)
            right = right && after (engine, Pad::maxDecayMs, true) == after (engine, Pad::maxDecayMs, false) && after (engine, 80, false) == after (engine, Pad::maxDecayMs, false)
                 && after (engine, 80, true) < 0.02f * after (engine, 80, false) && after (engine, 80, true, 1000) < 0.02f * after (engine, 80, false, 1000) && after (engine, 80, true, 0, true) > 0.05f;
        check (right, "a pad's Release fades it when its key is let go, and Off ignores the key");
    }
    {
        // All Pads: two tones driven together make sum and difference tones; driven one by one they don't. Each keeps its own tuning.
        const auto play = [&] (float second, bool together, bool apart)
        {
            Rig<DrumDesigner> rig (one ([&] (auto& p)
            {
                p.level = -12;                                  // clear of the output limiter
                p.pads[1].note = 36; p.pads[0].tune = 500; p.pads[1].tune = second;
                for (int i = 0; i < 2; ++i) { auto& x = p.pads[(size_t) i]; x.toneMs = 3000; x.click = 0; if (apart) { x.shape.overflow = ShapeParams::clip; x.shape.driveDb = 12; } }
                if (together) { p.all.overflow = ShapeParams::clip; p.all.driveDb = 12; }
            }));
            rig.midi (0x99, 36, 127);
            rig.run (0.05);
            return rig.run (0.3);
        };
        const auto db = [] (const std::vector<float>& x, double hz) { return 10 * std::log10 (power (x, hz, 48000) / power (x, 500, 48000) + 1e-12); };
        const auto together = play (700, true, false), apart = play (700, false, true), retuned = play (790, true, false);
        std::snprintf (text, sizeof text, "All Pads drive mixes the drums: difference tone %.0f dB together, %.0f dB apart", db (together, 300), db (apart, 300));
        check (db (together, 300) > -30 && db (apart, 300) < -60, text);
        std::snprintf (text, sizeof text, "and one can still be retuned alone: 790 Hz %.0f dB, old 700 Hz %.0f dB", db (retuned, 790), db (retuned, 700));
        check (db (retuned, 790) > -6 && db (retuned, 700) < -50, text);

        // Channels: pan survives, and a random LFO doesn't pull the two sides apart.
        const auto sides = [&] (float pan)
        {
            Rig<DrumDesigner> rig (one ([&] (auto& p) { p.pads[0].tune = 300; p.pads[0].toneMs = 3000; p.pads[0].pan = pan; p.all.lfoShape = ShapeParams::random; p.all.lfoRate = 20; p.all.lfoAmp = 1; p.all.crushRate = 8000; p.all.crushJitter = 0.5f; }));
            std::vector<float> l (24000), r (24000);
            rig.midi (0x99, 36, 127);
            rig.synth->render (l.data(), r.data(), 24000);
            return std::make_pair (l, r);
        };
        const auto centre = sides (0), hard = sides (-1);
        check (peak (centre.first) > 0.05f && centre.first == centre.second && peak (hard.first) > 0.05f && peak (hard.second) < 1e-6f, "All Pads effects keep each pad's place in stereo");
    }
    for (int engine = 0; engine < 3; ++engine)
    {
        DrumDesigner::Params p;
        p.all.filterType = ShapeParams::lowPass24; p.all.crushRate = 9000; p.all.overflow = ShapeParams::fold; p.all.driveDb = 6; p.all.lfoFilter = 1;
        for (int i = 0; i < DrumDesigner::numPads; ++i)
        {
            auto& pad = p.pads[(size_t) i];
            pad.note = 36 + i; pad.engine = engine; pad.toneMs = pad.chipMs = 1500; pad.op.release = 3;
            pad.shape.filterType = ShapeParams::lowPass24; pad.shape.crushRate = 9000; pad.shape.lfoPitch = 1;
        }
        Rig<DrumDesigner> rig (p);
        std::vector<float> l (480), r (480);
        allocations = 0;
        countAllocations = true;
        const auto start = std::chrono::steady_clock::now();
        for (int b = 0; b < 300; ++b)
        {
            if (b % 20 == 0) for (int i = 0; i < DrumDesigner::numPads; ++i) rig.midi (0x99, 36 + i, 100);
            p.pads[(size_t) (b % 16)].shape.chipClock = 60.0f + (float) (b % 100);
            rig.synth->setParams (p);
            rig.synth->render (l.data(), r.data(), 480);
        }
        const double ms = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - start).count();
        countAllocations = false;
        static const char* names[] = { "analog", "FM", "digital" };
        std::snprintf (text, sizeof text, "16 %s pads at once: %d allocations, %.1f%% of one core", names[engine], allocations, ms / 30.0);
        check (allocations == 0, text);
    }
}

int main (int argc, char** argv)
{
    const std::string group = argc > 1 ? argv[1] : "";
    const auto wanted = [&] (const char* g) { return group.empty() || group == g; };

    Opll::Params opll;
    opll.patch = OpllPatch::fromRegisters (opllRom[4].registers);       // clarinet: steady
    Opq::Params opq;
    opq.patch.algorithm = 4;
    for (auto& o : opq.patch.ops) { o.decay = 0; o.sustainLevel = 0; o.level = 20; }
    Dsg::Params dsg;
    dsg.wave = 0;

    if (wanted ("tuning"))
    {
        tuning<Opll> ("YM2413", opll);
        tuning<Opq> ("YM3806", opq);
        tuning<Dsg> ("YM2163", dsg);

        for (int pitch : { -24, -5, 7, 24 })
        {
            auto p = opll;
            p.shape.spread = 0;
            p.patch.modLevel = 63;
            p.patch.car.pitch = pitch;
            p.patch.mod.pitch = -pitch;
            Rig<Opll> rig (p);
            rig.midi (0x90, 57, 127);
            rig.run (0.1);
            const double expected = 220.0 * std::exp2 (pitch / 12.0), cents = 1200.0 * std::log2 (fundamental (rig.run (0.25), 48000, expected) / expected);
            p.patch.car.pitch = p.patch.mod.pitch = 0;          // and back again while the note sounds
            rig.synth->setParams (p);
            rig.run (0.05);
            const double back = 1200.0 * std::log2 (fundamental (rig.run (0.25), 48000, 220.0) / 220.0);
            std::snprintf (text, sizeof text, "YM2413 carrier, Pitch %+d: %+.1f cents, back at 0: %+.1f", pitch, cents, back);
            check (std::abs (cents) < 3.0 && std::abs (back) < 3.0, text);
        }
        {
            auto p = opll;
            p.shape.spread = 0;
            p.patch.modLevel = 20;
            p.patch.mod.vibrato = p.patch.car.vibrato = false;
            const auto play = [&] (int mult, int pitch) { p.patch.mod.mult = mult; p.patch.mod.pitch = pitch; Rig<Opll> rig (p); rig.midi (0x90, 57, 127); return rig.run (0.2); };
            const auto difference = [] (std::vector<float> a, const std::vector<float>& b) { for (size_t i = 0; i < a.size(); ++i) a[i] -= b[i]; return rms (a); };
            const auto doubled = play (2, 0);
            const float same = difference (play (1, 12), doubled) / rms (doubled), other = difference (play (1, 0), doubled) / rms (doubled);
            std::snprintf (text, sizeof text, "YM2413 modulator, Pitch 12 is Multiple x 2: difference %.3f, without Pitch %.3f", same, other);
            check (same < 0.05f && other > 0.2f, text);
        }

        for (size_t n = 0; n < 4; ++n)                          // each operator alone
            for (int pitch : { -24, -5, 7, 24 })
            {
                auto p = opq;
                p.shape.spread = 0;
                p.patch.algorithm = 7;
                p.patch.feedback = 0;
                for (auto& o : p.patch.ops) { o.level = 127; o.pitch = 12; }
                p.patch.ops[n].level = 10;
                p.patch.ops[n].pitch = pitch;
                Rig<Opq> rig (p);
                rig.midi (0x90, 57, 127);
                rig.run (0.1);
                const double expected = 220.0 * std::exp2 (pitch / 12.0), cents = 1200.0 * std::log2 (fundamental (rig.run (0.25), 48000, expected) / expected);
                p.patch.ops[n].pitch = 0;                       // and back again while the note sounds
                rig.synth->setParams (p);
                rig.run (0.05);
                const double back = 1200.0 * std::log2 (fundamental (rig.run (0.25), 48000, 220.0) / 220.0);
                std::snprintf (text, sizeof text, "YM3806 operator %d, Pitch %+d: %+.1f cents, back at 0: %+.1f", (int) n + 1, pitch, cents, back);
                check (std::abs (cents) < 3.0 && std::abs (back) < 3.0, text);
            }
    }
    if (wanted ("aliasing"))
    {
        aliasing<Opll> ("YM2413", opll, 86);
        aliasing<Opq> ("YM3806", opq, 86);
        // A4 divides the DSG's clock evenly. Most notes don't, and the chip's own clock jitter
        // then puts the floor near -40 dB: part of its sound, not the resampler's.
        aliasing<Dsg> ("YM2163", dsg, 69);
        std::printf ("      YM2163 at D6, chip jitter included: %.0f dB\n", inharmonic<Dsg> (dsg, 86));
    }
    if (wanted ("drums"))
    {
        drums<FmDrumSynth> ("FM", {});
        drums<RhythmicDrumSynth> ("analog", {});
        RhythmicDrumParams digital;
        digital.analogLevel = -60; digital.digitalLevel = 0;
        drums<RhythmicDrumSynth> ("digital", digital);

        using Fm = FmDrumCore;
        drumEffects<FmDrumSynth> ("FM", {}, { { 36, Fm::kick }, { 38, Fm::snare }, { 42, Fm::hat }, { 45, Fm::tom }, { 49, Fm::cymbal }, { 41, FmDrumParams::tomLowFx }, { 48, FmDrumParams::tomHighFx } });
        const std::vector<std::pair<int, int>> rhythmic { { 36, 0 }, { 38, 1 }, { 37, 1 }, { 39, 1 }, { 45, 2 }, { 41, 4 }, { 48, 5 }, { 42, 3 }, { 46, 3 } };
        drumEffects<RhythmicDrumSynth> ("analog", {}, rhythmic);
        drumEffects<RhythmicDrumSynth> ("digital", digital, rhythmic);

        // Each tom's own settings must move that tom alone.
        const auto separateToms = [] (const char* kit, auto base, auto edit)
        {
            using P = decltype (base);
            using Synth = std::conditional_t<std::is_same_v<P, FmDrumParams>, FmDrumSynth, RhythmicDrumSynth>;
            const auto play = [] (const P& p, int note) { Rig<Synth> rig (p); rig.midi (0x99, note, 120); return rig.run (0.25); };
            bool right = true;
            const int notes[] = { 41, 45, 48 };
            for (int changed = 0; changed < 3; ++changed)
            {
                auto p = base;
                edit (p, changed);
                for (int t = 0; t < 3; ++t) right = right && (play (base, notes[t]) == play (p, notes[t])) == (t != changed);
            }
            check (right, std::string (kit) + ": low, mid and high tom have separate settings");
        };
        separateToms ("FM", FmDrumParams(), [] (auto& p, int t) { auto& o = t == 0 ? p.tomLow : t == 1 ? p.tom : p.tomHigh; o.decay = 3; });
        separateToms ("analog", RhythmicDrumParams(), [] (auto& p, int t) { p.analog.toms[(size_t) t].decayMs = 400; });
        separateToms ("digital", digital, [] (auto& p, int t) { (t == 0 ? p.congaLow.ms : t == 1 ? p.digital.congaMs : p.congaHigh.ms) = 400; });

        // Taking the FM chip's rhythm channels apart must not change their sum.
        OpllChip chip;
        chip.set (0x0e, 0x20);
        for (int c = 6; c < 9; ++c) { chip.set (0x10 + c, 0x50 * c & 0xff); chip.set (0x20 + c, 5); chip.set (0x30 + c, 0); }
        double worst = 0, loudest = 0;
        for (int n = 0; n < 40000; ++n)
        {
            if (n % 5000 == 0) chip.set (0x0e, 0x20);
            if (n % 5000 == 4) chip.set (0x0e, 0x3f);
            chip.clock();
            float v[5] {};
            chip.rhythm (v);
            for (auto [sum, channel] : { std::pair<float, int> { v[0], 6 }, { v[1] + v[2], 7 }, { v[3] + v[4], 8 } })
            {
                worst = std::max (worst, (double) std::abs (sum - chip.channel (channel)));
                loudest = std::max (loudest, (double) std::abs (sum));
            }
        }
        check (worst < 1e-6 && loudest > 1.99, "separated FM drums add up to the chip's own output");
    }
    if (wanted ("behaviour"))
    {
        for (auto& v : opllRom) check (OpllPatch::fromRegisters (v.registers).toRegisters()[0] == v.registers[0] && OpllPatch::fromRegisters (v.registers).toRegisters() == v.registers, std::string ("ROM patch survives editing round trip: ") + v.name);

        {
            Rig<Opll> rig (opll);
            check (peak (rig.run (0.3)) < 1e-4f, "silent when idle");
            rig.midi (0x90, 60, 100); rig.midi (0x80, 60, 0);
            check (peak (rig.run (0.05)) > 0.0005f, "zero-length note still sounds");
            rig.run (1.0);
            rig.midi (0x90, 60, 100); rig.midi (0xb0, 64, 127); rig.midi (0x80, 60, 0);
            rig.run (0.5);
            const float held = rms (rig.run (0.1));
            rig.midi (0xb0, 64, 0); rig.run (2.0);
            check (held > 0.01f && rms (rig.run (0.1)) < 0.001f, "sustain pedal holds and releases");
        }
        {
            auto p = dsg;
            p.shape.filterType = ShapeParams::lowPass24; p.shape.cutoff = 300;
            Rig<Dsg> dark (p);
            p.shape.filterType = ShapeParams::off;
            Rig<Dsg> open (p);
            dark.midi (0x90, 57, 127); open.midi (0x90, 57, 127);
            dark.run (0.1); open.run (0.1);
            const auto a = dark.run (0.2), b = open.run (0.2);
            const double drop = 10 * std::log10 (power (b, 2200, 48000) / power (a, 2200, 48000));
            std::snprintf (text, sizeof text, "24 dB low-pass at 300 Hz removes %.0f dB at 2.2 kHz", drop);
            check (drop > 45, text);
        }
        {
            auto p = dsg;
            p.envelope = 4; p.attackMs = 200; p.decayMs = 200; p.sustainLevel = 0.25f; p.releaseMs = 100;
            Rig<Dsg> rig (p);
            rig.midi (0x90, 69, 127);
            const float early = rms (rig.run (0.02));
            rig.run (0.17);
            const float top = rms (rig.run (0.02));
            rig.run (0.4);
            const float held = rms (rig.run (0.05));
            rig.midi (0x80, 69, 0); rig.run (0.2);
            const float gone = rms (rig.run (0.05));
            std::snprintf (text, sizeof text, "Rhythmic ADSR: start %.3f, top %.3f, sustain %.3f, released %.5f", early, top, held, gone);
            check (early < 0.2f * top && std::abs (held / top - 0.25f) < 0.05f && gone < 0.001f, text);
        }
        {
            auto p = opll;
            p.shape.pitchEnv = 12; p.shape.pitchEnvMs = 100;
            Rig<Opll> rig (p);
            rig.midi (0x90, 57, 127);
            rig.run (0.5);
            const double settled = fundamental (rig.run (0.2), 48000, 220);
            rig.midi (0xe0, 0x7f, 0x7f); rig.run (0.05);
            const double bent = fundamental (rig.run (0.2), 48000, 246.9);
            std::snprintf (text, sizeof text, "pitch envelope settles at %.1f Hz; full bend reaches %.1f Hz", settled, bent);
            check (std::abs (settled - 220) < 0.5 && std::abs (bent - 246.9) < 1.0, text);
        }
        {
            auto p = opll;
            p.shape.voices = 1; p.shape.glideMs = 400;
            Rig<Opll> rig (p);
            rig.midi (0x90, 57, 127); rig.run (0.1);
            rig.midi (0x90, 69, 127); rig.run (0.02);
            const double sliding = fundamental (rig.run (0.03), 48000, 300);
            rig.run (0.8);
            const double arrived = fundamental (rig.run (0.2), 48000, 440);
            std::snprintf (text, sizeof text, "glide passes %.0f Hz on its way to %.1f Hz", sliding, arrived);
            check (sliding > 225 && sliding < 430 && std::abs (arrived - 440) < 1, text);
        }
        performance<Opll> ("YM2413, 9 voices", opll);
        performance<Opq> ("YM3806, 8 voices", opq);
        performance<Dsg> ("YM2163, 4 voices", dsg);
        performance<FmDrumSynth> ("FM drums", {});
        performance<RhythmicDrumSynth> ("Rhythmic drums", {});
    }
    if (wanted ("aliasing")) { mixEnvelope(); mixCoversEverything(); }
    if (wanted ("behaviour")) envelopeCurves();
    if (wanted ("designer")) { lfoOne(); designer(); }
    std::printf ("\n%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
