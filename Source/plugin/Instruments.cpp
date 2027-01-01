#include "Instrument.h"
#include "../dsp/ChipSynth.h"
#include "../dsp/DrumDesigner.h"
#include "../dsp/DrumSynths.h"
#include "../dsp/DsgCore.h"

juce::String ParamDef::text (float v) const
{
    if (reversed) v = min + max - v;
    switch (kind)
    {
        case toggle:  return v > 0.5f ? "On" : "Off";
        case choice:  return choices[juce::roundToInt (v)];
        case integer: return (off == atMax && v >= max) || (off == atMin && v <= min) ? juce::String ("Off") : juce::String (juce::roundToInt (v)) + unit;
        case number:  break;
    }
    if ((off == atMin && v <= min + 1e-4f) || (off == atMax && v >= max - 1e-3f)) return "Off";
    if (unit == " Hz" && v >= 1000.0f) return juce::String (v / 1000.0f, 2) + " kHz";
    if (percent) { v = std::round (v * 1000.0f) / 10.0f; return juce::String (v, std::abs (v - std::round (v)) < 0.05f ? 0 : 1) + " %"; }
    const float a = std::abs (v);
    if (a < 0.005f) v = 0.0f;               // never "-0.00"
    return juce::String (v, a >= 100.0f ? 0 : a >= 10.0f ? 1 : 2) + unit;
}

int Instrument::indexOf (const juce::String& id) const
{
    for (size_t i = places.size(); i < params.size(); ++i) places.emplace (params[i].id, (int) i);
    const auto found = places.find (id);
    return found == places.end() ? -1 : found->second;
}

int Instrument::noteFor (const juce::String& soundName, const juce::String& category, const juce::Array<int>& taken)
{
    static const std::pair<const char*, std::vector<int>> usual[] = {
        { "cymbal", { 49, 51, 57 } }, { "open", { 46 } }, { "hat", { 42, 44 } }, { "clap", { 39 } }, { "rim", { 37 } }, { "stick", { 37 } }, { "cowbell", { 56 } },
        { "tom low", { 41, 43 } }, { "tom high", { 48, 50 } }, { "tom", { 45, 47, 43, 50, 41, 48 } }, { "snare", { 38, 40 } }, { "kick", { 36, 35 } } };
    const auto free = [&] (const juce::String& text)
    {
        for (auto& [word, notes] : usual)
            if (text.containsIgnoreCase (word)) { for (int n : notes) if (! taken.contains (n)) return n; return -1; }
        return -1;
    };
    int note = free (soundName);
    if (note < 0 && ! category.containsIgnoreCase ("hat")) note = free (category);      // that category holds hats and cymbals
    for (int n = 60; note < 0; ++n) if (! taken.contains (n)) note = n;
    return note;
}

namespace
{
using namespace psr;
using S = ShapeParams;
const juce::Colour fmColour { 0xff4fb3a5 }, dsgColour { 0xffe5823c }, drumColour { 0xffd9564f };
const juce::Colour pitchColour { 0xffd8c26a }, filterColour { 0xff7ea6e0 }, lfoColour { 0xffb38ad6 }, aliasColour { 0xffe86fa0 }, outColour { 0xffa9b0a2 };

double chipSpeed (const ValueOf& v) { return v ("crushMix") > 0.0f ? v ("chipClock") * 0.01 : 1.0; }     // at Mix 0 only the clean chip is heard

template <typename T, typename = void> struct hasLive : std::false_type {};
template <typename T> struct hasLive<T, std::void_t<decltype (std::declval<const T&>().live (0))>> : std::true_type {};

template <typename P, typename = void> struct hasFx : std::false_type {};           // effects for each drum
template <typename P> struct hasFx<P, std::void_t<decltype (std::declval<P>().fx)>> : std::true_type {};

template <typename Engine>
class InstrumentFor : public Instrument
{
public:
    using P = typename Engine::Params;

    void prepare (double rate) override { engine.setParams (p); engine.prepare (rate); }
    void reset() override { engine.reset(); }
    void set (size_t i, float v) override { setters[i] (p, v); }
    void commit() override { engine.setParams (p); }
    void midi (juce::uint8 a, juce::uint8 b, juce::uint8 c) override { engine.midi (a, b, c); }
    void play (int pad, float velocity) override { if constexpr (isKit) { if (pad < pads) engine.play (pad, velocity); else engine.playGroup (pad - pads - 1, velocity); } else juce::ignoreUnused (pad, velocity); }
    void render (float* l, float* r, int n) override { engine.render (l, r, n); }

    // A kit has one set of LFOs and effects for each pad, one for all of them, and one for each group: 'pad' is then the number of pads, and one more than that plus the group.
    static constexpr bool isKit = std::is_same_v<Engine, DrumDesigner>;
    juce::String prefix (int pad) const { return ! isKit ? juce::String() : pad < pads ? padPrefix (pad) : pad == pads ? juce::String (allPads) : groupPrefix (pad - pads - 1); }
    const ParamDef& def (const juce::String& id) const { return params[(size_t) indexOf (isKit ? "p1_" + id : id)]; }       // pads are alike
    bool has (const juce::String& id) const { return indexOf (isKit ? "p1_" + id : id) >= 0; }
    std::pair<int, juce::String> split (const juce::String& id) const
    {
        if constexpr (! isKit) return { 0, id };
        if (id.startsWith (allPads)) return { pads, id.substring (4) };
        if (id[0] == 'g' && id[2] == '_') return { pads + 1 + (id[1] - '1'), id.substring (3) };
        const int at = id.indexOfChar ('_');
        return at < 2 ? std::pair { -1, id } : std::pair { id.substring (1, at).getIntValue() - 1, id.substring (at + 1) };
    }
    // Reads one pad's settings by their plain ids. All pads together have fewer: the rest read as neutral, and the shorter menus as the full ones.
    ValueOf within (const ValueOf& v, int pad) const
    {
        if constexpr (! isKit) return v;
        else return [this, v, pad, pre = prefix (pad)] (const juce::String& id)
        {
            const auto full = pre + id;
            if (pad >= pads)
            {
                if (indexOf (full) < 0) return id == "chipClock" ? 100.0f : 0.0f;
                if (id.startsWith ("lfo") && id.endsWith ("Module")) return v (full) > 1.5f ? 4.0f : v (full);
                if (id.startsWith ("lfo") && id.length() == 10 && id.endsWith ("Target")) return (float) globalTargets[juce::jlimit (0, 4, juce::roundToInt (v (full)))];
            }
            return v (full);
        };
    }
    static constexpr int globalTargets[] = { S::AliasLfo::none, S::AliasLfo::mix, S::AliasLfo::jitter, S::AliasLfo::crushRate, S::AliasLfo::crushBits };
    static constexpr const char* sourceIds[3][12] = { { "tone", "toneDecay", "click", "noise", "noiseDecay", "noiseTone", "noiseClock" },                     // as PadParams::AnalogTarget and so on
                                                      { "opMult", "opAttack", "opDecay", "opSustain", "opRelease", "modLevel", "modMult", "modAttack", "modDecay", "modSustain", "modRelease", "feedback" },
                                                      { "chipDecay", "dacBits" } };
    static constexpr const char* placeIds[] = { "level", "pan", "sweep", "sweepTime", "ampAttack", "ampHold", "ampDecay", "ampRelease" };     // as PadParams::PlaceTarget
    static constexpr const char* sourceMenus[3] = { "AnalogTarget", "FmTarget", "DigitalTarget" };
    // Only engines that have the live functions get here.
    float liveControl (int pad, int target) const { if constexpr (isKit) return engine.live (pad).control (target); else return engine.live (target); }
    psr::AliasModulation::Position liveLfo (int pad, size_t n) const { if constexpr (isKit) return engine.live (pad).lfo (n); else return engine.liveLfo (n); }

    std::optional<float> live (const juce::String& fullId, const ValueOf& values) const override
    {
        if constexpr (hasLive<Engine>::value || isKit)
        {
            const auto [pad, id] = split (fullId);
            if (pad < 0) return {};
            const auto v = within (values, pad);
            static constexpr const char* ids[] = { "", "crushMix", "chipClock", "leak", "crushJitter", "crushRate", "crushBits" };     // as AliasLfo::Target
            for (int target = 1; target < 7; ++target)
                if (id == ids[target] && (aliasLfoTo (v, target) || (target == S::AliasLfo::mix && has ("mixEnv") && v ("mixEnv") != 0.0f))) return liveControl (pad, target);
            if constexpr (isKit)                                // one voice, so the knob can show all that moves the filter
                if (id == "cutoff" && v ("filterType") > 0.5f && engine.live (pad).awake())
                {
                    bool moving = v ("filterEnv") != 0.0f || v ("lfoFilter") > 0.0f || v ("filterVelocity") > 0.0f;
                    for (size_t n = 0; n < (size_t) lfoCount; ++n) { const auto o = readLfo (n, v); moving = moving || (o.on && o.module == S::AliasLfo::filter && o.filterTarget == 0 && (o.amount != 0.0f || amountMoves (n, v))); }
                    if (moving) return liveControl (pad, 0);
                }

            float change = 0.0f;
            bool moving = false;
            for (size_t n = 0; n < (size_t) lfoCount; ++n)
            {
                auto o = readLfo (n, v);
                const bool depth = movesDepths (o) && (id == "lfoPitch" || id == "lfoFilter" || id == "lfoAmp");
                if (! o.on || o.module == S::AliasLfo::aliasing || (! depth && knobFor (o) != id)) continue;
                const auto now = liveLfo (pad, n);
                if (const bool driven = amountMoves (n, v); driven) o.amount = now.amount;
                else if (o.amount == 0.0f) continue;
                change += psr::AliasModulation::change (o, now.phase, now.held) * o.fade (now.ms);
                moving = true;
            }
            if (moving) return movedValue (id, v (id), change);
        }
        return {};
    }
    bool canMove (const juce::String& fullId) const override
    {
        if (! has ("lfo2Module")) return false;
        const auto [pad, id] = split (fullId);
        if (pad < 0) return false;
        for (auto& op : lfoOps) for (auto* t : opSuffixes) if (id == op + t) return true;
        if (isKit && pad < pads) for (auto& row : sourceIds) for (auto* x : row) if (x != nullptr && id == x) return true;
        if (isKit && pad < pads) for (auto* x : placeIds) if (id == x) return true;
        for (auto& row : drumKnobs) if (row.contains (id)) return true;
        return juce::StringArray { "crushMix", "chipClock", "leak", "crushJitter", "crushRate", "crushBits", "cutoff", "resonance", "lfoRate", "lfoPitch", "lfoFilter", "lfoAmp" }.contains (id)
            || (id.startsWith ("lfo") && id.length() > 4 && (id.substring (4) == "Rate" || id.substring (4) == "Amount"));
    }

    // The Module menu leaves out Operator on a chip that has none, and a drum pad has its engine in that place. A drum machine has no pitch for all of it, but its drums.
    int moduleFrom (float v) const { using L = S::AliasLfo; const int m = juce::roundToInt (v); if (isKit) return m == 3 ? (int) L::source : m == 5 ? (int) L::place : m; if (! drumKnobs.empty()) return m == 2 ? (int) L::source : m == 3 ? (int) L::otherLfo : m; return lfoOps.isEmpty() && m == S::AliasLfo::oper ? (int) S::AliasLfo::otherLfo : m; }
    // Does another LFO move this one's Amount?
    bool amountMoves (size_t n, const ValueOf& v, int depth = 0) const
    {
        for (size_t m = 0; m < (size_t) lfoCount; ++m)
        {
            const auto id = lfoId ((int) m);
            if (v (id + "On") > 0.5f && moduleFrom (v (id + "Module")) == S::AliasLfo::otherLfo && juce::roundToInt (v (id + "Lfo")) == (int) n + 1 && v (id + "LfoTarget") > 0.5f
                && (v (id + "Amount") != 0.0f || (depth < 3 && amountMoves (m, v, depth + 1)))) return true;
        }
        return false;
    }
    static int engineOf (const ValueOf& v) { return juce::jlimit (0, 2, juce::roundToInt (v ("engine"))); }
    // LFO 2 and up as the panel has them.
    S::AliasLfo readLfo (size_t n, const ValueOf& v) const
    {
        const auto id = lfoId ((int) n);
        const auto get = [&] (const char* suffix) { return juce::roundToInt (v (id + suffix)); };
        S::AliasLfo o;
        if (o.on = v (id + "On") > 0.5f; ! o.on) return o;
        o.oneWay = v (id + "OneWay") > 0.5f; o.aliasOneWay = v (id + "AliasOneWay") > 0.5f; o.lfo = get ("Lfo"); o.lfoTarget = get ("LfoTarget");
        o.module = moduleFrom (v (id + "Module")); o.target = get ("Target"); o.filterTarget = get ("FilterTarget"); o.shape = get ("Shape");
        if (o.module == S::AliasLfo::oper) { o.op = get ("Op"); o.opTarget = get ("OpTarget"); }
        if (o.module == S::AliasLfo::place) o.placeTarget = get ("PadTarget");
        else if (o.module == S::AliasLfo::source && ! drumKnobs.empty()) { o.op = get ("Drum"); o.sourceTarget[0] = get ("DrumTarget"); }
        else if (o.module == S::AliasLfo::source) { o.op = engineOf (v); o.sourceTarget[(size_t) o.op] = get (sourceMenus[o.op]); }
        o.rate = v (id + "Rate"); o.amount = v (id + "Amount"); o.delayMs = v (id + "Delay"); o.attackMs = v (id + "Attack");
        return o;
    }
    // The knob that a filter or operator target belongs to. The YM2413's carrier has none for its level, nor has the pitch of everything.
    juce::String knobFor (const S::AliasLfo& o) const
    {
        if (o.module == S::AliasLfo::filter) return o.filterTarget == 0 ? "cutoff" : "resonance";
        if (o.module == S::AliasLfo::otherLfo) return movesDepths (o) ? juce::String() : (o.lfo == 0 ? juce::String ("lfo") : lfoId (o.lfo - 1)) + (o.lfoTarget == S::AliasLfo::lfoSpeed ? "Rate" : "Amount");
        if (o.module == S::AliasLfo::place) return placeIds[o.placeTarget];
        if (o.module == S::AliasLfo::source && ! drumKnobs.empty()) return drumKnobs[(size_t) o.op][o.sourceTarget[0]];
        if (o.module == S::AliasLfo::source) return sourceIds[o.op][o.sourceTarget[(size_t) o.op]];
        if (o.module != S::AliasLfo::oper || o.op >= lfoOps.size()) return {};
        const auto id = lfoOps[o.op] + opSuffixes[o.opTarget];
        return has (id) ? id : juce::String();
    }
    // LFO 1 has three knobs for its depth, which move together.
    static bool movesDepths (const S::AliasLfo& o) { return o.module == S::AliasLfo::otherLfo && o.lfo == 0 && o.lfoTarget == S::AliasLfo::lfoDepth; }
    bool isOctaves (const juce::String& fullId) const
    {
        if (! drumKnobs.empty() && ! fullId.startsWith ("lfo")) { const auto& d = def (fullId); return d.unit == " Hz" || d.unit == " ms"; }
        const auto& id = fullId;
        return id == "cutoff" || id == "sweepTime" || id == "ampDecay" || id == "ampRelease" || id == "toneDecay" || id == "chipDecay" || (id.startsWith ("noise") && id != "noise") || (id.startsWith ("lfo") && id.endsWith ("Rate"));
    }
    float movedValue (const juce::String& id, float value, float change) const
    {
        const auto& d = def (id);
        if constexpr (hasFx<P>::value)                          // one drum's control: as the engine does it
            for (size_t drum = 0; drum < drumKnobs.size(); ++drum)
                if (const int at = drumKnobs[drum].indexOf (id); at >= 0)
                {
                    P x = initial;
                    const auto index = (size_t) indexOf (id);
                    setters[index] (x, value);
                    x.move ((int) drum, at, change);
                    return getters[index] (x);
                }
        if (id == "lfoPitch" || id == "lfoFilter" || id == "lfoAmp") return std::clamp (value * std::max (0.0f, 1.0f + change), d.min, d.max);
        if (isOctaves (id)) return std::clamp (value * std::exp2 (10.0f * change), d.min, d.max);
        if (id.endsWith ("Pitch")) return value + change;
        const bool attack = id.endsWith ("Attack");             // as the cores do it: envelopes go up on the panel, and an attack never as far as silence
        if (d.reversed && (isKit || ! id.endsWith ("Level"))) change = -change;
        value = std::clamp (value + change * (d.max - d.min), attack ? std::min (value, d.min + 1.0f) : d.min, d.max);
        return d.kind == ParamDef::integer ? std::round (value) : value;
    }
    std::vector<juce::StringArray> drumKnobs;                   // for a drum machine: the ids of each drum's controls, as its Params::move numbers them; empty for none
    juce::StringArray lfoOps;                                   // what the ids of each operator's controls start with
    static constexpr const char* opSuffixes[] = { "Mult", "Pitch", "Level", "Attack", "Decay", "Sustain", "Release", "Detune", "Fade" };     // as AliasLfo::OpTarget

    // 'field' maps a P& to the member it controls; that one lambda gives default, setter and patch export.
    template <typename F>
    ParamDef& add (ParamDef def, F field)
    {
        P defaults = initial;
        def.initial = (float) field (defaults);
        params.push_back (std::move (def));
        using T = std::decay_t<decltype (field (defaults))>;
        setters.push_back ([field] (P& x, float v)
        {
            if constexpr (std::is_same_v<T, bool>)      field (x) = v > 0.5f;
            else if constexpr (std::is_same_v<T, int>)  field (x) = (int) std::lround (v);
            else                                        field (x) = v;
        });
        getters.push_back ([field] (P& x) { return (float) field (x); });
        return params.back();
    }
    template <typename F> ParamDef& number (const juce::String& id, const juce::String& name, const juce::String& label, float lo, float hi, float mid, const char* unit, F f, const juce::String& tip = {})
    { return add ({ id, name, label, ParamDef::number, lo, hi, 0, mid, unit, {}, tip }, f); }
    template <typename F> ParamDef& integer (const juce::String& id, const juce::String& name, const juce::String& label, int lo, int hi, F f, const juce::String& tip = {})
    { return add ({ id, name, label, ParamDef::integer, (float) lo, (float) hi, 0, 0, {}, {}, tip }, f); }
    // The chips' envelope rates and attenuations, turned round so that up is longer or louder.
    template <typename F> void upward (const juce::String& id, const juce::String& name, const juce::String& label, int lo, int hi, F f, const juce::String& tip)
    { integer (id, name, label, lo, hi, f, tip).reversed = true; }
    template <typename F> void choice (const juce::String& id, const juce::String& name, const juce::String& label, const juce::StringArray& items, F f, const juce::String& tip = {})
    { add ({ id, name, label, ParamDef::choice, 0, (float) items.size() - 1.0f, 0, 0, {}, items, tip }, f); }
    template <typename F> void toggle (const juce::String& id, const juce::String& name, const juce::String& label, F f, const juce::String& tip = {})
    { add ({ id, name, label, ParamDef::toggle, 0, 1, 0, 0, {}, {}, tip }, f); }

    void patch (const juce::String& patchName, P x)
    {
        factory.push_back ({ patchName, valuesOf (x) });
    }
    // Puts the factory patches under headings, in this order.
    void group (const std::vector<std::pair<const char*, std::vector<const char*>>>& groups)
    {
        std::vector<Patch> sorted;
        for (auto& [heading, names] : groups)
            for (auto* patchName : names)
            {
                const auto found = std::find_if (factory.begin(), factory.end(), [&] (auto& f) { return f.name == patchName; });
                jassert (found != factory.end());
                if (found == factory.end()) continue;
                found->group = heading;
                sorted.push_back (*found);
                factory.erase (found);
            }
        jassert (factory.empty());
        sorted.insert (sorted.end(), factory.begin(), factory.end());
        factory = std::move (sorted);
    }

    // Filter, LFO and aliasing: the same everywhere, so learning one plugin teaches them all.
    // 'shape' maps a P& to its ShapeParams. Ids are returned without their prefix.
#define SHAPE(member) [shape] (P& x) -> auto& { return shape (x).member; }
    template <typename F>
    juce::StringArray addFilter (const juce::String& pre, const juce::String& title, F shape, bool oneShot = false)
    {
        choice (pre + "filterType", title + "Filter Type", "Type", { "Off", "Low 12", "Low 24", "Band", "High" }, SHAPE (filterType));
        number (pre + "cutoff", title + "Filter Cutoff", "Cutoff", 20, 20000, 1000, " Hz", SHAPE (cutoff));
        number (pre + "resonance", title + "Filter Resonance", "Reso", 0, 1, 0.5f, "", SHAPE (resonance));
        number (pre + "filterEnv", title + "Filter Envelope Amount", "Env Amt", -8, 8, 0, " oct", SHAPE (filterEnv));
        number (pre + "filterAttack", title + "Filter Attack", "Attack", 0.1f, 5000, 100, " ms", SHAPE (attackMs));
        number (pre + "filterDecay", title + "Filter Decay", "Decay", 5, 8000, 400, " ms", SHAPE (decayMs));
        number (pre + "filterSustain", title + "Filter Sustain", "Sustain", 0, 1, 0.5f, "", SHAPE (sustain));
        if (! oneShot) number (pre + "filterRelease", title + "Filter Release", "Release", 5, 8000, 400, " ms", SHAPE (releaseMs));
        number (pre + "filterVelocity", title + "Filter Velocity", "Velocity", 0, 6, 3, " oct", SHAPE (filterVelocity));
        juce::StringArray ids { "filterType", "cutoff", "resonance", "filterEnv", "filterAttack", "filterDecay", "filterSustain", "filterRelease", "filterVelocity" };
        if (oneShot) ids.removeString ("filterRelease");
        if (! isDrums) { number (pre + "keyTrack", title + "Filter Key Tracking", "Key Trk", 0, 1, 0.5f, "", SHAPE (keyTrack)); ids.add ("keyTrack"); }
        return ids;
    }

    template <typename F>
    juce::StringArray addLfo (const juce::String& pre, const juce::String& title, F shape, bool hasPitch)
    {
        juce::StringArray ids { "lfoShape", "lfoRate", "lfoDelay" };
        choice (pre + "lfoShape", title + "LFO Shape", "Shape", { "Triangle", "Sine", "Ramp Down", "Ramp Up", "Square", "Random S&H" }, SHAPE (lfoShape));
        number (pre + "lfoRate", title + "LFO Rate", "Rate", 0.05f, 60, 4, " Hz", SHAPE (lfoRate));
        number (pre + "lfoDelay", title + "LFO Delay", "Delay", 0, 3000, 400, " ms", SHAPE (lfoDelayMs)).off = ParamDef::atMin;
        if (hasPitch) { number (pre + "lfoPitch", title + "LFO to Pitch", "Pitch", 0, 24, 1, " st", SHAPE (lfoPitch), isDrums ? "" : "The mod wheel adds vibrato on top"); ids.add ("lfoPitch"); }
        number (pre + "lfoFilter", title + "LFO to Filter", "Filter", 0, 5, 1.5f, " oct", SHAPE (lfoFilter));
        number (pre + "lfoAmp", title + "LFO to Level", "Level", 0, 1, 0.5f, "", SHAPE (lfoAmp));
        toggle (pre + "lfoSync", title + "LFO Key Sync", "Key Sync", SHAPE (lfoSync), "Restart the LFO on every note");
        ids.addArray ({ "lfoFilter", "lfoAmp", "lfoSync" });
        return ids;
    }

    // The time LFO 1 takes to fade in. Delay used to set that as well, so older patches take it from there.
    // It came after all the other parameters, but sits beside Delay.
    template <typename F> void addLfoAttack (const juce::String& pre, const juce::String& title, F shape)
    {
        auto& attack = number (pre + "lfoAttack", title + "LFO Attack", "Attack", 0, 3000, 400, " ms", SHAPE (lfoAttackMs), "How long the LFO takes to fade in, after Delay. Both start on every note");
        attack.off = ParamDef::atMin;
        attack.since = 12;
        attack.from = pre + "lfoDelay";
        showAfter (pre + "lfoDelay", pre + "lfoAttack");
    }
    // And how much of it there is, likewise.
    template <typename F> void addLfoAmount (const juce::String& pre, const juce::String& title, F shape)
    {
        auto& amount = number (pre + "lfoAmount", title + "LFO Amount", "Amount", 0, 1, 0.5f, "", SHAPE (lfoAmount), "How large the whole LFO is. Pitch, Filter and Level say how far it takes each of them at 100 %");
        amount.percent = true;
        amount.since = 15;
        showAfter (pre + "lfoRate", pre + "lfoAmount");
    }
    void addLfoAmount()                                         // for everything but a kit
    {
        addLfoAmount ({}, {}, [] (P& x) -> auto& { return x.shape; });
        if constexpr (hasFx<P>::value)
            for (auto& [id, title, drum] : drumEffects) addLfoAmount (id + "_", title + " ", [drum = drum] (P& x) -> auto& { return x.fx[(size_t) drum]; });
    }
    void addLfoAttack()
    {
        addLfoAttack ({}, {}, [] (P& x) -> auto& { return x.shape; });
        if constexpr (hasFx<P>::value)
            for (auto& [id, title, drum] : drumEffects) addLfoAttack (id + "_", title + " ", [drum = drum] (P& x) -> auto& { return x.fx[(size_t) drum]; });
    }

    template <typename F>
    juce::StringArray addAliasing (const juce::String& pre, const juce::String& title, F shape, const juce::String& chipName)
    {
        number (pre + "chipClock", title + "Chip Clock", "Chip Clock", 5, 200, 50, " %", SHAPE (chipClock),
                "Clock speed of the emulated " + chipName + ". Notes stay in tune, but lower clocks make the chip itself alias, coarsen tuning, and slow its envelopes, as on real hardware");
        choice (pre + "resample", title + "Chip Output", "Output", { "Clean", "Linear", "Stepped" }, SHAPE (resampleMode),
                "How the chip's output reaches your sample rate. Clean: no added aliasing. Linear: some, with softened highs. Stepped: unfiltered, everything folds back");
        number (pre + "leak", title + "Alias Leak", "Leak", 0, 1, 0.5f, "", SHAPE (leak), "Clean output only: opens the anti-alias filter bit by bit, to blend in aliasing").off = ParamDef::atMin;
        params.back().percent = true;
        juce::StringArray ids { "chipClock", "resample", "leak" };
        ids.addArray (addCrusher (pre, title, shape));
        params[crushMix].tip = "How much of the aliasing you hear, from everything in this row. 0 %: the clean sound, as if none of it were set. 100 %: all of it";
        return ids;
    }

    template <typename F>
    juce::StringArray addCrusher (const juce::String& pre, const juce::String& title, F shape)
    {
        number (pre + "crushRate", title + "Crush Sample Rate", "Crush Rate", 500, 50000, 9000, " Hz", SHAPE (crushRate), "Resamples each voice at a low rate. Overtones above half this rate fold back as inharmonic tones").off = ParamDef::atMax;
        toggle (pre + "crushFilter", title + "Crush Pre-filter", "Pre-filter", SHAPE (crushPrefilter), "Softens the sound before crushing, for gentler aliasing");
        integer (pre + "crushBits", title + "Crush Bits", "Bits", 1, 16, SHAPE (crushBits), "Bit depth").off = ParamDef::atMax;
        number (pre + "crushJitter", title + "Crush Jitter", "Jitter", 0, 1, 0.5f, "", SHAPE (crushJitter), "Makes the crush clock unsteady, turning alias tones into noise").off = ParamDef::atMin;
        params.back().percent = true;
        choice (pre + "overflow", title + "Overflow", "Overflow", { "Off", "Clip", "Wrap", "Fold" }, SHAPE (overflow), "What happens when Drive pushes past full scale. Wrap is digital overflow");
        number (pre + "drive", title + "Drive", "Drive", 0, 36, 12, " dB", SHAPE (driveDb), "Needs Overflow set to Clip, Wrap or Fold");
        number (pre + "crushMix", title + "Crush Mix", "Mix", 0, 1, 0.5f, "", SHAPE (crushMix), "Balance between the plain and the crushed sound (Crush Rate through Drive). 0 %: no effect. 100 %: full effect").percent = true;
        crushMix = params.size() - 1;
        return { "crushRate", "crushFilter", "crushBits", "crushJitter", "overflow", "drive", "crushMix" };
    }

    // Panels with a graph of their envelope. 'pre' is what their ids start with.
    static PanelSpec filterPanel (const juce::String& title, const juce::StringArray& ids, const juce::String& pre = {})
    {
        const bool release = ids.contains (pre + "filterRelease");
        return { title, filterColour, ids, -1, [pre, release] (const ValueOf& v)
        {
            return EnvelopeView { psr::timedCurve (v (pre + "filterAttack"), v (pre + "filterDecay"), v (pre + "filterSustain"), release ? v (pre + "filterRelease") : -1.0f),
                                  v (pre + "filterType") < 0.5f ? 0.0f : v (pre + "filterEnv"), v (pre + "filterType") < 0.5f ? "filter is off" : "turn up Env Amt" };
        } };
    }
    static EnvelopeGraph drumGraph (const juce::String& id, const juce::String& clock = "chipClock")
    {
        return [id, clock] (const ValueOf& v)
        {
            const auto get = [&] (const char* suffix) { return juce::roundToInt (v (id + suffix)); };
            psr::OpllEnvelope e { get ("Attack"), get ("Decay"), get ("Sustain"), get ("Release") };
            e.drum = true;
            return EnvelopeView { psr::opllCurve (e, v (clock) * 0.01) };
        };
    }

    // An envelope on the crusher's Mix, started by every note. Drums have no key to let go, so theirs has no Release.
    template <typename F>
    PanelSpec addMixEnvelope (const juce::String& pre, const juce::String& title, const juce::String& heading, int pad, F shape)
    {
        const size_t first = params.size();
        number (pre + "mixEnv", title + "Mix Envelope Amount", "Env Amt", -1, 1, 0, "", SHAPE (mixEnv), "How much of the Mix knob's amount follows this envelope. 100 %: aliasing rises and falls with it, and is never more than Mix. Below 0: upside down, so the envelope takes the aliasing away").percent = true;
        number (pre + "mixAttack", title + "Mix Attack", "Attack", 0.1f, 5000, 100, " ms", SHAPE (mixAttackMs));
        number (pre + "mixDecay", title + "Mix Decay", "Decay", 5, 8000, 400, " ms", SHAPE (mixDecayMs));
        number (pre + "mixSustain", title + "Mix Sustain", "Sustain", 0, 1, 0.5f, "", SHAPE (mixSustain)).percent = true;
        if (! isKit) number (pre + "mixRelease", title + "Mix Release", "Release", 5, 8000, 400, " ms", SHAPE (mixReleaseMs));
        toggle (pre + "mixSmooth", title + "Mix Smoothing", "Smooth", SHAPE (mixSmooth), "On: Mix glides, whether the envelope or automation moves it. Off: it moves in small steps, which adds some grit of its own");
        juce::StringArray ids;
        for (size_t i = first; i < params.size(); ++i) { params[i].since = 5; ids.add (params[i].id); }
        return { heading, aliasColour, ids, -1, [this, pad] (const ValueOf& values)
        {
            const auto v = within (values, pad);
            const float amount = v ("mixEnv"), mix = v ("crushMix");
            const juce::String why = mix <= 0.0f ? "turn up Mix" : ! aliases (v) ? "no aliasing set" : "";
            auto curve = psr::timedCurve (v ("mixAttack"), v ("mixDecay"), v ("mixSustain"), isKit ? -1.0f : v ("mixRelease"));
            using Shaper = psr::VoiceShaper<1>;
            const auto now = [&] { if constexpr (isKit) { auto e = engine.live (pad).mixEnvelope(); if (! engine.live (pad).awake()) e.stage = Shaper::idle; return e; } else return engine.liveMixEnvelope(); }();
            const float attack = v ("mixAttack") * 0.001f, held = isKit ? 1e9f : curve.keyUp, seconds = now.stage == Shaper::attack ? now.level * attack : now.stage == Shaper::decay ? std::min (attack + now.ms * 0.001f, held) : curve.keyUp + now.ms * 0.001f;
            std::optional<psr::EnvelopeCurve::Point> dot;
            if (now.stage != Shaper::idle && seconds <= curve.end()) dot = { seconds, now.level };
            return EnvelopeView { std::move (curve), why.isEmpty() || amount == 0.0f ? amount : 0.0f, amount == 0.0f ? "turn up Env Amt" : why, dot };
        } };
    }
    void addMixEnvelope() { auto panel = addMixEnvelope ({}, {}, "ALIASING MIX ENVELOPE", 0, [] (P& x) -> auto& { return x.shape; }); columns.back().advanced.push_back ({ std::move (panel) }); }

    // LFO 2 and up
    bool aliasLfoTo (const ValueOf& v, int target) const
    {
        for (size_t n = 0; n < (size_t) lfoCount; ++n)
            if (const auto id = lfoId ((int) n); v (id + "On") > 0.5f && juce::roundToInt (v (id + "Target")) == target && v (id + "Module") < 0.5f && (v (id + "Amount") != 0.0f || amountMoves (n, v))) return true;
        return false;
    }
    bool aliases (const ValueOf& v) const                       // is there anything for Mix to mix in?
    {
        if (v ("crushRate") < 49999.0f || v ("crushBits") < 15.5f || v ("overflow") > 0.5f || aliasLfoTo (v, S::AliasLfo::crushRate) || aliasLfoTo (v, S::AliasLfo::crushBits)) return true;
        if (isKit && engineOf (v) == PadParams::analog) return false;                  // no chip
        return std::abs (v ("chipClock") - 100.0f) > 0.01f || v ("resample") > 0.5f || v ("leak") > 0.0f || aliasLfoTo (v, S::AliasLfo::clock) || aliasLfoTo (v, S::AliasLfo::leak);
    }
    // They came in stages, and hosts keep the order: first these for LFO 2 and 3, then addAliasLfoTimes, then addLfoModules.
    void addAliasLfos() { for (int n = 0; n < 2; ++n) { const size_t first = params.size(); lfoBasics (lfoId (n), lfoTitle (n), lfoField (n)); since (first, 6); addLfoPanel (n); } }
    void addAliasLfoTimes() { const size_t first = params.size(); for (int n = 0; n < 2; ++n) lfoTimes (lfoId (n), lfoTitle (n), lfoField (n)); since (first, 8); }
    // 'ops': the operators' names, and what their controls' ids start with.
    void addLfoModules (const juce::StringArray& names = {}, const juce::StringArray& ops = {}, bool fourOps = false)
    {
        lfoOps = ops;
        size_t first = params.size();
        for (int n = 0; n < 2; ++n) lfoModule (lfoId (n), lfoTitle (n), lfoField (n), names, fourOps);
        since (first, 9);
        first = params.size();
        for (int n = 0; n < moreLfos; ++n)
        {
            const auto id = lfoId (n), title = lfoTitle (n);
            if (n >= 2) { lfoBasics (id, title, lfoField (n)); lfoTimes (id, title, lfoField (n)); lfoModule (id, title, lfoField (n), names, fourOps); addLfoPanel (n); }
            lfoLinks (id, title, lfoField (n));
        }
        since (first, 10);
        for (auto& row : columns.back().advanced) for (auto& panel : row)          // leave out what this chip doesn't have
            for (int i = panel.ids.size(); --i >= 0;) if (panel.ids[i].startsWith ("lfo") && indexOf (panel.ids[i]) < 0) panel.ids.remove (i);
    }
    void since (size_t first, int version) { for (size_t i = first; i < params.size(); ++i) params[i].since = version; }
    static auto lfoField (int n) { return [n] (P& x) -> auto& { return x.shape.aliasLfos[(size_t) n]; }; }
    static juce::String lfoTitle (int n) { return "LFO " + juce::String (n + 2) + " "; }
    template <typename F> void lfoBasics (const juce::String& id, const juce::String& title, F shape, bool whole = true)
    {
        if (whole) choice (id + "Target", title + "Target", "Target", { "Off", "Mix", "Chip Clock", "Leak", "Jitter", "Crush Rate", "Bits" }, SHAPE (target), "The aliasing control that this LFO moves");
        else                                                    // all pads together: no chip
        {
            choice (id + "Target", title + "Target", "Target", { "Off", "Mix", "Jitter", "Crush Rate", "Bits" }, SHAPE (target), "The crusher control that this LFO moves");
            setters.back() = [shape] (P& x, float v) { shape (x).target = globalTargets[juce::jlimit (0, 4, juce::roundToInt (v))]; };
            getters.back() = [shape] (P& x) { return (float) std::distance (std::begin (globalTargets), std::find (std::begin (globalTargets), std::end (globalTargets), shape (x).target)); };
        }
        choice (id + "Shape", title + "Shape", "Shape", { "Triangle", "Sine", "Ramp Down", "Ramp Up", "Square", "Random S&H" }, SHAPE (shape), "Triangle goes up and back down in straight lines");
        number (id + "Rate", title + "Rate", "Rate", 0.02f, 60, 2, " Hz", SHAPE (rate));
        number (id + "Amount", title + "Amount", "Amount", -1, 1, 0, "", SHAPE (amount), "How far the LFO moves its target. Pitch: small amounts are fine steps for vibrato, 50 % is 3 semitones and 100 % is 24. Filter, and everything on an operator or engine but an operator's Pitch and Level: up to half the knob's range each way, or with One Way up to all of it to one side. LFO: Rate by up to 5 octaves each way, or 10 to one side; Amount like any other knob, and for LFO 1 its Pitch, Filter and Level in proportion. Level: down from the knob's setting, or up if Amount is below 0. Mix: it swings between none and the knob's amount, never more. Crush Rate and Bits: from the knob's setting towards the most crushed, or below 0 % towards the cleanest. Chip Clock, Leak and Jitter: between the knob's setting and this far above or below it").percent = true;
        toggle (id + "Sync", title + "Key Sync", "Key Sync", SHAPE (sync), "Restart the LFO on every note, with its Delay and Attack");
    }
    template <typename F> void lfoTimes (const juce::String& id, const juce::String& title, F shape)
    {
        const juce::String when = ". Starts on every note with Key Sync on; with it off, only when you play from silence";
        number (id + "Delay", title + "Delay", "Delay", 0, 5000, 500, " ms", SHAPE (delayMs), "How long the target stays at its knob's setting before the LFO begins" + when).off = ParamDef::atMin;
        number (id + "Attack", title + "Attack", "Attack", 0, 5000, 500, " ms", SHAPE (attackMs), "How long the LFO takes to fade in, after Delay" + when).off = ParamDef::atMin;
    }
    template <typename F> void lfoModule (const juce::String& id, const juce::String& title, F shape, const juce::StringArray& names, bool fourOps)
    {
        const bool hasOps = ! lfoOps.isEmpty();
        juce::StringArray modules { "Aliasing", "Filter", "Pitch" }, targets { "Multiple", "Pitch", "Level", "Attack", "Decay", "Sustain", "Release" };
        if (hasOps) modules.add ("Operator");
        modules.add ("LFO");
        if (fourOps) targets.addArray ({ "Detune", "Sus Fade" });
        choice (id + "Module", title + "Module", "Module", modules, SHAPE (module), "Which part of the synth this LFO moves. Pitch: all of it, every operator together. LFO: another LFO");
        if (! hasOps)
        {
            setters.back() = [this, shape] (P& x, float v) { shape (x).module = moduleFrom (v); };
            getters.back() = [shape] (P& x) { const int m = shape (x).module; return (float) (m == S::AliasLfo::otherLfo ? (int) S::AliasLfo::oper : m); };
        }
        choice (id + "FilterTarget", title + "Filter Target", "Target", { "Cutoff", "Resonance" }, SHAPE (filterTarget), "The filter control that this LFO moves. The filter must be on");
        if (! hasOps) return;
        choice (id + "Op", title + "Operator", "Operator", names, SHAPE (op), "The operator that this LFO moves");
        choice (id + "OpTarget", title + "Operator Target", "Target", targets, SHAPE (opTarget), "What the LFO moves on that operator, in the chip's own steps except for Pitch. Notes that are already sounding follow too; Attack shows on the next ones");
    }
    template <typename F> void lfoLinks (const juce::String& id, const juce::String& title, F shape)
    {
        juce::StringArray all { "LFO 1" };
        for (int m = 0; m < lfoCount; ++m) all.add (lfoTitle (m).trimEnd());
        toggle (id + "On", title + "On", "On", SHAPE (on), "Whether this LFO has been added");
        toggle (id + "OneWay", title + "One Way", "One Way", SHAPE (oneWay), "Off: the LFO swings both ways from the knob's setting, and goes flat where the knob runs out of range. On: it starts at the knob's setting and goes up from there, or down if Amount is below 0");
        choice (id + "Lfo", title + "Target LFO", "LFO", all, SHAPE (lfo), "The LFO that this one moves. It can be this one too");
        choice (id + "LfoTarget", title + "LFO Target", "Target", { "Rate", "Amount" }, SHAPE (lfoTarget), "What it moves there. LFO 1's Amount is its Pitch, Filter and Level together");
    }
    // The same for a drum pad, or for all of them, whose mix has no engine or pitch of its own.
    template <typename F> void kitLfoModule (const juce::String& id, const juce::String& title, F shape, bool whole)
    {
        using L = S::AliasLfo;
        juce::StringArray modules { "Aliasing", "Filter", "LFO" };
        if (whole) modules = { "Aliasing", "Filter", "Pitch", "Engine", "LFO", "Pad" };
        choice (id + "Module", title + "Module", "Module", modules, SHAPE (module), whole ? "Which part of the pad this LFO moves. Engine: a control of the analog, FM or digital sound itself. Pad: its level, pan, sweep or amp envelope. LFO: another LFO of this pad"
                                                                                          : "Which part this LFO moves. LFO: another LFO for all pads");
        setters.back() = [this, shape, whole] (P& x, float v) { shape (x).module = whole ? moduleFrom (v) : v > 1.5f ? (int) L::otherLfo : juce::roundToInt (v); };
        getters.back() = [shape, whole] (P& x) { const int m = shape (x).module; return m == L::source ? 3.0f : m == L::place ? 5.0f : m == L::otherLfo ? (whole ? 4.0f : 2.0f) : (float) m; };
        choice (id + "FilterTarget", title + "Filter Target", "Target", { "Cutoff", "Resonance" }, SHAPE (filterTarget), "The filter control that this LFO moves. The filter must be on");
        if (! whole) return;
        const juce::StringArray targets[3] = { { "Tone", "Tone Decay", "Click", "Noise", "Noise Decay", "Noise Tone", "Noise Clock" },
                                               { "Multiple", "Attack", "Decay", "Sustain", "Release", "Mod Level", "Mod Multiple", "Mod Attack", "Mod Decay", "Mod Sustain", "Mod Release", "Feedback" }, { "Decay", "DAC Bits" } };
        const char* engines[3] = { "Analog", "FM", "Digital" };
        for (size_t e = 0; e < 3; ++e)
            choice (id + sourceMenus[e], title + engines[e] + " Target", "Target", targets[e], [shape, e] (P& x) -> auto& { return shape (x).sourceTarget[e]; }, "The control of the pad's engine that this LFO moves. Attack and Click only show on the next hit");
    }
    // LFO 2 and up for a drum machine, all at once, after everything else.
    void addDrumLfos (const juce::StringArray& drums, const juce::StringArray& values, std::vector<juce::StringArray> knobs)
    {
        drumKnobs = std::move (knobs);
        const size_t first = params.size();
        for (int n = 0; n < lfoCount; ++n)
        {
            const auto id = lfoId (n), title = lfoTitle (n);
            const auto f = lfoField (n);
            lfoBasics (id, title, f);
            lfoTimes (id, title, f);
            choice (id + "Module", title + "Module", "Module", { "Aliasing", "Filter", "Drum", "LFO" }, [f] (P& x) -> auto& { return f (x).module; }, "What this LFO moves. Aliasing and Filter: the ones for all drums. Drum: one drum's own controls. LFO: another LFO");
            setters.back() = [this, f] (P& x, float v) { f (x).module = moduleFrom (v); };
            getters.back() = [f] (P& x) { const int m = f (x).module; return m == S::AliasLfo::source ? 2.0f : m == S::AliasLfo::otherLfo ? 3.0f : (float) m; };
            choice (id + "FilterTarget", title + "Filter Target", "Target", { "Cutoff", "Resonance" }, [f] (P& x) -> auto& { return f (x).filterTarget; }, "The filter control that this LFO moves. The filter must be on");
            choice (id + "Drum", title + "Drum", "Drum", drums, [f] (P& x) -> auto& { return f (x).op; }, "The drum that this LFO moves");
            choice (id + "DrumTarget", title + "Drum Target", "Target", values, [f] (P& x) -> auto& { return f (x).sourceTarget[0]; }, "The control of that drum. Those it doesn't have are greyed out. Attack, Click, Noise and the digital drums' Tune and Decay show on the next hit");
            lfoLinks (id, title, f);
            addLfoPanel (n);
        }
        since (first, 13);
        addAliasOneWay();
    }
    // Puts a control that came later beside the one it belongs with.
    void showAfter (const juce::String& neighbour, const juce::String& id)
    {
        for (auto& c : columns) for (auto& row : c.advanced) for (auto& panel : row)
            if (const int at = panel.ids.indexOf (neighbour); at >= 0) panel.ids.insert (at + 1, id);
    }
    template <typename F> void addAliasOneWay (const juce::String& id, const juce::String& title, F shape)
    {
        toggle (id + "AliasOneWay", title + "Aliasing One Way", "One Way", SHAPE (aliasOneWay), "On: the LFO moves the aliasing to one side of the knob's setting, and Mix between none and its knob. Off: it swings both ways from the knob, by up to half its range, and goes flat where the knob runs out. Set Mix, Crush Rate or Bits to the middle first");
        params.back().since = 13;
        showAfter (indexOf (id + "OneWay") >= 0 ? id + "OneWay" : id + "Attack", id + "AliasOneWay");
    }
    void addAliasOneWay() { for (int n = 0; n < lfoCount; ++n) addAliasOneWay (lfoId (n), lfoTitle (n), lfoField (n)); }
    void addLfoPanel (int n) { columns.back().advanced.push_back ({ lfoPanel (n, 0) }); }
    PanelSpec lfoPanel (int n, int pad)
    {
        const auto id = prefix (pad) + lfoId (n);
        juce::StringArray controls;
        for (auto* c : { "Module", "Op", "Drum", "Lfo", "Target", "FilterTarget", "DrumTarget", "OpTarget", "AnalogTarget", "FmTarget", "DigitalTarget", "LfoTarget", "Shape", "Rate", "Amount", "Delay", "Attack", "OneWay", "Sync" }) controls.add (id + c);
        if (isKit || ! drumKnobs.empty()) for (int i = controls.size(); --i >= 0;) if (indexOf (controls[i]) < 0) controls.remove (i);
        PanelSpec panel { lfoTitle (n).trimEnd(), lfoColour, controls, -1, [this, n, pad] (const ValueOf& v) { return lfoView ((size_t) n, within (v, pad), pad); },
            [this, n, pad, own = prefix (pad).length()] (const juce::String& control, const ValueOf& values)
            {
                using L = S::AliasLfo;
                const auto v = within (values, pad);
                const auto id = lfoId (n), plain = control.substring (own);
                const int module = moduleFrom (v (id + "Module"));
                const auto is = [&] (const char* c) { return plain == id + c; };
                for (int e = 0; e < 3; ++e) if (is (sourceMenus[e])) return module == L::source && engineOf (v) == e;
                if (is ("Drum") || is ("DrumTarget")) return module == L::source;
                if (is ("PadTarget")) return module == L::place;
                return is ("Target") || is ("AliasOneWay") ? module == L::aliasing : is ("FilterTarget") ? module == L::filter : is ("Op") || is ("OpTarget") ? module == L::oper : is ("Lfo") || is ("LfoTarget") ? module == L::otherLfo
                     : is ("OneWay") ? module != L::aliasing && ! (module == L::oper && juce::roundToInt (v (id + "OpTarget")) == L::level) : true;
            }, n };
        if (! drumKnobs.empty())
            panel.allows = [this, id] (const juce::String& control, int item, const ValueOf& v) { return control != id + "DrumTarget" || drumKnobs[(size_t) juce::roundToInt (v (id + "Drum"))][item].isNotEmpty(); };
        return panel;
    }
    // A drum's first LFO: its wave, what it reaches, and why it doesn't if the filter is off. 'pad' is for kits, whose engine says where it is.
    PanelSpec drumLfoPanel (const juce::String& title, const juce::StringArray& ids, const juce::String& pre, int pad = 0) const
    {
        return { title, lfoColour, ids, -1, [this, pre, pad, pitch = ids.contains (pre + "lfoPitch")] (const ValueOf& v)
        {
            const auto get = [&] (const char* id) { return v (pre + id); };
            const float amount = get ("lfoAmount");
            const float delay = get ("lfoDelay"), attack = get ("lfoAttack"), rate = get ("lfoRate"), filter = get ("lfoFilter"), level = get ("lfoAmp"), semitones = pitch ? get ("lfoPitch") : 0.0f, window = delay + attack > 2000.0f ? 12.0f : 4.0f;
            const int shape = juce::roundToInt (get ("lfoShape"));
            const bool filterOn = get ("filterType") > 0.5f;
            const auto fade = [delay, attack] (float ms) { return psr::lfoFade (ms, delay, attack); };
            // As tall as the largest of what it does; the whole height while it has none, to show the shape.
            const auto turned = [&] (const char* id, float x)
            {
                const auto& d = def (id);
                const float full = d.max - d.min;
                return d.kind != ParamDef::number || x <= d.min ? 0.0f : std::pow ((x - d.min) / full, std::log (0.5f) / std::log ((d.mid - d.min) / full));
            };
            const float most = std::max ({ pitch ? turned ("lfoPitch", semitones) : 0.0f, filterOn ? turned ("lfoFilter", filter) : 0.0f, turned ("lfoAmp", level) });
            const float tall = most * amount > 0.0f ? std::clamp (most * amount, 0.06f, 1.0f) : 1.0f;
            EnvelopeView view;
            const int cycles = (int) std::ceil (window * rate), perCycle = (juce::jmax (juce::jlimit (8, 64, 512 / cycles), (int) std::ceil (25.0f / rate)) + 3) / 4 * 4;      // so that peaks aren't missed
            for (int i = 0; i <= cycles * perCycle; ++i)
            {
                const float seconds = (float) i / ((float) perCycle * rate), step = std::sin ((float) (i / perCycle + 1) * 12.9898f) * 43758.547f;
                view.curve.add (std::min (seconds, window), 0.5f + 0.5f * tall * fade (seconds * 1000.0f) * psr::lfoValue (shape, (float) (i % perCycle) / (float) perCycle, 2.0f * (step - std::floor (step)) - 1.0f));
                if (seconds >= window) break;
            }
            juce::StringArray reaches;
            const auto plusMinus = juce::String::fromUTF8 ("\xc2\xb1");
            if (semitones > 0.0f) reaches.add (plusMinus + juce::String (semitones * amount, 1) + " st");
            if (filter > 0.0f) reaches.add (filterOn ? "filter " + plusMinus + juce::String (filter * amount, 1) + " oct" : juce::String ("filter is off"));
            if (level > 0.0f) reaches.add ("level -" + juce::String (juce::roundToInt (level * amount * 100.0f)) + " %");
            view.note = reaches.joinIntoString (", ");
            view.why = reaches.isEmpty() ? (pitch ? "turn up Pitch or Filter" : "turn up Filter or Level") : semitones <= 0.0f && level <= 0.0f && ! filterOn ? "set FILTER Type first" : amount <= 0.0f ? "turn up Amount" : "";
            view.amount = view.why.isEmpty() ? 1.0f : 0.0f;
            if constexpr (isKit)
                if (engine.live (pad).awake())
                {
                    const auto now = engine.live (pad).lfo1();
                    float at = now.ms * 0.001f;
                    if (const float steady = (delay + attack) * 0.001f; get ("lfoSync") < 0.5f) at = at < steady ? at : (std::ceil (steady * rate) + now.phase) / rate;
                    if (at > window) at -= std::ceil ((at - window) * rate) / rate;
                    view.dot = { std::clamp (at, 0.0f, window), 0.5f + 0.5f * tall * fade (now.ms) * psr::lfoValue (shape, now.phase, now.held) };
                }
            return view;
        } };
    }
    // Why moving this control of one drum's effects does nothing, if so.
    juce::String drumEffectOff (const juce::String& knob, const ValueOf& v) const
    {
        if (drumKnobs.empty() || ! knob.containsChar ('_')) return {};
        const auto pre = knob.upToLastOccurrenceOf ("_", true, false), what = knob.substring (pre.length());
        if ((what == "cutoff" || what == "resonance") && v (pre + "filterType") < 0.5f) return "turn on its filter";
        return what == "drive" && v (pre + "overflow") < 0.5f ? juce::String ("turn on its Overflow") : juce::String();
    }
    // What the target really does, from the bottom of its range to the top. The same length of time at any rate, so that
    // rates can be compared; only a long Delay and Attack need more.
    EnvelopeView lfoView (size_t n, const ValueOf& v, int pad) const
    {
        using L = S::AliasLfo;
        auto o = readLfo (n, v);
        const bool aliasing = o.module == L::aliasing;
        const float delay = o.delayMs * 0.001f, steady = delay + o.attackMs * 0.001f, window = steady > 2.0f ? 12.0f : 4.0f;
        const float base = o.target == L::mix ? v ("crushMix") : o.target == L::clock ? v ("chipClock") * 0.01f : o.target == L::leak ? v ("leak") : o.target == L::jitter ? v ("crushJitter")
                         : o.target == L::crushRate ? std::log10 (v ("crushRate") / 500.0f) * 0.5f : o.target == L::crushBits ? (v ("crushBits") - 1.0f) / 15.0f : 0.5f;
        const float direction = o.target == L::crushRate || o.target == L::crushBits ? -1.0f : 1.0f;
        const float low = o.target == L::clock ? 0.05f : 0.0f, high = o.target == L::clock ? 2.0f : 1.0f;
        const auto reachAliasing = [&] (float add, float fade = 1.0f) { return std::clamp (o.target == L::mix && o.goesOneWay() ? base * (1.0f - fade * std::max (0.0f, o.amount) + fade * add) : base + direction * fade * add, low, high) / high; };

        // Anything else: where the knob goes. A pitch has no knob to move along: its height is Amount.
        const auto knob = knobFor (o);
        const bool depths = movesDepths (o), oneWay = o.goesOneWay(), driven = amountMoves (n, v);
        const float semitones = std::abs (o.semitones()), tall = o.amount == 0.0f ? 1.0f : std::clamp (std::abs (o.amount), 0.06f, 1.0f);
        const auto valueAt = [&] (float change) { return movedValue (knob, v (knob), change); };
        const auto reachOther = [&] (float change)
        {
            if (o.movesPitch())
            {
                const float x = tall * change / (semitones > 0.0f ? semitones : 24.0f);
                return std::clamp (! oneWay ? 0.5f + 0.5f * x : o.amount < 0.0f ? 1.0f + x : x, 0.0f, 1.0f);
            }
            if (depths) return std::clamp (0.5f + 0.5f * change, 0.0f, 1.0f);
            if (knob.isEmpty() && o.module == L::source) return 0.5f;
            if (knob.isEmpty()) return std::clamp (1.0f - change, 0.0f, 1.0f);          // the YM2413's carrier, which starts at full level
            const auto& d = def (knob);
            const float x = isOctaves (knob) ? std::log (valueAt (change) / d.min) / std::log (d.max / d.min) : (valueAt (change) - d.min) / (d.max - d.min);
            return d.reversed ? 1.0f - x : x;
        };
        const auto offset = [&] (float phase, float held) { return psr::AliasModulation::change (o, phase, held); };
        const auto reach = [&] (float add, float fade = 1.0f) { return aliasing ? reachAliasing (add, fade) : reachOther (add * fade); };
        const float to = oneWay ? (o.movesPitch() ? o.semitones() : o.amount) : o.movesPitch() ? semitones : 0.5f * std::abs (o.amount), from = oneWay ? 0.0f : -to;
        const bool moves = std::abs (reach (to) - reach (from)) > 1e-4f;
        EnvelopeView view;
        if (delay > 0.0f) view.curve.add (0, reach (0, 0));
        const int cycles = (int) std::ceil ((window - delay) * o.rate), perCycle = (juce::jmax (juce::jlimit (8, 64, 512 / cycles), (int) std::ceil (25.0f / o.rate)) + 3) / 4 * 4;      // so that peaks aren't missed
        for (int i = 0; i <= cycles * perCycle; ++i)
        {
            const float phase = (float) (i % perCycle) / (float) perCycle, seconds = delay + (float) i / ((float) perCycle * o.rate);
            const float step = std::sin ((float) (i / perCycle + 1) * 12.9898f) * 43758.547f;                           // "Random" is only an example
            view.curve.add (std::min (seconds, window), reach (offset (phase, 2.0f * (step - std::floor (step)) - 1.0f), o.fade (seconds * 1000.0f)));
            if (seconds >= window) break;
        }
        if (! aliasing)
        {
            const bool level = o.module == L::oper && o.opTarget == L::level;
            const auto other = o.lfo == 0 ? juce::String ("LFO 1") : lfoTitle (o.lfo - 1).trimEnd();
            const auto idle = [&]                               // why moving another LFO does nothing
            {
                if (o.module != L::otherLfo) return false;
                if (o.lfo == 0) return ((has ("lfoPitch") ? v ("lfoPitch") : 0.0f) + v ("lfoFilter") + v ("lfoAmp")) * v ("lfoAmount") <= 0.0f;
                return v (lfoId (o.lfo - 1) + "On") > 0.5f && o.lfoTarget == L::lfoSpeed && v (lfoId (o.lfo - 1) + "Amount") == 0.0f && ! amountMoves ((size_t) o.lfo - 1, v);
            };
            view.why = o.module == L::source && knob.isEmpty() ? "this drum has none" : drumEffectOff (knob, v).isNotEmpty() ? drumEffectOff (knob, v) : o.amount == 0.0f && ! driven ? "turn up Amount" : o.module == L::otherLfo && o.lfo > 0 && v (lfoId (o.lfo - 1) + "On") < 0.5f ? "add " + other + " first" : idle() ? "turn up " + other : o.module == L::filter && v ("filterType") < 0.5f ? "turn on the filter"
                     : isKit && o.module == L::source && o.op == PadParams::fm && o.sourceTarget[PadParams::fm] >= PadParams::modLevel && v ("fmType") > 0.5f ? "needs 2-operator" : moves || driven ? "" : ! oneWay ? "turn up Amount" : (o.amount > 0.0f) == level ? "turn the target up" : "turn the target down";
            if (o.movesPitch())      view.note = (oneWay ? juce::String (o.amount < 0.0f ? "-" : "+") : juce::String::fromUTF8 ("\xc2\xb1")) + juce::String (semitones, 2) + " st";
            else if (depths)         view.note = juce::String (juce::roundToInt (100.0f * (1.0f + std::min (from, to)))) + " to " + juce::String (juce::roundToInt (100.0f * (1.0f + std::max (from, to)))) + " %";
            else if (knob.isEmpty() && o.module == L::source) view.note = {};
            else if (knob.isEmpty()) view.note = "down to " + juce::String (juce::roundToInt (-48.0f * to)) + " dB";
            else
            {
                const auto& d = def (knob);
                const bool up = reach (to) >= reach (from);
                const auto say = [&] (float change) { const float x = valueAt (change); return d.text (knob == "cutoff" ? std::round (x) : x); };
                view.note = say (up ? from : to) + " to " + say (up ? to : from);
                if (! drumKnobs.empty() && o.module == L::source)   // still at the end of its range with a fifth less
                {
                    const auto flat = [&] (float change) { const float x = valueAt (change); return std::abs (change) > 0.0f && (x <= d.min || x >= d.max) && valueAt (0.8f * change) == x; };
                    if (flat (to) || flat (from)) view.note << ", cut off";
                }
                else if (const float wanted = isOctaves (knob) ? 10.0f * std::abs (to) / std::log2 (d.max / d.min) : std::abs (to);
                    std::abs (reach (to) - reach (0)) < wanted - 0.07f || (! oneWay && std::abs (reach (from) - reach (0)) < wanted - 0.07f)) view.note << ", cut off";
            }
            if (driven && o.amount == 0.0f) view.note = "Amount is moved";
        }
        else view.why = o.target == L::none ? "choose a target" : isKit && engineOf (v) == PadParams::analog && (o.target == L::clock || o.target == L::leak) ? "needs FM or Digital" : (o.target == L::clock || o.target == L::leak) && has ("digitalLevel") && v ("digitalLevel") < -59.9f ? "turn up Digital" : o.amount == 0.0f && ! driven ? "turn up Amount" : ! moves && ! driven ? (o.target == L::mix ? "turn up Mix" : o.amount * direction > 0.0f ? "turn the target down" : "turn the target up")
                 : o.target == L::jitter && v ("crushRate") >= 49999.0f && ! aliasLfoTo (v, L::crushRate) ? "needs Crush Rate" : o.target == L::leak && v ("resample") > 0.5f ? "needs Clean output" : o.target == L::mix && ! aliases (v) ? "no aliasing set" : "";
        view.amount = view.why.isEmpty() ? 1.0f : 0.0f;

        // The dot crosses the graph, then goes back by whole cycles to where the LFO had just faded in.
        const auto now = liveLfo (pad, n);
        if (driven) o.amount = now.amount;                      // the line is what the knobs say; the dot is where it really is
        float at = now.ms * 0.001f;
        if (at >= steady)
        {
            const float back = std::max (1.0f, std::floor ((window - steady) * o.rate));
            at = delay + (now.cycles + now.phase) / o.rate;
            if (at > window) at = delay + (std::max (0.0f, now.cycles - back * std::ceil ((at - window) * o.rate / back)) + now.phase) / o.rate;
        }
        view.dot = { std::min (at, window), reach (offset (now.phase, now.held), o.fade (now.ms)) };
        return view;
    }

    // One drum's own effects, for that drum's column. They come before the ones for all drums.
    // 'from' names the drum whose effects older patches used for this one.
    void addDrumEffects (const juce::String& columnTitle, int drum, const juce::String& id, const juce::String& title, const juce::String& from = {})
    {
        const size_t first = params.size();
        const auto shape = [drum] (P& x) -> auto& { return x.fx[(size_t) drum]; };
        const auto own = [&id] (juce::StringArray ids) { for (auto& x : ids) x = id + "_" + x; return ids; };
        drumEffects.push_back ({ id, title, drum });
        const auto filter = own (addFilter (id + "_", title + " ", shape, true)), lfo = own (addLfo (id + "_", title + " ", shape, false)), crusher = own (addCrusher (id + "_", title + " ", shape));
        for (size_t i = first; i < params.size(); ++i)
        {
            params[i].since = from.isEmpty() ? 2 : 3;
            if (from.isNotEmpty()) params[i].from = from + params[i].id.substring (id.length());
        }
        for (auto& c : columns)
            if (c.title == columnTitle)
                for (auto& row : { RowSpec { filterPanel ("FILTER", filter, id + "_") }, RowSpec { drumLfoPanel ("LFO", lfo, id + "_") }, RowSpec { { "CRUSHER", aliasColour, crusher } } }) c.advanced.push_back (row);
    }

    // Everything that acts on the whole instrument, as its last columns: pitch for synths, then a
    // master column whose advanced rows hold the effects. 'top' and 'extra' add to that column.
    void addShaping (int maxVoices, const juce::String& chipName, const juce::StringArray& top = {}, const RowSpec& extra = {})
    {
        const auto shape = [] (P& x) -> auto& { return x.shape; };
        if (! isDrums)
        {
            integer ("octave", "Octave", "Octave", -3, 3, SHAPE (octave));
            integer ("semitone", "Semitone", "Semi", -12, 12, SHAPE (semitone));
            number ("fine", "Fine Tune", "Fine", -100, 100, 0, " ct", SHAPE (fine));
            number ("glide", "Glide", "Glide", 0, 2000, 150, " ms", SHAPE (glideMs)).off = ParamDef::atMin;
            number ("pitchEnv", "Pitch Envelope Amount", "Env Amt", -48, 48, 0, " st", SHAPE (pitchEnv), "Each note starts this far off pitch and slides into tune");
            number ("pitchEnvTime", "Pitch Envelope Time", "Env Time", 5, 2000, 120, " ms", SHAPE (pitchEnvMs));
            integer ("bend", "Pitch Bend Range", "Bend", 0, 24, SHAPE (bendRange));
            integer ("voices", "Voices", "Voices", 1, maxVoices, SHAPE (voices), "1 = mono");
        }
        toggle ("velocity", "Velocity", "Velocity", SHAPE (velocity));
        number ("spread", "Stereo Spread", "Spread", 0, 1, 0.5f, "", SHAPE (spread));
        number ("level", "Level", "Level", -48, 12, -12, " dB", SHAPE (level));

        const auto filter = addFilter ({}, {}, shape), lfo = addLfo ({}, {}, shape, ! isDrums), aliasing = addAliasing ({}, {}, shape, chipName);
        if (! isDrums)
            columns.push_back ({ "PITCH", { "octave", "semitone", "fine", "glide" }, { { { "PITCH ENVELOPE AND BEND", pitchColour, { "pitchEnv", "pitchEnvTime", "bend" } } } } });

        juce::StringArray main = top, output { "velocity" };
        output.add ("spread");
        if (! isDrums) main.add ("voices");
        while (main.size() < 3) main.insert (0, "");
        main.add ("level");
        RowSpec last { drumLfoPanel (isDrums ? "LFO" : "LFO 1", lfo, {}), { "OUTPUT", outColour, output } };
        std::vector<RowSpec> advanced { { filterPanel ("FILTER", filter) }, last, { { "ALIASING", aliasColour, aliasing } } };
        if (! extra.empty()) advanced.insert (advanced.begin(), extra);
        columns.push_back ({ isDrums ? "ALL DRUMS" : "MASTER", main, advanced });
    }

    std::vector<float> valuesOf (P& x) const
    {
        std::vector<float> v;
        for (auto& g : getters) v.push_back (g (x));
        return v;
    }

    struct DrumEffects { juce::String id, title; int drum; };
    std::vector<DrumEffects> drumEffects;
    P initial;
    size_t crushMix = 0;                                        // index of the Mix last added
private:
    P p;
    std::vector<std::function<void (P&, float)>> setters;
    std::vector<std::function<float (P&)>> getters;
    Engine engine;
};

#undef SHAPE

template <typename Synth> std::unique_ptr<InstrumentFor<Synth>> begin (const char* name, const char* subtitle, juce::Colour accent, bool drums = false)
{
    auto i = std::make_unique<InstrumentFor<Synth>>();
    i->name = name;
    i->subtitle = subtitle;
    i->accent = accent;
    i->isDrums = drums;
    if constexpr (! std::is_same_v<Synth, DrumDesigner>) i->initial.shape.level = drums ? -6.0f : -12.0f;
    return i;
}

// ---- YM2413 -----------------------------------------------------------------------------------
std::unique_ptr<Instrument> makeYm2413()
{
    auto i = begin<ChipSynth<OpllCore>> ("PSR YM2413", "2-operator FM (OPLL)", fmColour);
    using P = OpllCore::Params;
    i->initial.shape.voices = OpllCore::numVoices;
    i->initial.patch = OpllPatch::fromRegisters (opllRom[2].registers);

    const auto addOperator = [&] (const juce::String& id, const juce::String& name, auto op)
    {
        i->integer (id + "Mult", name + "Multiple", "Multiple", 0, 15, [op] (P& p) -> auto& { return op (p).mult; }, "Frequency ratio. 0 = half");
        i->upward (id + "Attack", name + "Attack", "Attack", 0, 15, [op] (P& p) -> auto& { return op (p).attack; }, "Higher = slower. 15 = silent");
        i->upward (id + "Decay", name + "Decay", "Decay", 0, 15, [op] (P& p) -> auto& { return op (p).decay; }, "Higher = longer");
        i->upward (id + "Sustain", name + "Sustain Level", "Sustain", 0, 15, [op] (P& p) -> auto& { return op (p).sustainLevel; }, "Higher = louder");
        i->upward (id + "Release", name + "Release", "Release", 0, 15, [op] (P& p) -> auto& { return op (p).release; }, "Higher = longer. With Hold off, this is also the fade while a key is held");
        i->integer (id + "Ksl", name + "Key Scale Level", "Key Level", 0, 3, [op] (P& p) -> auto& { return op (p).keyScaleLevel; }, "Softens higher notes");
        i->toggle (id + "Held", name + "Hold", "Hold", [op] (P& p) -> auto& { return op (p).held; }, "On: stays at the sustain level while the key is down");
        i->toggle (id + "Ksr", name + "Key Scale Rate", "Key Rate", [op] (P& p) -> auto& { return op (p).keyScaleRate; }, "Faster envelopes on higher notes");
        i->toggle (id + "Trem", name + "Tremolo", "Tremolo", [op] (P& p) -> auto& { return op (p).tremolo; }, "The chip's fixed 3.7 Hz tremolo");
        i->toggle (id + "Vib", name + "Vibrato", "Vibrato", [op] (P& p) -> auto& { return op (p).vibrato; }, "The chip's fixed 6.1 Hz vibrato");
        i->toggle (id + "Half", name + "Half Sine", "Half Sine", [op] (P& p) -> auto& { return op (p).halfSine; }, "Rectified waveform: hollow, buzzier");
    };
    i->upward ("modLevel", "Modulator Level", "Mod Level", 0, 63, [] (P& p) -> auto& { return p.patch.modLevel; }, "Brightness. Higher = stronger modulation");
    i->integer ("feedback", "Feedback", "Feedback", 0, 7, [] (P& p) -> auto& { return p.patch.feedback; });
    addOperator ("mod", "Modulator ", [] (P& p) -> auto& { return p.patch.mod; });
    addOperator ("car", "Carrier ", [] (P& p) -> auto& { return p.patch.car; });
    i->toggle ("sustain", "Chip Sustain", "Chip Sus", [] (P& p) -> auto& { return p.sustain; }, "The keyboard's Sustain button: long release");

    const auto ids = [] (const juce::String& id, std::initializer_list<const char*> suffixes) { juce::StringArray a; for (auto* s : suffixes) a.add (id + s); return a; };
    const auto advanced = [&] (const juce::String& id) -> std::vector<RowSpec>
    { return { { { "ENVELOPE", fmColour, ids (id, { "Attack", "Decay", "Sustain", "Release", "Held" }), -1, [id] (const ValueOf& v)
        {
            const auto get = [&] (const char* suffix) { return juce::roundToInt (v (id + suffix)); };
            return EnvelopeView { psr::opllCurve ({ get ("Attack"), get ("Decay"), get ("Sustain"), get ("Release"), get ("Held") != 0, get ("Ksr") != 0, id == "car", v ("sustain") > 0.5f }, chipSpeed (v)) };
        } }, { "KEYBOARD AND CHIP LFO", fmColour, ids (id, { "Ksl", "Ksr", "Trem", "Vib" }) } } }; };
    i->columns.push_back ({ "MODULATOR", { "modMult", "modPitch", "modHalf", "feedback", "modLevel" }, advanced ("mod") });
    i->columns.push_back ({ "CARRIER", { "carMult", "carPitch", "carHalf", "sustain" }, advanced ("car") });
    i->addShaping (OpllCore::numVoices, "YM2413");
    i->addAliasLfos();
    i->integer ("modPitch", "Modulator Pitch", "Pitch", -24, 24, [] (P& p) -> auto& { return p.patch.mod.pitch; },     // newer than the rest, so last in the host's list
                "Semitones, on top of Multiple. Changes the tone, not the note: 7 is rough and deeper, 12 is the same as doubling Multiple. The real chip can't do this");
    i->params.back().since = 7;
    i->integer ("carPitch", "Carrier Pitch", "Pitch", -24, 24, [] (P& p) -> auto& { return p.patch.car.pitch; },
                "Semitones, on top of Multiple. Moves the note you hear: 7 = a fifth up. Set the Modulator's Pitch to the same to keep the tone. The real chip can't do this");
    i->params.back().since = 7;
    i->addAliasLfoTimes();
    i->addLfoModules ({ "Modulator", "Carrier" }, { "mod", "car" });
    i->columns.back().main.insert (0, "");                      // keeps the master Level at the bottom, beside Mod Level

    i->addLfoAttack();
    i->addAliasOneWay();
    i->addLfoAmount();
    for (auto& voice : opllRom)
    {
        auto p = i->initial;
        p.patch = OpllPatch::fromRegisters (voice.registers);
        i->patch (voice.name, p);
    }
    const auto variant = [&] (const char* name, size_t rom, auto edit) { auto p = i->initial; p.patch = OpllPatch::fromRegisters (opllRom[rom].registers); edit (p.shape); i->patch (name, p); };
    variant ("Alias: Underclocked Organ", 7, [] (S& s) { s.chipClock = 22; });
    variant ("Alias: 8-bit Trumpet", 6, [] (S& s) { s.crushRate = 7000; s.crushBits = 8; });
    variant ("Alias: Glass Vibes", 11, [] (S& s) { s.crushRate = 5200; s.crushMix = 0.45f; s.spread = 0.5f; });
    variant ("Alias: Wrapped Bass", 12, [] (S& s) { s.overflow = S::wrap; s.driveDb = 9; s.filterType = S::lowPass24; s.cutoff = 500; s.filterEnv = 3; s.decayMs = 350; s.voices = 1; s.glideMs = 60; });
    variant ("Filter Sweep Synth", 9, [] (S& s) { s.filterType = S::lowPass24; s.cutoff = 400; s.resonance = 0.6f; s.filterEnv = 4; s.attackMs = 300; s.decayMs = 1500; s.sustain = 0.3f; s.spread = 0.6f; });
    return i;
}

// ---- YM3806 -----------------------------------------------------------------------------------
std::unique_ptr<Instrument> makeYm3806()
{
    auto i = begin<ChipSynth<OpqCore>> ("PSR YM3806", "4-operator FM (OPQ, PSR-60/70)", fmColour);
    using P = OpqCore::Params;
    i->initial.shape.voices = OpqCore::numVoices;
    i->initial.patch = opqPresets[0].patch;

    for (int n = 0; n < 4; ++n)
    {
        const auto id = "op" + juce::String (n + 1), name = "Op " + juce::String (n + 1) + " ";
        const auto add = [&] (const char* suffix, const char* full, const char* label, int lo, int hi, int OpqOperator::* m, const char* tip)
        { i->integer (id + suffix, name + full, label, lo, hi, [n, m] (P& p) -> auto& { return p.patch.ops[(size_t) n].*m; }, tip); };
        const auto envelope = [&] (const char* suffix, const char* full, const char* label, int hi, int OpqOperator::* m, const char* tip)
        { i->upward (id + suffix, name + full, label, 0, hi, [n, m] (P& p) -> auto& { return p.patch.ops[(size_t) n].*m; }, tip); };
        envelope ("Level", "Level", "Level", 127, &OpqOperator::level, "Higher = louder. On a modulator this is brightness");
        add ("Mult", "Multiple", "Multiple", 0, 15, &OpqOperator::mult, "Frequency ratio. 0 = half");
        add ("Detune", "Detune", "Detune", -31, 31, &OpqOperator::detune, "");
        envelope ("Attack", "Attack", "Attack", 31, &OpqOperator::attack, "Higher = slower. 31 = silent");
        envelope ("Decay", "Decay", "Decay", 31, &OpqOperator::decay, "Higher = longer");
        envelope ("Sustain", "Sustain Level", "Sustain", 15, &OpqOperator::sustainLevel, "Higher = louder");
        envelope ("Fade", "Sustain Fade", "Sus Fade", 31, &OpqOperator::sustainRate, "How long the sound takes to fade while the key is held. Higher = longer. Off = it holds steady");
        i->params.back().off = ParamDef::atMax;
        envelope ("Release", "Release", "Release", 15, &OpqOperator::release, "Higher = longer");
        add ("Ksr", "Key Scale Rate", "Key Rate", 0, 3, &OpqOperator::keyScaleRate, "Faster envelopes on higher notes");
        i->choice (id + "Wave", name + "Wave", "Wave", { "Sine", "Half" }, [n] (P& p) -> auto& { return p.patch.ops[(size_t) n].wave; });
        i->toggle (id + "Trem", name + "Tremolo", "Tremolo", [n] (P& p) -> auto& { return p.patch.ops[(size_t) n].tremolo; }, "Respond to the chip LFO's Amp depth");
        i->columns.push_back ({ "OPERATOR " + juce::String (n + 1), { id + "Mult", id + "Pitch", id + "Detune", id + "Wave", id + "Level" },
                                { { { "ENVELOPE", fmColour, { id + "Attack", id + "Decay", id + "Sustain", id + "Fade", id + "Release" }, -1, [id] (const ValueOf& v)
                                {
                                    const auto get = [&] (const char* suffix) { return juce::roundToInt (v (id + suffix)); };
                                    OpqOperator o;
                                    o.attack = get ("Attack"); o.decay = get ("Decay"); o.sustainLevel = get ("Sustain"); o.sustainRate = get ("Fade"); o.release = get ("Release"); o.keyScaleRate = get ("Ksr");
                                    return EnvelopeView { psr::opqCurve (o, v ("reverb") > 0.5f, chipSpeed (v)) };
                                } }, { "KEYBOARD AND CHIP LFO", fmColour, { id + "Ksr", id + "Trem" } } } } });
        i->columns.back().role = [n] (const ValueOf& v)         // the main one is the loudest, or the last of several
        {
            const int heard = psr::opqCarriers[juce::jlimit (0, 7, juce::roundToInt (v ("algorithm")))];
            int main = 3;
            for (int o = 2; o >= 0; --o)
                if ((heard >> o & 1) != 0 && v ("op" + juce::String (o + 1) + "Level") < v ("op" + juce::String (main + 1) + "Level")) main = o;        // stored as attenuation
            return n == main ? ColumnSpec::mainCarrier : (heard >> n & 1) != 0 ? ColumnSpec::carrier : ColumnSpec::modulator;
        };
    }
    i->integer ("algorithm", "Algorithm", "Algorithm", 0, 7, [] (P& p) -> auto& { return p.patch.algorithm; },
                "0-3: only op 4 is heard, the rest modulate. 4: two 2-op pairs (1>2, 3>4). 5: op 1 modulates 2, 3 and 4. 6: 1>2, plus 3 and 4. 7: all four heard. The label on each operator says what it is now");
    i->integer ("feedback", "Feedback", "Feedback", 0, 7, [] (P& p) -> auto& { return p.patch.feedback; }, "Operator 1 modulating itself");
    i->number ("pair", "Pair Offset", "Pair Offs", -24, 24, 0, " st", [] (P& p) -> auto& { return p.pairOffset; }, "Tunes operators 1+3 away from 2+4, a feature unique to this chip");
    i->integer ("chipLfoRate", "Chip LFO Rate", "LFO Rate", 0, 7, [] (P& p) -> auto& { return p.lfoRate; });
    i->integer ("chipLfoPitch", "Chip LFO Pitch Depth", "LFO Pitch", 0, 7, [] (P& p) -> auto& { return p.lfoPitch; });
    i->integer ("chipLfoAmp", "Chip LFO Amp Depth", "LFO Amp", 0, 3, [] (P& p) -> auto& { return p.lfoAmp; }, "Affects operators with Tremolo on");
    i->toggle ("reverb", "Chip Reverb", "Reverb", [] (P& p) -> auto& { return p.reverb; }, "The chip's pseudo-reverb: a slow tail after release");
    i->columns.push_back ({ "VOICE", { "algorithm", "feedback", "pair" }, { { { "CHIP LFO AND REVERB", fmColour, { "chipLfoRate", "chipLfoPitch", "chipLfoAmp", "reverb" } } } } });
    i->columns.back().diagram = true;
    i->addShaping (OpqCore::numVoices, "YM3806");
    i->addMixEnvelope();
    i->addAliasLfos();
    for (int n = 0; n < 4; ++n)                                 // newer than the rest, so last in the host's list
    {
        i->integer ("op" + juce::String (n + 1) + "Pitch", "Op " + juce::String (n + 1) + " Pitch", "Pitch", -24, 24, [n] (P& p) -> auto& { return p.patch.ops[(size_t) n].pitch; },
                    "Semitones, on top of Multiple. 7 = a fifth, 12 = an octave. On an operator you hear it adds a note; on a modulator it changes the tone. The real chip can't do this");
        i->params.back().since = 7;
    }
    i->addAliasLfoTimes();
    i->addLfoModules ({ "1", "2", "3", "4" }, { "op1", "op2", "op3", "op4" }, true);
    i->columns.back().main.insert (0, "");                      // keeps the master Level beside the operators'

    i->addLfoAttack();
    i->addAliasOneWay();
    i->addLfoAmount();
    for (auto& voice : opqPresets) { auto p = i->initial; p.patch = voice.patch; i->patch (voice.name, p); }
    const auto variant = [&] (const char* name, size_t from, auto edit) { auto p = i->initial; p.patch = opqPresets[from].patch; edit (p); i->patch (name, p); };
    variant ("Alias: Underclocked Bell", 8, [] (P& p) { p.shape.chipClock = 25; p.shape.spread = 0.6f; });
    variant ("Alias: Broken E. Piano", 0, [] (P& p) { p.shape.crushRate = 6500; p.shape.crushBits = 9; p.shape.crushMix = 0.6f; });
    variant ("Alias: Folded Lead", 10, [] (P& p) { p.shape.overflow = S::fold; p.shape.driveDb = 8; p.shape.crushRate = 14000; p.shape.voices = 1; p.shape.glideMs = 80; p.shape.level = -15; });
    variant ("Fifth Stack", 1, [] (P& p) { p.pairOffset = 7; p.shape.filterType = S::lowPass12; p.shape.cutoff = 900; p.shape.filterEnv = 3; p.shape.decayMs = 600; p.shape.sustain = 0.4f; });
    variant ("Power Fifths", 0, [] (P& p)                       // two 2-operator voices, a fifth apart
    {
        OpqOperator mod, car;
        mod.level = 26; mod.decay = 9; mod.sustainLevel = 3; mod.release = 7;
        car.level = 4; car.decay = 6; car.sustainLevel = 2; car.release = 7;
        p.patch.algorithm = 4; p.patch.feedback = 5;
        p.patch.ops = { mod, car, mod, car };
        p.patch.ops[2].pitch = p.patch.ops[3].pitch = 7;
        p.patch.ops[2].detune = 3;
    });
    variant ("Minor Stab", 0, [] (P& p)                         // four operators, four notes
    {
        p.patch.algorithm = 7; p.patch.feedback = 4;
        const int notes[4] = { 0, 3, 7, 12 };
        for (size_t n = 0; n < 4; ++n)
        {
            OpqOperator o;
            o.level = n == 0 ? 12 : 10; o.decay = 13; o.sustainLevel = 5; o.sustainRate = 10; o.release = 7; o.wave = 1; o.pitch = notes[n];
            p.patch.ops[n] = o;
        }
    });
    for (auto& voice : opqMatchedPresets) { auto p = i->initial; p.patch = voice.patch; p.shape.level += voice.trim; i->patch (voice.name, p); }
    variant ("Alias: Crushed Attack", 0, [] (P& p) { p.shape.crushRate = 5000; p.shape.crushBits = 8; p.shape.mixEnv = 1; p.shape.mixDecayMs = 250; });
    variant ("Alias: Rusting Strings", 2, [] (P& p) { p.shape.crushRate = 7000; p.shape.crushMix = 0.8f; p.shape.mixEnv = 1; p.shape.mixAttackMs = 2500; p.shape.mixSustain = 1; p.shape.mixReleaseMs = 600; p.shape.mixSmooth = true; });
    i->group ({ { "Keys",   { "E. Piano", "Soft Tines", "Round E. Piano", "Simple Keys", "Quartz Keys", "Classic FM", "Clavi", "Medieval Lute", "Jazz Organ", "Pipe Organ" } },
                { "Bells",  { "Vibes", "Marimba", "Bell", "Hollow Bell", "Metal Bell", "Cold Metal", "Space Harp" } },
                { "Bass",   { "Finger Bass", "Deep Bass", "Solid Bass", "Log Bass", "Hollow Bass", "Mono Bass", "Buzz Bass", "Saw Bass", "Dark Metal" } },
                { "Pads, strings and brass", { "Strings", "Glass Strings", "Swell Pad", "Soft Swell", "Soft Glow", "Steel Pad", "Slow Chorus", "Brass", "Bright Brass", "Horn Synth", "Fifth Stack", "Flute", "Drone Reed" } },
                { "Leads",  { "Synth Lead", "Square Synth", "Wasp Lead", "Nasal Lead", "Old Radio", "Techno Blip", "Power Fifths", "Minor Stab" } },
                { "Aliasing", { "Alias: Underclocked Bell", "Alias: Broken E. Piano", "Alias: Folded Lead", "Alias: Crushed Attack", "Alias: Rusting Strings" } } });
    return i;
}

// ---- Rhythmic 6 -------------------------------------------------------------------------------
std::unique_ptr<Instrument> makeRhythmic6()
{
    auto i = begin<ChipSynth<DsgCore>> ("Rhythmic 6", "VTech / YM2163 square-wave synth", dsgColour);
    using P = DsgCore::Params;
    i->initial.shape.voices = DsgCore::numVoices;
    i->initial.shape.spread = 0.5f;
    i->choice ("wave", "Wave", "Wave", { "Strings", "Organ", "Clarinet", "Piano", "Harpsi" }, [] (P& p) -> auto& { return p.wave; }, "The chip's five built-in waveforms");
    i->choice ("envelope", "Envelope", "Envelope", { "Pluck", "Soft", "Pluck+Hold", "Gate", "ADSR" }, [] (P& p) -> auto& { return p.envelope; }, "The chip's four fixed envelopes, or your own ADSR");
    i->toggle ("sustain", "Sustain", "Sustain", [] (P& p) -> auto& { return p.sustain; }, "The panel's Sustain button: 1.2 s release on the chip's envelopes");
    i->number ("attack", "Attack", "Attack", 0.1f, 5000, 100, " ms", [] (P& p) -> auto& { return p.attackMs; }, "Used when Envelope is ADSR");
    i->number ("decay", "Decay", "Decay", 1, 8000, 400, " ms", [] (P& p) -> auto& { return p.decayMs; }, "Used when Envelope is ADSR");
    i->number ("sustainLevel", "Sustain Level", "Sus Level", 0, 1, 0.5f, "", [] (P& p) -> auto& { return p.sustainLevel; }, "Used when Envelope is ADSR");
    i->number ("release", "Release", "Release", 1, 8000, 400, " ms", [] (P& p) -> auto& { return p.releaseMs; }, "Used when Envelope is ADSR");
    i->integer ("dacBits", "DAC Bits", "DAC Bits", 2, 7, [] (P& p) -> auto& { return p.dacBits; }, "The real chip has 7");
    i->columns.push_back ({ "WAVE", { "wave", "dacBits" }, {} });
    i->columns.push_back ({ "ENVELOPE", { "envelope", "sustain" }, { { { "ADSR (WHEN ENVELOPE IS SET TO ADSR)", dsgColour, { "attack", "decay", "sustainLevel", "release" }, -1, [] (const ValueOf& v)
    {
        DsgCore::Params p;                                      // the graph follows whichever envelope is chosen
        p.envelope = juce::roundToInt (v ("envelope")); p.sustain = v ("sustain") > 0.5f;
        p.attackMs = v ("attack"); p.decayMs = v ("decay"); p.sustainLevel = v ("sustainLevel"); p.releaseMs = v ("release");
        return EnvelopeView { psr::dsgCurve (p) };
    } } } } });
    i->addShaping (DsgCore::numVoices, "YM2163");
    i->addAliasLfos();
    i->addAliasLfoTimes();
    i->addLfoModules();

    // The ten panel names are the real ones; which wave and envelope each used is inferred.
    struct Preset { const char* name; int wave, envelope; bool sustain; };
    i->addLfoAttack();
    i->addAliasOneWay();
    i->addLfoAmount();
    for (auto& x : { Preset { "Organ", 1, 3, false }, { "Music Box", 2, 0, false }, { "Oboe", 4, 1, false }, { "Guitar", 3, 0, false }, { "Trumpet", 0, 2, false },
                     { "Clarinet", 2, 1, false }, { "Violin", 0, 1, false }, { "Harpsichord", 4, 0, false }, { "Accordion", 1, 1, false }, { "Piano", 3, 2, true } })
    {
        auto p = i->initial;
        p.wave = x.wave; p.envelope = x.envelope; p.sustain = x.sustain;
        i->patch (x.name, p);
    }
    const auto variant = [&] (const char* name, int wave, int envelope, auto edit) { auto p = i->initial; p.wave = wave; p.envelope = envelope; edit (p); i->patch (name, p); };
    variant ("Alias: Raw Violin", 0, 1, [] (P& p) { p.shape.resampleMode = 2; p.shape.lfoPitch = 0.2f; p.shape.lfoDelayMs = p.shape.lfoAttackMs = 300; });
    variant ("Alias: Slow Clock Music Box", 2, 0, [] (P& p) { p.shape.chipClock = 12; p.shape.resampleMode = 2; });
    variant ("Alias: Dial-up Harpsichord", 4, 0, [] (P& p) { p.shape.crushRate = 6000; p.dacBits = 5; });
    variant ("Acid Toy", 0, 4, [] (P& p) { p.attackMs = 1; p.decayMs = 250; p.sustainLevel = 0.5f; p.releaseMs = 40; p.shape.voices = 1; p.shape.glideMs = 50; p.shape.filterType = S::lowPass24; p.shape.cutoff = 250; p.shape.resonance = 0.85f; p.shape.filterEnv = 4; p.shape.decayMs = 220; p.shape.octave = -1; });
    variant ("Slow Pad", 0, 4, [] (P& p) { p.attackMs = 700; p.decayMs = 1500; p.sustainLevel = 0.7f; p.releaseMs = 1500; p.shape.filterType = S::lowPass12; p.shape.cutoff = 1500; p.shape.lfoRate = 0.4f; p.shape.lfoFilter = 0.8f; p.shape.spread = 0.9f; });
    return i;
}

// ---- FM drums ---------------------------------------------------------------------------------
std::unique_ptr<Instrument> makeFmDrums()
{
    auto i = begin<FmDrumSynth> ("PSR FM Drums", "YM2413 rhythm mode", drumColour, true);
    using P = FmDrumParams;
    const auto addDrum = [&] (const juce::String& id, const juce::String& name, FmDrumOperator P::* m, int maxLevel, bool wave)
    {
        const auto add = [&] (const char* suffix, const char* label, int hi, int FmDrumOperator::* f, const char* tip)
        { i->integer (id + suffix, name + " " + label, label, 0, hi, [m, f] (P& p) -> auto& { return (p.*m).*f; }, tip); };
        const auto envelope = [&] (const char* label, int FmDrumOperator::* f, const char* tip)
        { i->upward (id + label, name + " " + label, label, 0, 15, [m, f] (P& p) -> auto& { return (p.*m).*f; }, tip); };
        i->upward (id + "Level", name + " Level", "Level", 0, maxLevel, [m] (P& p) -> auto& { return (p.*m).level; }, maxLevel > 15 ? "Brightness. Higher = stronger modulation" : "Higher = louder");
        add ("Mult", "Multiple", 15, &FmDrumOperator::mult, "Frequency ratio. 0 = half");
        envelope ("Attack", &FmDrumOperator::attack, "Higher = slower. 15 = silent");
        envelope ("Decay", &FmDrumOperator::decay, "Higher = longer");
        envelope ("Sustain", &FmDrumOperator::sustainLevel, "Level where Decay hands over to Release. Higher = louder");
        envelope ("Release", &FmDrumOperator::release, "The tail. Higher = longer");
        if (wave) i->toggle (id + "Half", name + " Half Sine", "Half Sine", [m] (P& p) -> auto& { return (p.*m).halfSine; });
    };
    addDrum ("kick", "Kick", &P::kick, 15, true); addDrum ("kickMod", "Kick Mod", &P::kickMod, 63, true);
    addDrum ("snare", "Snare", &P::snare, 15, false); addDrum ("hat", "Hat", &P::hat, 15, false);
    addDrum ("tom", "Mid Tom", &P::tom, 15, false); addDrum ("cymbal", "Cymbal", &P::cymbal, 15, false);
    i->integer ("kickFeedback", "Kick Feedback", "Feedback", 0, 7, [] (P& p) -> auto& { return p.kickFeedback; });
    i->number ("kickTune", "Kick Tune", "Tune", -24, 36, 0, " st", [] (P& p) -> auto& { return p.kickTune; });
    i->number ("snareTune", "Snare and Hat Tune", "Tune", -24, 36, 0, " st", [] (P& p) -> auto& { return p.snareTune; }, "Snare and hat share one channel on the chip, so this moves both");
    i->number ("tomTune", "Mid Tom and Cymbal Tune", "Tune", -24, 36, 0, " st", [] (P& p) -> auto& { return p.tomTune; }, "Toms and cymbal share one channel on the chip: the cymbal follows this one");
    const auto tomColumn = [&] (const char* title, const juce::String& id, const char* pad, int note) -> ColumnSpec
    { return { title, { id + "Tune", id + "Decay", id + "Release", id + "Level" }, { { { title, drumColour, { id + "Mult", id + "Attack", id + "Sustain" }, -1, i->drumGraph (id) } } }, { { pad, note } } }; };
    i->columns = {
        { "KICK", { "kickTune", "kickDecay", "kickRelease", "kickLevel" },
          { { { "KICK", drumColour, { "kickMult", "kickAttack", "kickSustain", "kickHalf" }, -1, i->drumGraph ("kick") } },
            { { "KICK MODULATOR", fmColour, { "kickModLevel", "kickFeedback", "kickModMult", "kickModAttack", "kickModDecay", "kickModSustain", "kickModRelease", "kickModHalf" }, -1, i->drumGraph ("kickMod") } } }, { { "Kick", 36 } } },
        { "SNARE",  { "snareTune", "snareDecay", "snareRelease", "snareLevel" },   { { { "SNARE", drumColour, { "snareMult", "snareAttack", "snareSustain" }, -1, i->drumGraph ("snare") } } }, { { "Snare", 38 } } },
        tomColumn ("LOW TOM", "tomLow", "Low", 41), tomColumn ("MID TOM", "tom", "Mid", 45), tomColumn ("HIGH TOM", "tomHigh", "High", 48),
        { "HAT",    { "", "hatDecay", "hatRelease", "hatLevel" },           { { { "HAT", drumColour, { "hatMult", "hatAttack", "hatSustain" }, -1, i->drumGraph ("hat") } } }, { { "Hat", 42 } } },
        { "CYMBAL", { "", "cymbalDecay", "cymbalRelease", "cymbalLevel" }, { { { "CYMBAL", drumColour, { "cymbalMult", "cymbalAttack", "cymbalSustain" }, -1, i->drumGraph ("cymbal") } } }, { { "Cymbal", 49 } } } };
    i->addShaping (1, "YM2413");
    i->addDrumEffects ("KICK", FmDrumCore::kick, "kick", "Kick");
    i->addDrumEffects ("SNARE", FmDrumCore::snare, "snare", "Snare");
    i->addDrumEffects ("MID TOM", FmDrumCore::tom, "tom", "Mid Tom");
    i->addDrumEffects ("HAT", FmDrumCore::hat, "hat", "Hat");
    i->addDrumEffects ("CYMBAL", FmDrumCore::cymbal, "cymbal", "Cymbal");

    // The low and high toms: older patches had one set of tom controls, six semitones apart.
    const size_t first = i->params.size();
    addDrum ("tomLow", "Low Tom", &P::tomLow, 15, false); addDrum ("tomHigh", "High Tom", &P::tomHigh, 15, false);
    for (size_t n = first; n < i->params.size(); ++n) i->params[n].from = "tom" + i->params[n].id.fromFirstOccurrenceOf (n < first + (i->params.size() - first) / 2 ? "tomLow" : "tomHigh", false, false);
    const auto tomTune = [&] (const char* id, const char* name, float offset, float P::* f)
    {
        auto& d = i->number (id, name, "Tune", -24 + offset, 36 + offset, offset, " st", [f] (P& p) -> auto& { return p.*f; });
        d.from = "tomTune";
        d.fromOffset = offset;
    };
    tomTune ("tomLowTune", "Low Tom Tune", -6, &P::tomLowTune);
    tomTune ("tomHighTune", "High Tom Tune", 6, &P::tomHighTune);
    for (size_t n = first; n < i->params.size(); ++n) i->params[n].since = 3;
    i->addDrumEffects ("LOW TOM", P::tomLowFx, "tomLow", "Low Tom", "tom");
    i->addDrumEffects ("HIGH TOM", P::tomHighFx, "tomHigh", "High Tom", "tom");

    i->addLfoAttack();
    {
        std::vector<juce::StringArray> knobs;                   // as FmDrumParams::move has them
        for (const juce::String drum : { "kick", "kickMod", "snare", "tomLow", "tom", "tomHigh", "hat", "cymbal" })
        {
            juce::StringArray row;
            for (const char* what : { "Tune", "Level", "Mult", "Attack", "Decay", "Sustain", "Release", "Feedback", "_cutoff", "_resonance", "_crushRate", "_crushBits", "_drive", "_crushMix" })
                row.add (i->indexOf (drum + what) >= 0 && drum + what != "snareMult" ? drum + what : juce::String());      // the chip makes its snare from the hat's phase
            knobs.push_back (row);
        }
        i->addDrumLfos ({ "Kick", "Kick Mod", "Snare", "Low Tom", "Mid Tom", "High Tom", "Hat", "Cymbal" },
                        { "Tune", "Level", "Multiple", "Attack", "Decay", "Sustain", "Release", "Feedback", "Cutoff", "Resonance", "Crush Rate", "Bits", "Drive", "Crush Mix" }, std::move (knobs));
    }
    i->addLfoAmount();
    const auto variant = [&] (const char* name, auto edit) { auto p = i->initial; edit (p); i->patch (name, p); };
    variant ("YM2413 Kit", [] (P&) {});
    variant ("Tight Kit", [] (P& p) { p.kick.decay = 10; p.snare.decay = 10; p.snare.release = 10; p.cymbal.release = 8; p.kickTune = 3; });
    variant ("Deep Kit", [] (P& p) { p.kickTune = -7; p.snareTune = -5; p.tomTune = -7; p.tomLowTune = -13; p.tomHighTune = -1; p.kick.release = 8; p.kick.decay = 6; });
    variant ("Alias: Arcade Kit", [] (P& p) { p.shape.crushRate = 6000; p.shape.crushBits = 6; });
    variant ("Alias: Underclocked Kit", [] (P& p) { p.shape.chipClock = 30; p.shape.resampleMode = 2; });
    variant ("Alias: Overflow Kit", [] (P& p) { p.shape.overflow = S::wrap; p.shape.driveDb = 10; p.shape.crushRate = 18000; p.shape.level = -12; });
    variant ("Split Effects Kit", [] (P& p)
    {
        auto& kick = p.fx[FmDrumCore::kick];     kick.filterType = S::lowPass24; kick.cutoff = 300; kick.filterEnv = 3; kick.decayMs = 90;
        auto& snare = p.fx[FmDrumCore::snare];   snare.crushRate = 6000; snare.crushBits = 7;
        for (int t : { (int) FmDrumCore::tom, (int) P::tomLowFx, (int) P::tomHighFx }) { auto& tom = p.fx[(size_t) t]; tom.overflow = S::fold; tom.driveDb = 14; tom.filterType = S::lowPass12; tom.cutoff = 1800; }
        auto& hat = p.fx[FmDrumCore::hat];       hat.filterType = S::highPass; hat.cutoff = 5000; hat.resonance = 0.4f;
        auto& cymbal = p.fx[FmDrumCore::cymbal]; cymbal.filterType = S::bandPass; cymbal.cutoff = 5000; cymbal.resonance = 0.5f; cymbal.lfoRate = 7; cymbal.lfoFilter = 1.5f;
    });
    return i;
}

// ---- Rhythmic 6 drums -------------------------------------------------------------------------
std::unique_ptr<Instrument> makeRhythmicDrums()
{
    auto i = begin<RhythmicDrumSynth> ("Rhythmic 6 Drums", "Analog and YM2163 percussion", drumColour, true);
    using P = RhythmicDrumParams;
    using A = AnalogDrumParams;
    const auto analog = [&] (const char* id, const char* name, const char* label, float lo, float hi, float mid, const char* unit, float A::* f, const char* tip = "")
    { i->number (id, name, label, lo, hi, mid, unit, [f] (P& p) -> auto& { return p.analog.*f; }, tip); };
    analog ("kickTune", "Kick Tune", "Tune", 30, 160, 60, " Hz", &A::kickTune);
    analog ("kickSweep", "Kick Sweep Start", "Sweep", 30, 1200, 180, " Hz", &A::kickSweep, "Pitch the kick falls from");
    analog ("kickSweepTime", "Kick Sweep Time", "Swp Time", 5, 400, 40, " ms", &A::kickSweepMs);
    analog ("kickDecay", "Kick Decay", "Decay", 15, 1500, 120, " ms", &A::kickDecayMs);
    analog ("kickClick", "Kick Click", "Click", 0, 1, 0.5f, "", &A::kickClick);
    analog ("kickLevel", "Kick Level", "Level", 0, 1.5f, 0.75f, "", &A::kickLevel);
    analog ("snareTune", "Snare Tune", "Tune", 80, 600, 190, " Hz", &A::snareTune);
    analog ("snareDecay", "Snare Body Decay", "Body", 5, 500, 45, " ms", &A::snareDecayMs);
    analog ("snareNoise", "Snare Noise", "Noise", 0, 1.5f, 0.75f, "", &A::snareNoise);
    analog ("snareNoiseDecay", "Snare Noise Decay", "Decay", 10, 1000, 80, " ms", &A::snareNoiseMs);
    analog ("snareTone", "Snare Noise Tone", "Tone", 200, 12000, 2500, " Hz", &A::snareTone);
    analog ("snareLevel", "Snare Level", "Level", 0, 1.5f, 0.75f, "", &A::snareLevel);
    // Older patches had one set of tom controls; the low and high toms were these far from its pitch.
    const auto addTom = [&] (const juce::String& id, const juce::String& name, size_t t, float pitch)
    {
        const size_t first = i->params.size();
        i->number (id + "Tune", name + " Tune", "Tune", 50 * pitch, 600 * pitch, 140 * pitch, " Hz", [t] (P& p) -> auto& { return p.analog.toms[t].tune; }).fromScale = pitch;
        i->number (id + "Sweep", name + " Sweep", "Sweep", 1, 6, 1.7f, " x", [t] (P& p) -> auto& { return p.analog.toms[t].sweep; });
        i->number (id + "Decay", name + " Decay", "Decay", 15, 1500, 120, " ms", [t] (P& p) -> auto& { return p.analog.toms[t].decayMs; });
        i->number (id + "Level", name + " Level", "Level", 0, 1.5f, 0.75f, "", [t] (P& p) -> auto& { return p.analog.toms[t].level; });
        if (id != "tom") for (size_t n = first; n < i->params.size(); ++n) { i->params[n].from = "tom" + i->params[n].label; i->params[n].since = 3; }
    };
    addTom ("tom", "Mid Tom", 1, 1.0f);
    analog ("hatTone", "Hat Tone", "Tone", 500, 14000, 6000, " Hz", &A::hatTone);
    analog ("hatClosed", "Closed Hat Decay", "Closed", 5, 300, 30, " ms", &A::hatClosedMs);
    analog ("hatOpen", "Open Hat Decay", "Open", 30, 2000, 180, " ms", &A::hatOpenMs);
    analog ("noiseClock", "Noise Clock", "Noise Clk", 500, 40000, 9000, " Hz", &A::noiseClock, "Clock of the shift-register noise. Low values turn hats and snares gritty and tonal");
    analog ("hatLevel", "Hat Level", "Level", 0, 1.5f, 0.75f, "", &A::hatLevel);

    using D = Ym2163::RhythmVoicing;
    const auto digital = [&] (const char* id, const char* name, const char* label, float lo, float hi, float mid, const char* unit, float D::* f)
    { i->number (id, name, label, lo, hi, mid, unit, [f] (P& p) -> auto& { return p.digital.*f; }); };
    digital ("dKick", "Digital Kick Tune", "Tune", 30, 600, 100, " Hz", &D::kickHz);
    digital ("dKickDecay", "Digital Kick Decay", "Decay", 10, 2000, 250, " ms", &D::kickMs);
    digital ("dConga", "Mid Tom Digital Tune", "Tune", 60, 2000, 260, " Hz", &D::congaHz);
    digital ("dCongaDecay", "Mid Tom Digital Decay", "Decay", 10, 2000, 180, " ms", &D::congaMs);
    digital ("dSnare", "Digital Snare Tune", "Tune", 60, 2000, 300, " Hz", &D::snareHz);
    digital ("dSnareDecay", "Digital Snare Decay", "Decay", 10, 2000, 130, " ms", &D::snareMs);
    digital ("dClosed", "Digital Closed Hat Decay", "Closed", 5, 500, 45, " ms", &D::closedMs);
    digital ("dOpen", "Digital Open Hat Decay", "Open", 20, 3000, 300, " ms", &D::openMs);
    i->integer ("dacBits", "DAC Bits", "DAC Bits", 2, 7, [] (P& p) -> auto& { return p.dacBits; });
    i->number ("analogLevel", "Analog Level", "Analog", -60, 6, -12, " dB", [] (P& p) -> auto& { return p.analogLevel; }).off = ParamDef::atMin;
    i->number ("digitalLevel", "Digital Level", "Digital", -60, 6, -12, " dB", [] (P& p) -> auto& { return p.digitalLevel; }, "The YM2163's own drums, which the keyboard never used").off = ParamDef::atMin;

    const auto tomColumn = [] (const char* title, const juce::String& id, const juce::String& conga, const char* pad, int note) -> ColumnSpec
    { return { title, { id + "Tune", id + "Decay", id + "Sweep", id + "Level" }, { { { "DIGITAL CONGA", dsgColour, { conga, conga + "Decay" } } } }, { { pad, note } } }; };
    i->columns = {
        { "KICK",  { "kickTune", "kickDecay", "kickClick", "kickLevel" },
          { { { "PITCH SWEEP", drumColour, { "kickSweep", "kickSweepTime" } }, { "DIGITAL KICK", dsgColour, { "dKick", "dKickDecay" } } } }, { { "Kick", 36 } } },
        { "SNARE", { "snareTune", "snareNoiseDecay", "snareNoise", "snareLevel" },
          { { { "BODY AND NOISE", drumColour, { "snareDecay", "snareTone" } }, { "DIGITAL SNARE", dsgColour, { "dSnare", "dSnareDecay" } } } }, { { "Snare", 38 }, { "Rim", 37 }, { "Clap", 39 } } },
        tomColumn ("LOW TOM", "tomLow", "dCongaLow", "Low", 41), tomColumn ("MID TOM", "tom", "dConga", "Mid", 45), tomColumn ("HIGH TOM", "tomHigh", "dCongaHigh", "High", 48),
        { "HATS",  { "hatTone", "hatClosed", "hatOpen", "hatLevel" },
          { { { "DIGITAL HATS", dsgColour, { "dClosed", "dOpen" } } } }, { { "Closed", 42 }, { "Open", 46 }, { "Cymbal", 49 } } } };
    i->addShaping (1, "YM2163 (digital drums only)", { "analogLevel", "digitalLevel" }, { { "NOISE AND DAC", drumColour, { "noiseClock", "dacBits" } } });
    i->addDrumEffects ("KICK", P::kickFx, "kick", "Kick");
    i->addDrumEffects ("SNARE", P::snareFx, "snare", "Snare");
    i->addDrumEffects ("MID TOM", P::tomMidFx, "toms", "Mid Tom");
    i->addDrumEffects ("HATS", P::hatsFx, "hats", "Hats");

    addTom ("tomLow", "Low Tom", 0, 0.72f);
    addTom ("tomHigh", "High Tom", 2, 1.4f);
    const auto addConga = [&] (const juce::String& id, const juce::String& name, P::Conga P::* c)
    {
        auto& tune = i->number (id, name + " Digital Tune", "Tune", 60, 2000, 260, " Hz", [c] (P& p) -> auto& { return (p.*c).hz; });
        tune.from = "dConga"; tune.since = 3;
        auto& decay = i->number (id + "Decay", name + " Digital Decay", "Decay", 10, 2000, 180, " ms", [c] (P& p) -> auto& { return (p.*c).ms; });
        decay.from = "dCongaDecay"; decay.since = 3;
    };
    addConga ("dCongaLow", "Low Tom", &P::congaLow);
    addConga ("dCongaHigh", "High Tom", &P::congaHigh);
    i->addDrumEffects ("LOW TOM", P::tomLowFx, "tomLow", "Low Tom", "toms");
    i->addDrumEffects ("HIGH TOM", P::tomHighFx, "tomHigh", "High Tom", "toms");

    i->addLfoAttack();
    {
        std::vector<juce::StringArray> knobs {                  // as RhythmicDrumParams::move has them
            { "kickTune", "kickDecay", "kickLevel", "kickSweep", "kickSweepTime", "kickClick", "", "", "", "", "dKick", "dKickDecay", "" },
            { "snareTune", "snareNoiseDecay", "snareLevel", "", "", "", "snareNoise", "snareDecay", "snareTone", "", "dSnare", "dSnareDecay", "" },
            { "tomLowTune", "tomLowDecay", "tomLowLevel", "tomLowSweep", "", "", "", "", "", "", "dCongaLow", "dCongaLowDecay", "" },
            { "tomTune", "tomDecay", "tomLevel", "tomSweep", "", "", "", "", "", "", "dConga", "dCongaDecay", "" },
            { "tomHighTune", "tomHighDecay", "tomHighLevel", "tomHighSweep", "", "", "", "", "", "", "dCongaHigh", "dCongaHighDecay", "" },
            { "", "hatClosed", "hatLevel", "", "", "", "", "", "hatTone", "hatOpen", "", "dClosed", "dOpen" } };
        const char* effects[] = { "kick", "snare", "tomLow", "toms", "tomHigh", "hats" };
        for (size_t d = 0; d < knobs.size(); ++d) for (const char* what : { "_cutoff", "_resonance", "_crushRate", "_crushBits", "_drive", "_crushMix" }) knobs[d].add (juce::String (effects[d]) + what);
        i->addDrumLfos ({ "Kick", "Snare", "Low Tom", "Mid Tom", "High Tom", "Hats" },
                        { "Tune", "Decay", "Level", "Sweep", "Sweep Time", "Click", "Noise", "Body", "Tone", "Open Decay", "Digital Tune", "Digital Decay", "Digital Open", "Cutoff", "Resonance", "Crush Rate", "Bits", "Drive", "Crush Mix" }, std::move (knobs));
    }
    i->addLfoAmount();
    const auto variant = [&] (const char* name, auto edit) { auto p = i->initial; edit (p); i->patch (name, p); };
    variant ("Analog Kit", [] (P&) {});
    variant ("Digital Kit", [] (P& p) { p.analogLevel = -60; p.digitalLevel = 0; });
    variant ("Layered Kit", [] (P& p) { p.digitalLevel = -8; });
    variant ("Boom Kit", [] (P& p) { p.analog.kickTune = 42; p.analog.kickDecayMs = 420; p.analog.kickSweep = 240; p.analog.snareNoiseMs = 160; for (auto& t : p.analog.toms) t.decayMs = 260; });
    variant ("Alias: Gritty Noise", [] (P& p) { p.analog.noiseClock = 4500; p.shape.crushRate = 9000; p.shape.crushBits = 7; });
    variant ("Alias: Broken Toy", [] (P& p) { p.digitalLevel = -3; p.analogLevel = -6; p.shape.chipClock = 10; p.shape.resampleMode = 2; p.shape.crushRate = 4000; p.shape.crushMix = 0.6f; });
    variant ("Split Effects Kit", [] (P& p)
    {
        auto& kick = p.fx[0];  kick.overflow = S::clip; kick.driveDb = 10; kick.filterType = S::lowPass24; kick.cutoff = 900;
        auto& snare = p.fx[1]; snare.crushRate = 6500; snare.crushBits = 6;
        for (int t : { P::tomLowFx, P::tomMidFx, P::tomHighFx }) { auto& tom = p.fx[(size_t) t]; tom.overflow = S::fold; tom.driveDb = 9; tom.filterType = S::lowPass12; tom.cutoff = 1500; }
        auto& hats = p.fx[3];  hats.filterType = S::bandPass; hats.cutoff = 6000; hats.resonance = 0.5f; hats.lfoShape = S::random; hats.lfoRate = 9; hats.lfoFilter = 1.5f; hats.lfoSync = false;
    });
    return i;
}

// ---- Drum designer ----------------------------------------------------------------------------
std::unique_ptr<Instrument> makeDrumDesigner()
{
    auto i = begin<DrumDesigner> ("Drum Designer", "Up to 16 pads: analog, FM, digital", drumColour, true);
    using P = DrumDesigner::Params;
    using Pad = PadParams;
    using Op = FmDrumOperator;
    constexpr int numPads = DrumDesigner::numPads;
    static constexpr int notes[numPads] = { 36, 35, 38, 37, 39, 42, 46, 41, 45, 48, 49, 56, 40, 44, 47, 51 };
    static constexpr float pans[numPads] = { 0, 0, 0, -0.2f, 0.15f, 0.3f, 0.3f, -0.35f, 0, 0.35f, -0.4f, 0.4f, 0, 0, 0, 0 };
    constexpr int kitSize = 12;                                 // pads in the factory kits; the rest wait to be added
    i->initial.repeat = true;
    for (int n = 0; n < numPads; ++n)
    {
        auto& pad = i->initial.pads[(size_t) n];
        pad.note = notes[n];
        pad.pan = pans[n];
        pad.choke = n == 5 || n == 6 ? 1 : 0;                   // closed hat stops open hat
        pad.on = n < kitSize;
    }

    const auto off = [] (float ms) { return ms >= Pad::maxDecayMs ? -1.0f : ms; };
    juce::StringArray filter, lfo, aliasing;
    for (int n = 0; n < numPads; ++n)
    {
        const size_t first = i->params.size();
        const auto pre = Instrument::padPrefix (n), title = "P" + juce::String (n + 1) + " ";
        const auto number = [&] (const char* id, const char* name, const char* label, float lo, float hi, float mid, const char* unit, float Pad::* f, const char* tip = "") -> auto&
        { return i->number (pre + id, title + name, label, lo, hi, mid, unit, [n, f] (P& p) -> auto& { return p.pads[(size_t) n].*f; }, tip); };
        const auto integer = [&] (const char* id, const char* name, const char* label, int lo, int hi, int Pad::* f, const char* tip = "") -> auto&
        { return i->integer (pre + id, title + name, label, lo, hi, [n, f] (P& p) -> auto& { return p.pads[(size_t) n].*f; }, tip); };
        const auto choice = [&] (const char* id, const char* name, const char* label, const juce::StringArray& items, int Pad::* f, const char* tip = "")
        { i->choice (pre + id, title + name, label, items, [n, f] (P& p) -> auto& { return p.pads[(size_t) n].*f; }, tip); };
        const auto shape = [n] (P& p) -> auto& { return p.pads[(size_t) n].shape; };

        choice ("engine", "Engine", "Engine", { "Analog", "FM", "Digital" }, &Pad::engine, "Analog: resonator and noise. FM: YM2413 rhythm voice. Digital: YM2163 rhythm voice");
        number ("tune", "Tune", "Tune", 20, 4000, 200, " Hz", &Pad::tune, "Pitch of the sound. FM Multiple is applied on top. No effect on digital noise");
        i->number (pre + "sweep", title + "Sweep", "Sweep", -48, 48, 0, " st", [shape] (P& p) -> auto& { return shape (p).pitchEnv; }, "Starts this far from Tune and slides into it");
        i->number (pre + "sweepTime", title + "Sweep Time", "Swp Time", 2, 2000, 80, " ms", [shape] (P& p) -> auto& { return shape (p).pitchEnvMs; });

        number ("tone", "Tone Level", "Tone", 0, 1.5f, 0.75f, "", &Pad::toneLevel, "The ringing part: kicks, toms, snare body");
        number ("toneDecay", "Tone Decay", "Tone Dec", 3, 3000, 150, " ms", &Pad::toneMs);
        number ("click", "Click", "Click", 0, 1, 0.5f, "", &Pad::click, "The trigger pulse leaking through");
        number ("noise", "Noise Level", "Noise", 0, 1.5f, 0.75f, "", &Pad::noiseLevel, "The hiss: hats, claps, snare rattle");
        number ("noiseDecay", "Noise Decay", "Noise Dec", 3, 3000, 120, " ms", &Pad::noiseMs);
        number ("noiseTone", "Noise Tone", "Noise Tone", 100, 14000, 2500, " Hz", &Pad::noiseTone, "Removes noise below this");
        number ("noiseClock", "Noise Clock", "Noise Clk", 500, 40000, 9000, " Hz", &Pad::noiseClock, "Clock of the shift-register noise. Low values turn it gritty and tonal");
        integer ("bursts", "Bursts", "Bursts", 1, 6, &Pad::bursts, "Repeats the start of the noise, 11 ms apart. 3 or 4 makes a clap");

        choice ("fmType", "FM Type", "Type", { "2-operator", "Snare", "Tom", "Cymbal", "Hat" }, &Pad::fmType, "The chip's rhythm voices. Snare, Cymbal and Hat mix in its noise. Only 2-operator uses the modulator");
        juce::StringArray operators[2];
        for (int m = 0; m < 2; ++m)
        {
            const auto op = m ? &Pad::mod : &Pad::op;
            const juce::String id = m ? "mod" : "op", name = m ? "Mod " : "FM ";
            const auto add = [&] (const char* suffix, const char* label, int lo, int hi, int Op::* f, const char* tip)
            {
                i->integer (pre + id + suffix, title + name + label, label, lo, hi, [n, op, f] (P& p) -> auto& { return (p.pads[(size_t) n].*op).*f; }, tip);
                operators[m].add (id + suffix);
            };
            const auto envelope = [&] (const char* label, int lo, int Op::* f, const char* tip)
            {
                i->upward (pre + id + label, title + name + label, label, lo, 15, [n, op, f] (P& p) -> auto& { return (p.pads[(size_t) n].*op).*f; }, tip);
                operators[m].add (id + label);
            };
            if (m)
            {
                i->upward (pre + id + "Level", title + name + "Level", "Level", 0, 63, [n, op] (P& p) -> auto& { return (p.pads[(size_t) n].*op).level; }, "Brightness. Higher = stronger modulation");
                operators[m].add (id + "Level");
            }
            add ("Mult", "Multiple", 0, 15, &Op::mult, "Frequency ratio. 0 = half");
            envelope ("Attack", 0, &Op::attack, "Higher = slower. 15 = silent");
            envelope ("Decay", 0, &Op::decay, "Higher = longer");
            envelope ("Sustain", 0, &Op::sustainLevel, "Level where Decay hands over to Release. Higher = louder");
            envelope ("Release", 1, &Op::release, "The tail. Higher = longer");
            i->toggle (pre + id + "Half", title + name + "Half Sine", "Half Sine", [n, op] (P& p) -> auto& { return (p.pads[(size_t) n].*op).halfSine; });
            operators[m].add (id + "Half");
        }
        integer ("feedback", "FM Feedback", "Feedback", 0, 7, &Pad::feedback, "The modulator modulating itself: adds bite, then noise");
        operators[0].insert (0, "fmType");
        operators[1].insert (0, "feedback");

        choice ("chipType", "Digital Type", "Type", { "Square", "Snare", "Noise" }, &Pad::chipType, "The YM2163's rhythm voices");
        number ("chipDecay", "Digital Decay", "Decay", 5, 3000, 200, " ms", &Pad::chipMs);
        integer ("dacBits", "Digital DAC Bits", "DAC Bits", 2, 7, &Pad::dacBits, "The real chip has 7");

        number ("ampAttack", "Amp Attack", "Attack", 0, 1000, 60, " ms", &Pad::attackMs, "Fades the sound in").off = ParamDef::atMin;
        number ("ampHold", "Amp Hold", "Hold", 0, 1000, 100, " ms", &Pad::holdMs, "Time at full level before Decay starts");
        number ("ampDecay", "Amp Decay", "Decay", 5, Pad::maxDecayMs, 300, " ms", &Pad::decayMs, "Fades any engine out, on top of its own decay. Short values make gated sounds").off = ParamDef::atMax;
        number ("velocity", "Velocity", "Velocity", 0, 1, 0.5f, "", &Pad::velocity, "How much softer hits are quieter");
        i->number (pre + "level", title + "Level", "Level", -48, 12, -12, " dB", [shape] (P& p) -> auto& { return shape (p).level; });

        filter = i->addFilter (pre, title, shape, true);
        lfo = i->addLfo (pre, title, shape, true);
        aliasing = i->addAliasing (pre, title, shape, "chip (FM and Digital only)");

        if (n == 0) i->soundSize = (int) i->params.size();
        number ("pan", "Pan", "Pan", -1, 1, 0, "", &Pad::pan);
        integer ("note", "Note", "Note", 0, 127, &Pad::note, "The MIDI note that plays this pad. Give two pads the same note to layer them");
        integer ("choke", "Choke Group", "Choke", 0, 4, &Pad::choke, "Pads in the same group cut each other off").off = ParamDef::atMin;
        i->toggle (pre + Instrument::inKit, title + "In Kit", "In Kit", [n] (P& p) -> auto& { return p.pads[(size_t) n].on; });
        i->params.back().since = 3;
        if (n >= kitSize) for (size_t k = first; k < i->params.size(); ++k) i->params[k].since = 3;
        if (n == 0) i->padStride = (int) i->params.size();

        const auto own = [&pre] (juce::StringArray ids) { for (auto& id : ids) id = pre + id; return ids; };
        const juce::Colour padColour { 0xffd9d2c0 };
        i->columns.push_back ({ "PAD " + juce::String (n + 1), { pre + "engine", pre + "tune", "decay", pre + "level" }, {
            { { "PITCH SWEEP", drumColour, own ({ "sweep", "sweepTime" }) }, { "AMP", pitchColour, own ({ "ampAttack", "ampHold", "ampDecay", "velocity" }), -1, [pre, off] (const ValueOf& v)
            { const float decay = v (pre + "ampDecay"); return EnvelopeView { psr::holdCurve (v (pre + "ampAttack"), v (pre + "ampHold"), decay >= Pad::maxDecayMs ? -1.0f : decay, off (v (pre + "ampRelease"))) }; } },
              { "PAD", padColour, own ({ "pan", "note", "choke" }), -1, {}, [pre] (const juce::String& id, const ValueOf& v) { return id == pre + "pan" || (v ("keyMode") < 0.5f && v (pre + "group") < 0.5f); } } },
            { { "ANALOG", drumColour, own ({ "tone", "toneDecay", "click", "noise", "noiseDecay", "noiseTone", "noiseClock", "bursts" }), Pad::analog },
              { "FM", fmColour, own (operators[0]), Pad::fm, i->drumGraph (pre + "op", pre + "chipClock") }, { "FM MODULATOR", fmColour, own (operators[1]), Pad::fm, i->drumGraph (pre + "mod", pre + "chipClock") },
              { "DIGITAL", dsgColour, own ({ "chipType", "chipDecay", "dacBits" }), Pad::digital } },
            { i->filterPanel ("FILTER", own (filter), pre), i->drumLfoPanel ("LFO 1", own (lfo), pre, n) },
            { { "ALIASING", aliasColour, own (aliasing), -1, {}, [pre] (const juce::String& id, const ValueOf& v)       // no chip, so none of its controls
                { return v (pre + "engine") > 0.5f || (id != pre + "chipClock" && id != pre + "resample" && id != pre + "leak"); } } } } });
        i->columns.back().advanced[1][2].when = [pre] (const ValueOf& v) { return v (pre + "fmType") < 0.5f; };
    }
    i->pads = numPads;
    i->number ("kitLevel", "Kit Level", "Level", -48, 12, -12, " dB", [] (P& p) -> auto& { return p.level; });
    {
        // On the mix of every pad, after each one's own tuning and effects.
        const size_t first = i->params.size();
        const juce::String pre = "all_", title = "All Pads ";
        const auto shape = [] (P& p) -> auto& { return p.all; };
        const auto own = [&pre] (juce::StringArray ids) { for (auto& id : ids) id = pre + id; return ids; };
        const auto allFilter = own (i->addFilter (pre, title, shape, true)), allLfo = own (i->addLfo (pre, title, shape, false));
        auto crusher = own (i->addCrusher (pre, title, shape));
        for (auto* id : { "overflow", "drive" }) crusher.removeString (pre + id);        // these two are on the column itself
        for (size_t k = first; k < i->params.size(); ++k) i->params[k].since = 4;
        i->columns.push_back ({ "ALL PADS", { pre + "overflow", pre + "drive", "", "kitLevel" },
                                { { { "ALL PADS: CRUSHER", aliasColour, crusher } }, { i->filterPanel ("ALL PADS: FILTER", allFilter, pre), i->drumLfoPanel ("ALL PADS: LFO 1", allLfo, pre, numPads) } } });
    }
    // An envelope on the aliasing's Mix and up to three more LFOs, for each pad and for all of them.
    i->lfoCount = 3;
    i->soundBlocks.push_back ({ "Modulation", (int) i->params.size() });
    for (int n = 0; n <= numPads; ++n)
    {
        const bool whole = n < numPads;
        const size_t first = i->params.size();
        const auto pre = i->prefix (n), title = whole ? "P" + juce::String (n + 1) + " " : juce::String ("All Pads ");
        auto& rows = i->columns[(size_t) n].advanced;
        rows[whole ? 3 : 0].push_back (i->addMixEnvelope (pre, title, whole ? "ALIASING MIX ENVELOPE" : "ALL PADS: CRUSHER MIX ENVELOPE", n, [n, whole] (P& p) -> auto& { return whole ? p.pads[(size_t) n].shape : p.all; }));
        for (int m = 0; m < i->lfoCount; ++m)
        {
            const auto field = [n, m, whole] (P& p) -> auto& { return (whole ? p.pads[(size_t) n].shape : p.all).aliasLfos[(size_t) m]; };
            const auto id = pre + Instrument::lfoId (m), name = title + i->lfoTitle (m);
            i->lfoBasics (id, name, field, whole);
            i->lfoTimes (id, name, field);
            i->kitLfoModule (id, name, field, whole);
            i->lfoLinks (id, name, field);
            rows.push_back ({ i->lfoPanel (m, n) });
        }
        i->since (first, 11);
        if (n == 0) i->soundBlocks.back().size = (int) (i->params.size() - first);
    }
    // What the key does: a release for each pad, and the whole kit as one instrument.
    i->soundBlocks.push_back ({ "Envelope", (int) i->params.size() });
    for (int n = 0; n <= numPads; ++n)
    {
        const bool whole = n < numPads;
        const size_t first = i->params.size();
        const auto pre = i->prefix (n), title = whole ? "P" + juce::String (n + 1) + " " : juce::String ("All Pads ");
        i->addLfoAttack (pre, title, [n, whole] (P& p) -> auto& { return whole ? p.pads[(size_t) n].shape : p.all; });
        if (! whole) break;
        i->number (pre + "ampRelease", title + "Amp Release", "Release", 5, Pad::maxDecayMs, 300, " ms", [n] (P& p) -> auto& { return p.pads[(size_t) n].releaseMs; },
                   "Fades the sound out once the key is let go. Off: it rings to its end, however short the note").off = ParamDef::atMax;
        auto& ids = i->columns[(size_t) n].advanced[0][1].ids;
        ids.insert (ids.indexOf (pre + "ampDecay") + 1, pre + "ampRelease");
        i->since (first, 12);
        if (n == 0) i->soundBlocks.back().size = (int) (i->params.size() - first);
    }
    i->keyFirst = (int) i->params.size();
    i->choice ("keyMode", "Play Mode", "Mode", { "Kit", "Keyboard" }, [] (P& p) -> auto& { return p.keyboard; });
    i->integer ("keyRoot", "Root Note", "Root", 0, 127, [] (P& p) -> auto& { return p.root; }, "The key that plays every pad as it is tuned. 60 is middle C");
    i->number ("keyNoise", "Noise Follow", "Noise", 0, 1, 0.5f, "", [] (P& p) -> auto& { return p.noiseFollow; }, "How far the noise moves with the key, on Analog and Digital pads. 0 %: the same hiss on every key. 100 %: an octave for an octave. FM noise always moves with its tone").percent = true;
    i->number ("keyFilter", "Filter Follow", "Filter", 0, 1, 0.5f, "", [] (P& p) -> auto& { return p.filterFollow; }, "How far every Cutoff moves with the key, All Pads' included. 0 %: not at all. 100 %: an octave for an octave").percent = true;
    i->since ((size_t) i->keyFirst, 12);
    i->soundBlocks.push_back ({ "LFO", (int) i->params.size() });
    for (int n = 0; n <= numPads; ++n)
    {
        const bool whole = n < numPads;
        const size_t first = i->params.size();
        for (int m = 0; m < i->lfoCount; ++m)
        {
            const auto field = [n, m, whole] (P& p) -> auto& { return (whole ? p.pads[(size_t) n].shape : p.all).aliasLfos[(size_t) m]; };
            const auto id = i->prefix (n) + Instrument::lfoId (m), title = (whole ? "P" + juce::String (n + 1) + " " : juce::String ("All Pads ")) + i->lfoTitle (m);
            i->addAliasOneWay (id, title, field);
            if (! whole) continue;
            i->choice (id + "PadTarget", title + "Pad Target", "Target", { "Level", "Pan", "Sweep", "Sweep Time", "Amp Attack", "Amp Hold", "Amp Decay", "Amp Release" }, [field] (P& p) -> auto& { return field (p).placeTarget; }, "What the LFO moves on this pad. Attack and Hold show on the next hit");
            i->showAfter (id + "DigitalTarget", id + "PadTarget");
        }
        i->since (first, 13);
        if (n == 0) i->soundBlocks.back().size = (int) (i->params.size() - first);
    }

    // Groups: pads played, tuned and processed as one.
    i->groups = DrumDesigner::numGroups;
    i->sections.push_back ({ "Groups", (int) i->params.size() });
    {
        const size_t first = i->params.size();
        for (int n = 0; n < numPads; ++n)
            i->choice (Instrument::padPrefix (n) + "group", "P" + juce::String (n + 1) + " Group", "Group", { "None", "A", "B", "C", "D" }, [n] (P& p) -> auto& { return p.pads[(size_t) n].group; });
        i->toggle ("kitRepeat", "Repeat Kit", "Repeat", [] (P& p) -> auto& { return p.repeat; }, "In Kit mode, keys above and below the kit's notes play it again, whole octaves away, so it can be played from any octave");
        i->columns[numPads].advanced[0].push_back ({ "KIT", drumColour, { "kitRepeat" }, -1, {}, [] (const juce::String&, const ValueOf& v) { return v ("keyMode") < 0.5f; } });
        i->choice ("keyGroup", "Keyboard Plays", "Plays", { "Whole Kit", "Group A", "Group B", "Group C", "Group D", "Split Groups" }, [] (P& p) -> auto& { return p.keyGroup; });
        i->since (first, 14);
    }
    for (int g = 0; g < DrumDesigner::numGroups; ++g)
    {
        using G = DrumDesigner::Group;
        const size_t first = i->params.size();
        const int place = numPads + 1 + g;
        const auto pre = Instrument::groupPrefix (g), letter = juce::String::charToString ((juce::juce_wchar) ('A' + g)), title = "Group " + letter + " ";
        i->sections.push_back ({ title.trimEnd(), (int) first });
        const auto of = [g] (auto G::* f) { return [g, f] (P& p) -> auto& { return p.groups[(size_t) g].*f; }; };
        const auto shape = of (&G::shape);
        const auto own = [&pre] (juce::StringArray ids) { for (auto& id : ids) id = pre + id; return ids; };
        i->number (pre + "tune", title + "Tune", "Tune", -24, 24, 0, " st", of (&G::tune), "Moves every pad in the group, on top of its own Tune");
        i->number (pre + "level", title + "Level", "Level", -48, 12, -12, " dB", of (&G::level));
        i->number (pre + "pan", title + "Pan", "Pan", -1, 1, 0, "", of (&G::pan), "On top of each pad's own Pan");
        i->integer (pre + "note", title + "Note", "Note", 0, 127, of (&G::note), "The MIDI note that plays the whole group as it is tuned. Across Keys and Keyboard Mode go up and down from here");
        i->integer (pre + "choke", title + "Choke Group", "Choke", 0, 4, of (&G::choke), "Groups and pads with the same number cut each other off").off = ParamDef::atMin;
        i->toggle (pre + "across", title + "Across Keys", "Across Keys", of (&G::across), "Also play the group on every key from Low to High, at the pitch of the key. The other pads keep their own notes");
        i->integer (pre + "low", title + "Low Key", "Low", 0, 127, of (&G::low), "The lowest key that plays the group");
        i->integer (pre + "high", title + "High Key", "High", 0, 127, of (&G::high), "The highest key that plays the group");
        i->number (pre + "keyNoise", title + "Noise Follow", "Noise", 0, 1, 0.5f, "", of (&G::noiseFollow), "How far the noise moves with the key and with the group's Tune, on Analog and Digital pads. 0 %: not at all. 100 %: an octave for an octave").percent = true;
        i->number (pre + "keyFilter", title + "Filter Follow", "Filter", 0, 1, 0.5f, "", of (&G::filterFollow), "How far the Cutoffs of the pads and of the group move with the key and with the group's Tune").percent = true;
        const auto groupFilter = own (i->addFilter (pre, title, shape, true)), groupLfo = own (i->addLfo (pre, title, shape, false));
        auto crusher = own (i->addCrusher (pre, title, shape));
        for (auto* id : { "overflow", "drive" }) crusher.removeString (pre + id);        // on the column
        const auto heading = [&] (const char* x) { return "GROUP " + letter + ": " + x; };
        i->columns.push_back ({ "GROUP " + letter, { pre + "overflow", pre + "tune", pre + "drive", pre + "level" }, {
            { { heading ("PLAY"), pitchColour, own ({ "pan", "note", "choke", "across", "low", "high", "keyNoise", "keyFilter" }), -1, {}, [pre] (const juce::String& id, const ValueOf& v) { return (id != pre + "low" && id != pre + "high") || v (pre + "across") > 0.5f; } } },
            { { heading ("CRUSHER"), aliasColour, crusher } },
            { i->filterPanel (heading ("FILTER"), groupFilter, pre), i->drumLfoPanel (heading ("LFO 1"), groupLfo, pre, place) } } });
        const auto mixEnvelope = i->addMixEnvelope (pre, title, heading ("CRUSHER MIX ENVELOPE"), place, shape);
        i->columns.back().advanced[1].push_back (mixEnvelope);
        for (int m = 0; m < i->lfoCount; ++m)
        {
            const auto field = [g, m] (P& p) -> auto& { return p.groups[(size_t) g].shape.aliasLfos[(size_t) m]; };
            const auto id = pre + Instrument::lfoId (m), name = title + i->lfoTitle (m);
            i->lfoBasics (id, name, field, false);
            i->lfoTimes (id, name, field);
            i->kitLfoModule (id, name, field, false);
            i->lfoLinks (id, name, field);
            i->columns.back().advanced.push_back ({ i->lfoPanel (m, place) });
            i->addAliasOneWay (id, name, field);
        }
        i->addLfoAttack (pre, title, shape);
        i->since (first, 14);
        i->groupKeyPanels.push_back ({ "KEYBOARD", pitchColour, { pre + "note", pre + "keyNoise", pre + "keyFilter" } });
    }
    i->soundBlocks.push_back ({ "LFO 1 Amount", (int) i->params.size(), 1 });
    for (int n = 0; n <= numPads; ++n)
        i->addLfoAmount (i->prefix (n), n < numPads ? "P" + juce::String (n + 1) + " " : juce::String ("All Pads "), [n] (P& p) -> auto& { return n < numPads ? p.pads[(size_t) n].shape : p.all; });
    i->sections.push_back ({ "Group LFO 1 Amount", (int) i->params.size() });
    for (int g = 0; g < DrumDesigner::numGroups; ++g)
        i->addLfoAmount (Instrument::groupPrefix (g), "Group " + juce::String::charToString ((juce::juce_wchar) ('A' + g)) + " ", [g] (P& p) -> auto& { return p.groups[(size_t) g].shape; });
    i->keyPanel = PanelSpec { "KEYBOARD", pitchColour, { "keyRoot", "keyNoise", "keyFilter" } };

    // ---- Factory sounds
    const auto sound = [&] (const char* category, const char* name, auto edit)
    {
        P x = i->initial;
        edit (x.pads[0]);
        auto v = i->valuesOf (x);
        std::vector<float> own;
        for (int k = 0; k < i->soundLength(); ++k) own.push_back (v[i->soundParam (0, k)]);
        i->sounds.push_back ({ category, name, std::move (own) });
    };
    const auto tone = [] (Pad& p, float hz, float decay, float sweep = 0, float sweepMs = 40, float click = 0.05f)
    { p.tune = hz; p.toneMs = decay; p.shape.pitchEnv = sweep; p.shape.pitchEnvMs = sweepMs; p.click = click; };
    const auto noise = [] (Pad& p, float level, float decay, float cut, float clock = 25000)
    { p.noiseLevel = level; p.noiseMs = decay; p.noiseTone = cut; p.noiseClock = clock; };
    const auto onlyNoise = [noise] (Pad& p, float level, float decay, float cut, float clock = 25000)
    { p.toneLevel = 0; p.click = 0; noise (p, level, decay, cut, clock); };
    const auto fm = [] (Pad& p, int type, float hz, Op op) { p.engine = Pad::fm; p.fmType = type; p.tune = hz; p.op = op; };
    const auto chip = [] (Pad& p, int type, float hz, float ms) { p.engine = Pad::digital; p.chipType = type; p.tune = hz; p.chipMs = ms; };

    sound ("Start here", "Init", [] (Pad&) {});
    sound ("Kick", "Toy Kick",      [=] (Pad& p) { tone (p, 48, 120, 23, 40, 0.3f); });
    sound ("Kick", "Fat Kick",      [=] (Pad& p) { tone (p, 42, 420, 30, 60, 0.25f); });
    sound ("Kick", "Click Kick",    [=] (Pad& p) { tone (p, 58, 70, 40, 14, 0.9f); });
    sound ("Kick", "Driven Kick",   [=] (Pad& p) { tone (p, 46, 260, 28, 50, 0.4f); p.shape.overflow = S::clip; p.shape.driveDb = 12; p.shape.level = -9; });
    sound ("Kick", "FM Kick",       [=] (Pad& p) { fm (p, Pad::twoOp, 98.5f, { 1, 15, 8, 6, 13, 0, false }); p.shape.level = -3; });
    sound ("Kick", "FM Boom",       [=] (Pad& p) { fm (p, Pad::twoOp, 52, { 1, 15, 5, 8, 7, 0, false }); p.mod.level = 34; p.feedback = 3; p.shape.pitchEnv = 24; p.shape.pitchEnvMs = 50; p.shape.level = -2; });
    sound ("Kick", "Chip Kick",     [=] (Pad& p) { chip (p, Pad::square, 60, 200); p.shape.pitchEnv = 24; p.shape.pitchEnvMs = 60; });
    sound ("Kick", "Folded Kick",   [=] (Pad& p) { tone (p, 44, 300, 26, 70, 0.2f); p.shape.overflow = S::fold; p.shape.driveDb = 11; p.shape.filterType = S::lowPass24; p.shape.cutoff = 2200; p.shape.level = -9; });

    sound ("Snare", "Toy Snare",    [=] (Pad& p) { tone (p, 185, 45, 7, 12); noise (p, 0.7f, 70, 2500); p.toneLevel = 0.8f; p.shape.level = -8; });
    sound ("Snare", "Long Snare",   [=] (Pad& p) { tone (p, 170, 80, 7, 14); noise (p, 0.8f, 190, 1600); p.toneLevel = 0.7f; p.shape.level = -9; });
    sound ("Snare", "Gritty Snare", [=] (Pad& p) { tone (p, 200, 50, 7, 12); noise (p, 0.8f, 110, 900, 5200); p.toneLevel = 0.6f; p.shape.level = -9; });
    sound ("Snare", "FM Snare",     [=] (Pad& p) { fm (p, Pad::fmSnare, 127.4f, { 1, 13, 8, 4, 8, 0, false }); p.shape.level = -4; });
    sound ("Snare", "Chip Snare",   [=] (Pad& p) { chip (p, Pad::chipSnare, 300, 130); });
    sound ("Snare", "Crushed Snare",[=] (Pad& p) { tone (p, 190, 70, 9, 16); noise (p, 0.9f, 140, 700); p.shape.crushRate = 6500; p.shape.crushBits = 6; p.shape.level = -10; });
    sound ("Snare", "Gated Snare",  [=] (Pad& p) { tone (p, 165, 150, 7, 14); noise (p, 0.9f, 600, 900); p.holdMs = 130; p.decayMs = 25; p.shape.level = -10; });

    sound ("Clap and rim", "Toy Clap",  [=] (Pad& p) { onlyNoise (p, 1, 98, 2500); });
    sound ("Clap and rim", "Hand Clap", [=] (Pad& p) { onlyNoise (p, 1.4f, 110, 500); p.bursts = 4; p.shape.filterType = S::bandPass; p.shape.cutoff = 1300; p.shape.resonance = 0.45f; p.shape.level = -4; });
    sound ("Clap and rim", "Rim",       [=] (Pad& p) { tone (p, 462, 20, 0, 40, 0.4f); });
    sound ("Clap and rim", "Stick",     [=] (Pad& p) { tone (p, 1700, 8, 12, 5, 0.6f); });

    sound ("Tom", "Toy Tom Low",   [=] (Pad& p) { tone (p, 94, 110, 4.5f, 50); });
    sound ("Tom", "Toy Tom Mid",   [=] (Pad& p) { tone (p, 130, 110, 4.5f, 50); });
    sound ("Tom", "Toy Tom High",  [=] (Pad& p) { tone (p, 182, 110, 4.5f, 50); });
    sound ("Tom", "Space Tom",     [=] (Pad& p) { tone (p, 110, 380, 24, 350); });
    sound ("Tom", "FM Tom Low",    [=] (Pad& p) { fm (p, Pad::fmTom, 30, { 5, 15, 8, 5, 9, 0, false }); p.shape.level = -2; });
    sound ("Tom", "FM Tom Mid",    [=] (Pad& p) { fm (p, Pad::fmTom, 42.5f, { 5, 15, 8, 5, 9, 0, false }); p.shape.level = -2; });
    sound ("Tom", "FM Tom High",   [=] (Pad& p) { fm (p, Pad::fmTom, 60, { 5, 15, 8, 5, 9, 0, false }); p.shape.level = -2; });
    sound ("Tom", "Chip Tom Low",  [=] (Pad& p) { chip (p, Pad::square, 130, 180); });
    sound ("Tom", "Chip Tom Mid",  [=] (Pad& p) { chip (p, Pad::square, 185, 180); });
    sound ("Tom", "Chip Tom High", [=] (Pad& p) { chip (p, Pad::square, 260, 180); });

    sound ("Hat and cymbal", "Toy Closed Hat",  [=] (Pad& p) { onlyNoise (p, 0.7f, 25, 6000); });
    sound ("Hat and cymbal", "Toy Open Hat",    [=] (Pad& p) { onlyNoise (p, 0.7f, 160, 6000); });
    sound ("Hat and cymbal", "Toy Cymbal",      [=] (Pad& p) { onlyNoise (p, 0.7f, 480, 6000); });
    sound ("Hat and cymbal", "Grit Hat",        [=] (Pad& p) { onlyNoise (p, 0.8f, 45, 3000, 3600); });
    sound ("Hat and cymbal", "FM Closed Hat",   [=] (Pad& p) { fm (p, Pad::fmHat, 127.4f, { 1, 12, 8, 10, 7, 0, false }); p.decayMs = 160; });
    sound ("Hat and cymbal", "FM Open Hat",     [=] (Pad& p) { fm (p, Pad::fmHat, 127.4f, { 1, 12, 6, 6, 6, 0, false }); p.decayMs = 900; });
    sound ("Hat and cymbal", "FM Cymbal",       [=] (Pad& p) { fm (p, Pad::fmCymbal, 42.5f, { 1, 10, 10, 5, 5, 0, false }); });
    sound ("Hat and cymbal", "Slow-Clock Cymbal", [=] (Pad& p) { fm (p, Pad::fmCymbal, 60, { 2, 15, 10, 4, 8, 0, false }); p.shape.chipClock = 22; p.shape.resampleMode = 2; });
    sound ("Hat and cymbal", "Chip Closed Hat", [=] (Pad& p) { chip (p, Pad::chipNoise, 300, 45); p.shape.level = -9; });
    sound ("Hat and cymbal", "Chip Open Hat",   [=] (Pad& p) { chip (p, Pad::chipNoise, 300, 300); p.shape.level = -9; });
    sound ("Hat and cymbal", "Reverse Cymbal",  [=] (Pad& p) { onlyNoise (p, 1, 2500, 5000); p.attackMs = 600; p.decayMs = 40; });

    sound ("Percussion and effects", "Chip Conga",  [=] (Pad& p) { chip (p, Pad::square, 260, 120); p.shape.pitchEnv = 5; p.shape.pitchEnvMs = 40; p.shape.filterType = S::lowPass12; p.shape.cutoff = 1800; });
    sound ("Percussion and effects", "FM Cowbell",  [=] (Pad& p) { fm (p, Pad::twoOp, 545, { 1, 15, 8, 5, 8, 0, false }); p.mod = { 3, 15, 5, 3, 7, 26, false }; p.feedback = 3; });
    sound ("Percussion and effects", "FM Block",    [=] (Pad& p) { fm (p, Pad::twoOp, 820, { 1, 15, 11, 8, 11, 0, false }); p.mod = { 2, 15, 12, 8, 12, 24, false }; p.feedback = 0; });
    sound ("Percussion and effects", "Laser",       [=] (Pad& p) { chip (p, Pad::square, 110, 350); p.shape.pitchEnv = 48; p.shape.pitchEnvMs = 300; });
    sound ("Percussion and effects", "Alias Zap",   [=] (Pad& p) { chip (p, Pad::square, 300, 450); p.shape.pitchEnv = 40; p.shape.pitchEnvMs = 400; p.shape.crushRate = 5000; p.shape.crushMix = 0.8f; });
    sound ("Percussion and effects", "Wobble",      [=] (Pad& p) { tone (p, 220, 500); p.shape.lfoRate = 14; p.shape.lfoPitch = 5; });

    // ---- Factory kits: pads 1-12 are kick, kick 2, snare, rim, clap, closed hat, open hat, three toms, cymbal, percussion
    const auto kit = [&] (const char* name, const juce::StringArray& names)
    {
        Patch out { name, i->valuesOf (i->initial), names };
        for (int n = 0; n < names.size(); ++n)
        {
            const auto found = std::find_if (i->sounds.begin(), i->sounds.end(), [&] (auto& x) { return x.name == names[n]; });
            jassert (found != i->sounds.end());
            for (int k = 0; k < i->soundLength(); ++k) out.values[i->soundParam (n, k)] = found->values[(size_t) k];
        }
        i->factory.push_back (std::move (out));
    };
    kit ("Toy Kit",    { "Toy Kick", "Fat Kick", "Toy Snare", "Rim", "Toy Clap", "Toy Closed Hat", "Toy Open Hat", "Toy Tom Low", "Toy Tom Mid", "Toy Tom High", "Toy Cymbal", "Stick" });
    kit ("FM Kit",     { "FM Kick", "FM Boom", "FM Snare", "FM Block", "Hand Clap", "FM Closed Hat", "FM Open Hat", "FM Tom Low", "FM Tom Mid", "FM Tom High", "FM Cymbal", "FM Cowbell" });
    kit ("Chip Kit",   { "Chip Kick", "Folded Kick", "Chip Snare", "Stick", "Hand Clap", "Chip Closed Hat", "Chip Open Hat", "Chip Tom Low", "Chip Tom Mid", "Chip Tom High", "Slow-Clock Cymbal", "Chip Conga" });
    kit ("Hybrid Kit", { "Fat Kick", "FM Kick", "Long Snare", "Rim", "Hand Clap", "FM Closed Hat", "Toy Open Hat", "FM Tom Low", "Space Tom", "FM Tom High", "FM Cymbal", "FM Cowbell" });
    kit ("Alias: Broken Arcade", { "Folded Kick", "Driven Kick", "Crushed Snare", "FM Block", "Gritty Snare", "Grit Hat", "Chip Open Hat", "Laser", "Wobble", "Alias Zap", "Slow-Clock Cymbal", "Chip Conga" });
    kit ("Blank Kit",  { "Init", "Init", "Init", "Init", "Init", "Init", "Init", "Init", "Init", "Init", "Init", "Init" });
    kit ("Alias: Driven Together", { "Fat Kick", "FM Boom", "Long Snare", "Rim", "Hand Clap", "Toy Closed Hat", "Toy Open Hat", "FM Tom Low", "FM Tom Mid", "FM Tom High", "FM Cymbal", "Chip Conga" });
    for (auto& [id, v] : std::initializer_list<std::pair<const char*, float>> { { "all_overflow", (float) S::clip }, { "all_drive", 12.0f }, { "all_crushRate", 14000.0f }, { "all_crushBits", 8.0f }, { "kitLevel", -8.0f } })
        i->factory.back().values[(size_t) i->indexOf (id)] = v;

    // ---- And a few to play across the keyboard: layers, tuned to sound right on the root note
    const auto keys = [&] (const char* name, const juce::StringArray& names, std::initializer_list<std::pair<const char*, float>> changes)
    {
        kit (name, names);
        auto& values = i->factory.back().values;
        values[(size_t) i->indexOf ("keyMode")] = 1;
        for (int n = names.size(); n < kitSize; ++n) values[(size_t) i->indexOf (Instrument::padPrefix (n) + Instrument::inKit)] = 0;
        for (auto& [id, v] : changes) values[(size_t) i->indexOf (id)] = v;
    };
    // And one with groups: a layered clap on one key, and a bass across the upper ones
    {
        kit ("Groups: Clap and Bass", { "Toy Kick", "Fat Kick", "Toy Snare", "Hand Clap", "Toy Clap", "Toy Closed Hat", "Toy Open Hat", "FM Boom", "Chip Conga", "Stick" });
        auto& made = i->factory.back();
        const std::pair<const char*, float> changes[] = { { "p4_group", 1 }, { "p5_group", 1 }, { "p10_group", 1 }, { "p4_level", -6 }, { "p5_level", -12 }, { "p10_level", -16 }, { "p4_pan", 0 }, { "p5_pan", 0 }, { "p10_pan", 0 },
            { "g1_note", 39 }, { "g1_overflow", S::clip }, { "g1_drive", 8 }, { "g1_level", -4 },
            { "p8_group", 2 }, { "p9_group", 2 }, { "p8_tune", 65.41f }, { "p9_tune", 130.81f }, { "p8_sweep", 7 }, { "p9_level", -14 }, { "p8_pan", 0 }, { "p9_pan", 0 }, { "p8_ampRelease", 120 }, { "p9_ampRelease", 120 },
            { "g2_note", 60 }, { "g2_across", 1 }, { "g2_low", 52 }, { "g2_filterType", S::lowPass24 }, { "g2_cutoff", 900 }, { "g2_filterEnv", 2 }, { "g2_filterDecay", 200 }, { "p11_on", 0 }, { "p12_on", 0 } };
        for (auto& [id, v] : changes) made.values[(size_t) i->indexOf (id)] = v;
        made.groups = { "Big Clap", "Bass" };
    }
    keys ("Keys: Layered Clap", { "Hand Clap", "Toy Clap", "Stick" }, { { "p1_level", -6 }, { "p2_level", -12 }, { "p2_filterType", S::highPass }, { "p2_cutoff", 3000 }, { "p3_level", -16 }, { "p3_pan", 0 } });
    keys ("Keys: Chip Mallet", { "FM Cowbell", "Chip Conga", "Stick" }, { { "p1_tune", 261.63f }, { "p2_tune", 261.63f }, { "p2_level", -10 }, { "p2_chipDecay", 260 }, { "p3_level", -18 }, { "p3_pan", 0 } });
    keys ("Keys: Tom Bass", { "FM Boom", "Fat Kick" }, { { "p1_tune", 65.41f }, { "p2_tune", 65.41f }, { "p1_sweep", 7 }, { "p2_sweep", 7 }, { "p2_level", -8 }, { "p1_ampRelease", 120 }, { "p2_ampRelease", 120 } });
    return i;
}
} // namespace

std::unique_ptr<Instrument> createInstrument (InstrumentId id)
{
    switch (id)
    {
        case InstrumentId::ym2413:        return makeYm2413();
        case InstrumentId::ym3806:        return makeYm3806();
        case InstrumentId::rhythmic6:     return makeRhythmic6();
        case InstrumentId::fmDrums:       return makeFmDrums();
        case InstrumentId::rhythmicDrums: return makeRhythmicDrums();
        case InstrumentId::drumDesigner:  return makeDrumDesigner();
        case InstrumentId::count:         break;
    }
    return {};
}
