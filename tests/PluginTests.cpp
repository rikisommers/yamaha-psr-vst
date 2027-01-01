// Drives each plugin without a host:  PluginTests [instrument 0-5] [output directory]
// With a directory, saves an editor screenshot and a WAV auditioning every factory patch.
#include "../Source/plugin/PluginEditor.h"
#include "../Source/dsp/DrumDesigner.h"
#include <iostream>

static int failures = 0;
static void check (bool ok, const juce::String& what) { std::cout << (ok ? "ok    " : "FAIL  ") << what << std::endl; if (! ok) ++failures; }

static void writeWav (const juce::File& wav, const std::vector<float> (&tape)[2])
{
    wav.deleteFile();
    juce::FileOutputStream out (wav);
    const int frames = (int) tape[0].size();
    out.write ("RIFF", 4); out.writeInt (36 + frames * 4); out.write ("WAVEfmt ", 8); out.writeInt (16);
    out.writeShort (1); out.writeShort (2); out.writeInt (48000); out.writeInt (192000); out.writeShort (4); out.writeShort (16);
    out.write ("data", 4); out.writeInt (frames * 4);
    for (int i = 0; i < frames; ++i) for (auto& t : tape) out.writeShort ((short) juce::roundToInt (juce::jlimit (-1.0f, 1.0f, t[(size_t) i]) * 32767.0f));
}

static void test (InstrumentId id, const juce::File& output)
{
    PsrProcessor p (id);
    const auto& instrument = *p.instrument;
    std::cout << "\n" << instrument.name << " (" << instrument.params.size() << " parameters, " << instrument.factory.size() << " patches)" << std::endl;
    p.setPlayConfigDetails (0, 2, 48000.0, 512);
    p.prepareToPlay (48000.0, 512);

    juce::AudioBuffer<float> buffer (2, 512);
    std::vector<float> tape[2], kitTape[2];
    bool record = false;
    const auto run = [&] (juce::MidiBuffer midi, int blocks = 1)
    {
        float peak = 0;
        for (int i = 0; i < blocks; ++i)
        {
            p.processBlock (buffer, midi);
            midi.clear();
            peak = juce::jmax (peak, buffer.getMagnitude (0, 512));
            if (record) for (int c = 0; c < 2; ++c) tape[c].insert (tape[c].end(), buffer.getReadPointer (c), buffer.getReadPointer (c) + 512);
        }
        return peak;
    };
    const auto set = [&] (const juce::String& param, float v) { auto* x = p.state.getParameter (param); x->setValueNotifyingHost (x->convertTo0to1 (v)); };
    const auto value = [] (PsrProcessor& x, const ParamDef& d) { return x.state.getRawParameterValue (d.id)->load(); };
    const auto notes = [&] (bool on) { juce::MidiBuffer m; for (int n : { 48, 60, 64, 67 }) m.addEvent (on ? juce::MidiMessage::noteOn (1, n, 0.85f) : juce::MidiMessage::noteOff (1, n), 0); return m; };
    const auto beat = [] (int step)
    {
        juce::MidiBuffer m;
        static const int pattern[8][2] = { { 36, 42 }, { 42, 0 }, { 38, 42 }, { 36, 46 }, { 36, 42 }, { 45, 41 }, { 38, 42 }, { 48, 49 } };
        for (int n : pattern[step % 8]) if (n) m.addEvent (juce::MidiMessage::noteOn (10, n, 0.9f), 0);
        return m;
    };

    for (auto& d : instrument.params) if (d.id.endsWith ("chipClock"))
    {
        psr::ShapeParams s;
        s.chipClock = value (p, d);
        if (std::abs (d.initial - 100.0f) < 0.01f && s.clockRatio() != 1.0) check (false, d.id + " isn't quite 100 % by default: " + juce::String (s.chipClock, 6));
        auto* x = p.state.getParameter (d.id);
        s.chipClock = x->convertFrom0to1 (x->convertTo0to1 (100.0f));
        check (s.clockRatio() == 1.0, d.id + " at 100 % (" + juce::String (s.chipClock, 6) + " to the host) is the chip's normal clock");
        break;
    }

    for (auto& d : instrument.params) if (d.id.endsWith ("crushMix"))
    {
        auto* x = p.state.getParameter (d.id);
        check (x->getText (0.0f, 32) == "0 %" && x->getText (1.0f, 32) == "100 %" && std::abs (x->getValueForText ("25") - 0.25f) < 1e-4f, d.id + " reads 0 % to 100 %, and can be typed that way");
        break;
    }

    if (instrument.indexOf ("lfo2Target") >= 0)                 // the LFO graphs: fixed length, one wave per cycle
    {
        for (auto& column : instrument.columns) for (auto& row : column.advanced) for (auto& panel : row)
            if (panel.ids.contains ("lfo2Rate"))
                for (float rate : { 0.02f, 0.5f, 5.0f, 60.0f })
                {
                    const auto view = panel.graph ([&] (const juce::String& param)
                    { return param == "lfo2Target" ? 5.0f : param == "lfo2Rate" ? rate : param == "lfo2Amount" ? 0.5f : param == "lfo2Shape" ? 0.0f : instrument.params[(size_t) instrument.indexOf (param)].initial; });
                    int dips = 0;
                    const auto& c = view.curve.points;
                    for (size_t i = 1; i + 1 < c.size(); ++i) dips += c[i].level < c[i - 1].level && c[i].level <= c[i + 1].level;
                    check (view.why.isEmpty() && view.curve.end() == 4.0f && dips == juce::roundToInt (4.0f * rate), "LFO graph at " + juce::String (rate) + " Hz: " + juce::String (dips) + " waves in 4 s");
                }
    }

    // The output display sees what the host gets.
    {
        PsrProcessor fresh (id);
        fresh.prepareToPlay (48000, 512);
        juce::AudioBuffer<float> block (2, 512);
        auto midi = notes (true);
        for (int i = 0; i < 12; ++i) { fresh.processBlock (block, midi); midi.clear(); }
        std::vector<float> seen ((size_t) OutputAnalysis::length);
        fresh.output.latest (seen.data(), OutputAnalysis::length);
        bool same = true;
        for (int i = 0; i < 512; ++i) same = same && seen[seen.size() - 512 + (size_t) i] == 0.5f * (block.getSample (0, i) + block.getSample (1, i));
        OutputAnalysis a, tone;
        a.update (seen.data(), 48000);
        for (size_t i = 0; i < seen.size(); ++i) seen[i] = 0.5f * (float) std::sin (juce::MathConstants<double>::twoPi * 1000.0 * (double) i / 48000.0);
        tone.update (seen.data(), 48000);
        const auto top = std::max_element (tone.spectrum.begin(), tone.spectrum.end());
        const float hz = OutputAnalysis::hertz ((float) (top - tone.spectrum.begin()));
        check (same && a.peak > 0.01f && std::abs (hz / 1000.0f - 1.0f) < 0.05f && std::abs (*top + 6.0f) < 1.5f && std::abs (tone.wave.front()) < 0.07f,
               "the output display shows the output; a 1 kHz tone at -6 dB reads " + juce::String (juce::roundToInt (hz)) + " Hz, " + juce::String (*top, 1) + " dB");
    }

    if (instrument.columns.front().role)                        // which operators are marked as carriers
    {
        const auto roles = [&] (float algorithm, float level2)
        {
            juce::String s;
            for (auto& c : instrument.columns) if (c.role) s << (int) c.role ([&] (const juce::String& param) { return param == "algorithm" ? algorithm : param == "op2Level" ? level2 : 20.0f; });
            return s;
        };
        check (roles (0, 0) == "0002" && roles (4, 20) == "0102" && roles (4, 5) == "0201" && roles (5, 30) == "0112" && roles (7, 20) == "1112", "carriers are marked by algorithm, the loudest as the main one");
    }

    // The dots on the graphs: on the line, moving along it, and for the envelope gone when it is over.
    for (const juce::String first : { "mixEnv", "lfo2Target" }) if (instrument.indexOf (first) >= 0)
    {
        PsrProcessor fresh (id);
        fresh.prepareToPlay (48000, 512);
        const auto read = [&] (const juce::String& param) { return fresh.state.getRawParameterValue (param)->load(); };
        const std::pair<const char*, float> settings[] = { { "crushRate", 20000 }, { "mixEnv", 1 }, { "mixAttack", 300 }, { "mixDecay", 400 }, { "mixSustain", 0.4f }, { "mixRelease", 300 },
                                                           { "lfo2Target", 5 }, { "lfo2Rate", 1 }, { "lfo2Amount", 0.5f }, { "lfo2Delay", 400 }, { "lfo2Attack", 600 }, { "lfo2Sync", 1 } };
        for (auto& [param, v] : settings) if (auto* x = fresh.state.getParameter (param)) x->setValueNotifyingHost (x->convertTo0to1 (v));
        for (auto& column : fresh.instrument->columns) for (auto& row : column.advanced) for (auto& panel : row)
            if (panel.ids[0] == first)
            {
                juce::AudioBuffer<float> block (2, 512);
                const bool lfo = first != "mixEnv";
                bool before = panel.graph (read).dot.has_value(), on = true, forwards = true, after = false;
                float last = 0, off = 0, start = 1, farthest = 0;
                for (int i = 0; i < 700; ++i)                   // 7.5 s, the key let go at 3.2 s
                {
                    auto midi = i == 0 ? notes (true) : i == 300 ? notes (false) : juce::MidiBuffer();
                    fresh.processBlock (block, midi);
                    const auto view = panel.graph (read);
                    after = view.dot.has_value();
                    if (! after) { on = on && i > 300; continue; }
                    if (i == 0) start = view.dot->seconds;
                    if (view.dot->seconds < last) forwards = forwards && lfo && last > 3.9f && view.dot->seconds >= 1.0f - 0.01f;
                    last = view.dot->seconds;
                    farthest = juce::jmax (farthest, last);
                    off = juce::jmax (off, std::abs (view.dot->level - view.curve.at (last)));
                }
                check ((lfo || ! before) && on && forwards && after == lfo && start < 0.02f && off < 0.03f && farthest > 0.9f * (lfo ? 4.0f : panel.graph (read).curve.end()),
                       panel.title + ": the dot starts at " + juce::String (start, 3) + " s, reaches " + juce::String (farthest, 2) + " s and stays within " + juce::String (off, 3) + " of the line");
            }
    }

    // Each LFO on each target, set the way a host does it: the sound changes, and the target's knob is told where it is.
    if (instrument.indexOf ("lfo2Target") >= 0)
    {
        static const char* targets[] = { "crushMix", "chipClock", "leak", "crushJitter", "crushRate", "crushBits" };
        using Settings = std::vector<std::pair<juce::String, float>>;
        const auto listen = [&] (const Settings& settings, const juce::String& watch, float& low, float& high)     // a new plugin every time, so that nothing is left over
        {
            PsrProcessor fresh (id);
            fresh.prepareToPlay (48000, 512);
            const auto read = [&] (const juce::String& param) { return fresh.state.getRawParameterValue (param)->load(); };
            for (auto& [param, v] : settings) { auto* x = fresh.state.getParameter (param); x->setValueNotifyingHost (x->convertTo0to1 (v)); }
            low = 1e9f; high = -1e9f;
            std::vector<float> out;
            juce::AudioBuffer<float> block (2, 512);
            for (int i = 0; i < 60; ++i)
            {
                auto midi = i == 0 ? notes (true) : juce::MidiBuffer();
                fresh.processBlock (block, midi);
                out.insert (out.end(), block.getReadPointer (0), block.getReadPointer (0) + 512);
                if (const auto at = fresh.instrument->live (watch, read)) { low = juce::jmin (low, *at); high = juce::jmax (high, *at); }
            }
            return out;
        };
        for (const juce::String lfo : { "lfo2", "lfo3" })
        {
            juce::String report;
            bool all = true;
            for (int t = 0; t < 6; ++t)
            {
                Settings settings { { lfo + "Rate", 4.0f } };
                if (instrument.indexOf ("digitalLevel") >= 0) settings.push_back ({ "digitalLevel", 0.0f });        // off to start with
                if (t == 0 || t == 3) settings.push_back ({ "crushRate", 6000.0f });        // something to mix in, or to make unsteady
                float low, high;
                const auto still = listen (settings, targets[t], low, high);
                all = all && high < low && still == listen (settings, targets[t], low, high);       // no marker until the LFO is on it; and it repeats
                settings.push_back ({ lfo + "Target", (float) (t + 1) });
                settings.push_back ({ lfo + "Amount", t == 2 ? 1.0f : t == 5 ? 0.8f : 0.5f });         // Leak is subtle, and so are the first few bits
                const auto moved = listen (settings, targets[t], low, high);
                double change = 0, sum = 0;
                for (size_t i = 0; i < still.size(); ++i) { change += juce::square (moved[i] - still[i]); sum += juce::square (still[i]); }
                const auto& d = instrument.params[(size_t) instrument.indexOf (targets[t])];
                const double db = 10 * std::log10 (change / sum + 1e-12);
                report << " " << d.label << " " << d.text (low) << " to " << d.text (high) << " (" << juce::roundToInt (db) << " dB)";
                all = all && db > (instrument.isDrums ? -60 : -45) && high - low > 0.2f * (d.id == "chipClock" ? 100.0f : d.max - d.min);
            }
            check (all, lfo + " moves and changes the sound of:" + report);
        }
    }

    // Aliasing with One Way off: to both sides of the knob. It starts on, which is how it always was.
    if (instrument.indexOf ("lfo2AliasOneWay") >= 0 || instrument.pads > 0)
    {
        const juce::String pre = instrument.pads > 0 ? "p1_" : "";
        juce::String report;
        bool all = instrument.params[(size_t) instrument.indexOf (pre + "lfo2AliasOneWay")].initial > 0.5f;
        const std::pair<const char*, float> middles[] = { { "crushMix", 0.5f }, { "chipClock", 100 }, { "leak", 0.5f }, { "crushJitter", 0.5f }, { "crushRate", 5000 }, { "crushBits", 8 } };
        for (int t = 0; t < 6; ++t)
        {
            float low[2] { 1e9f, 1e9f }, high[2] { -1e9f, -1e9f }, lineLow = 9, lineHigh = -9;
            std::vector<float> sound[2];
            for (int oneWay = 0; oneWay < 2; ++oneWay)
            {
                PsrProcessor fresh (id);
                fresh.prepareToPlay (48000, 512);
                const auto read = [&] (const juce::String& param) { return fresh.state.getRawParameterValue (param)->load(); };
                const auto put = [&] (const juce::String& param, float v) { if (auto* x = fresh.state.getParameter (pre + param)) x->setValueNotifyingHost (x->convertTo0to1 (v)); };
                put ("digitalLevel", 0); put ("engine", 2); put ("chipDecay", 2000); put ("crushRate", 6000);
                put (middles[t].first, middles[t].second);
                put ("lfo2On", 1); put ("lfo2Target", (float) t + 1); put ("lfo2Rate", 4); put ("lfo2Amount", 0.5f); put ("lfo2AliasOneWay", (float) oneWay);
                juce::AudioBuffer<float> block (2, 512);
                for (int i = 0; i < 60; ++i)
                {
                    auto midi = i == 0 ? notes (true) : juce::MidiBuffer();
                    if (i % 20 == 0) midi.addEvent (juce::MidiMessage::noteOn (10, 36, 0.9f), 0);
                    fresh.processBlock (block, midi);
                    sound[oneWay].insert (sound[oneWay].end(), block.getReadPointer (0), block.getReadPointer (0) + 512);
                    if (const auto at = fresh.instrument->live (pre + middles[t].first, read)) { low[oneWay] = juce::jmin (low[oneWay], *at); high[oneWay] = juce::jmax (high[oneWay], *at); }
                    if (oneWay == 0 && i == 59) for (auto& c : fresh.instrument->columns) for (auto& row : c.advanced) for (auto& panel : row) if (panel.ids.contains (pre + "lfo2Rate"))
                    { const auto view = panel.graph (read); for (auto& x : view.curve.points) { lineLow = juce::jmin (lineLow, x.level); lineHigh = juce::jmax (lineHigh, x.level); } }
                }
            }
            const float m = middles[t].second;
            const bool good = low[0] < 0.9f * m && high[0] > 1.1f * m && (high[1] <= 1.01f * m || low[1] >= 0.99f * m) && sound[0] != sound[1] && lineLow < lineHigh - 0.2f;
            const auto& d = instrument.params[(size_t) instrument.indexOf (pre + middles[t].first)];
            report << " " << d.label << " " << d.text (low[0]) << " to " << d.text (high[0]) << (good ? "" : " WRONG");
            all = all && good;
        }
        check (all, "LFO 2 with Aliasing One Way off:" + report);
    }

    // A drum machine's LFOs on each control of each drum: heard, shown on the right knob, and greyed out where there is none.
    if (const int drum = instrument.indexOf ("lfo2Drum"); drum >= 0)
    {
        const auto& drums = instrument.params[(size_t) drum].choices;
        const auto& values = instrument.params[(size_t) instrument.indexOf ("lfo2DrumTarget")].choices;
        const bool fm = drums.size() == 8;
        const std::vector<int> hits = fm ? std::vector<int> { 36, 36, 38, 41, 45, 48, 42, 49 } : std::vector<int> { 36, 38, 41, 45, 48, 42 };
        int heard = 0, greyed = 0;
        bool all = true;
        juce::StringArray moved;
        for (int d = 0; d < drums.size(); ++d)
            for (int value = 0; value < values.size(); ++value)
            {
                juce::String why, knob;
                float low = 1e9f, high = -1e9f;
                bool allowed = true;
                int dots = 0;
                const auto listen = [&] (float amount)
                {
                    PsrProcessor fresh (id);
                    fresh.prepareToPlay (48000, 512);
                    const auto read = [&] (const juce::String& param) { return fresh.state.getRawParameterValue (param)->load(); };
                    const auto put = [&] (const juce::String& param, float v) { if (auto* x = fresh.state.getParameter (param)) x->setValueNotifyingHost (x->convertTo0to1 (v)); };
                    for (auto& x : instrument.params)           // everything switched on, and nothing at the end of its range
                    {
                        if (x.id.startsWith ("lfo")) continue;
                        if (x.id.endsWith ("_filterType")) put (x.id, 1);
                        else if (x.id.endsWith ("_cutoff")) put (x.id, 2000);
                        else if (x.id.endsWith ("_overflow")) put (x.id, 1);
                        else if (x.id.endsWith ("_crushRate")) put (x.id, 6000);
                        else if (x.id.endsWith ("_crushBits")) put (x.id, 5);
                        else if (x.id.endsWith ("_crushMix")) put (x.id, 0.5f);
                        else if (x.id.endsWith ("_drive")) put (x.id, 12);
                        else if (fm && ! x.id.containsChar ('_') && x.kind == ParamDef::integer && (x.id.endsWith ("Attack") || x.id.endsWith ("Level") || x.id.endsWith ("Sustain"))) put (x.id, x.max * 0.4f);
                        else if (fm && x.id == "snareRelease") put (x.id, 4);           // at the same speed as Decay, Sustain can't be heard
                    }
                    put ("digitalLevel", 0);
                    put ("lfo2Module", 2); put ("lfo2Drum", (float) d); put ("lfo2DrumTarget", (float) value); put ("lfo2Rate", 3); put ("lfo2Shape", 1); put ("lfo2Amount", amount);
                    std::vector<float> out;
                    juce::AudioBuffer<float> block (2, 512);
                    dots = 0; low = 1e9f; high = -1e9f;
                    for (int i = 0; i < 60; ++i)
                    {
                        juce::MidiBuffer midi;
                        if (i % 15 == 0) { midi.addEvent (juce::MidiMessage::noteOn (10, hits[(size_t) d], 0.9f), 0); if (hits[(size_t) d] == 42 && i % 30 == 0) midi.addEvent (juce::MidiMessage::noteOn (10, 46, 0.9f), 1); }
                        fresh.processBlock (block, midi);
                        out.insert (out.end(), block.getReadPointer (0), block.getReadPointer (0) + 512);
                        if (i % 2) continue;
                        int now = 0;
                        for (auto& x : fresh.instrument->params) if (fresh.instrument->canMove (x.id)) if (const auto at = fresh.instrument->live (x.id, read)) { ++now; knob = x.id; low = juce::jmin (low, *at); high = juce::jmax (high, *at); }
                        dots = juce::jmax (dots, now);
                    }
                    for (auto& row : fresh.instrument->columns.back().advanced) for (auto& panel : row) if (panel.ids.contains ("lfo2Rate")) { why = panel.graph (read).why; allowed = panel.allows ("lfo2DrumTarget", value, read); }
                    return out;
                };
                const auto still = listen (0);
                const bool unmarked = dots == 0;
                const auto turned = listen (0.8f);
                const auto name = drums[d] + " " + values[value];
                bool good;
                if (! allowed) { ++greyed; good = why == "this drum has none" && still == turned && dots == 0; }
                else
                {
                    ++heard;
                    good = why.isEmpty() && unmarked && dots == 1 && high > low && still != turned;
                    moved.add (name + " " + instrument.params[(size_t) juce::jmax (0, instrument.indexOf (knob))].text (low) + " to " + instrument.params[(size_t) juce::jmax (0, instrument.indexOf (knob))].text (high));
                }
                if (! good) std::cout << "      " << name << " (" << knob << ") " << why << ", dots " << dots << ", " << low << " to " << high << (still == turned ? ", unheard" : "") << std::endl;
                all = all && good;
            }
        check (all && heard > 50, "a drum machine's LFO 2 on " + juce::String (heard) + " drum controls, " + juce::String (greyed) + " greyed out: " + moved.joinIntoString ("; "));
    }

    // And the same for every target outside the aliasing section: what the knob's dot and the graph say.
    if (const int module = instrument.indexOf ("lfo2Module"); module >= 0)
    {
        juce::StringArray seen;
        bool all = true;
        const auto count = [&] (const char* param) { const int i = instrument.indexOf (param); return i < 0 ? 1 : instrument.params[(size_t) i].choices.size(); };
        for (int m = 1; m < count ("lfo2Module") - 1 - (instrument.isDrums ? 1 : 0); ++m)             // the last is LFO, below; drums are above
            for (int op = 0; op < (m == 3 ? count ("lfo2Op") : 1); ++op)
                for (int t = 0; t < (m == 1 ? count ("lfo2FilterTarget") : m == 3 ? count ("lfo2OpTarget") : 1); ++t)
                {
                    PsrProcessor fresh (id);
                    fresh.prepareToPlay (48000, 512);
                    const auto read = [&] (const juce::String& param) { return fresh.state.getRawParameterValue (param)->load(); };
                    const std::pair<const char*, float> settings[] = { { "filterType", 1 }, { "cutoff", 1000 }, { "lfo2Module", (float) m }, { "lfo2Op", (float) op }, { m == 1 ? "lfo2FilterTarget" : "lfo2OpTarget", (float) t }, { "lfo2Rate", 4 }, { "lfo2Amount", 0.5f } };
                    for (auto& [param, v] : settings) if (auto* x = fresh.state.getParameter (param)) x->setValueNotifyingHost (x->convertTo0to1 (v));
                    std::map<juce::String, std::pair<float, float>> dots;
                    float low = 9, high = -9;
                    juce::String note;
                    juce::AudioBuffer<float> block (2, 512);
                    for (int i = 0; i < 50; ++i)
                    {
                        auto midi = i == 0 ? notes (true) : juce::MidiBuffer();
                        fresh.processBlock (block, midi);
                        for (auto& d : fresh.instrument->params) if (fresh.instrument->canMove (d.id)) if (const auto at = fresh.instrument->live (d.id, read))
                        { auto& range = dots.try_emplace (d.id, *at, *at).first->second; range.first = juce::jmin (range.first, *at); range.second = juce::jmax (range.second, *at); }
                        for (auto& row : fresh.instrument->columns.back().advanced) for (auto& panel : row) if (panel.ids.contains ("lfo2Rate"))
                        { const auto view = panel.graph (read); all = all && view.why.isEmpty() && view.dot; low = juce::jmin (low, view.dot->level); high = juce::jmax (high, view.dot->level); note = view.note; }
                    }
                    const bool knobless = m == 2 || (instrument.indexOf ("carMult") >= 0 && op == 1 && t == 2);
                    all = all && high - low > 0.1f && note.isNotEmpty() && dots.size() == (knobless ? 0u : 1u);
                    for (auto& [param, range] : dots) { all = all && range.second > range.first; note = param + " " + note; }
                    seen.add (note);
                }
        check (all, "LFO 2 outside the aliasing section: " + seen.joinIntoString ("; "));

        // LFOs that are added, aimed at other LFOs and removed, as the panel does it
        seen.clear();
        all = true;
        for (int which = 0; which < 3; ++which)                 // on LFO 1, 2 and 8
            for (int target = 0; target < 2; ++target)
                for (bool oneWay : { false, true })
                {
                    PsrProcessor fresh (id);
                    fresh.prepareToPlay (48000, 512);
                    const auto read = [&] (const juce::String& param) { return fresh.state.getRawParameterValue (param)->load(); };
                    const auto put = [&] (const juce::String& param, float v) { auto* x = fresh.state.getParameter (param); x->setValueNotifyingHost (x->convertTo0to1 (v)); };
                    const int added = fresh.addLfo();
                    while (which == 2 && fresh.addLfo() >= 0) {}
                    const juce::String to = which == 0 ? "lfo" : which == 1 ? "lfo2" : "lfo8";
                    const juce::String depth = instrument.isDrums ? "lfoFilter" : "lfoPitch";
                    put (depth, 1);
                    if (which > 0) { put (to + "Module", instrument.isDrums ? 1.0f : 2.0f); put ("filterType", 1); put (to + "Amount", 0.3f); }
                    put ("lfo4Module", (float) count ("lfo4Module") - 1); put ("lfo4Lfo", which == 2 ? 7.0f : (float) which); put ("lfo4LfoTarget", (float) target); put ("lfo4OneWay", oneWay); put ("lfo4Rate", 4); put ("lfo4Amount", 0.3f);
                    const juce::String watch = target == 0 ? to + "Rate" : which == 0 ? depth : to + "Amount";
                    float low = 1e9f, high = -1e9f;
                    juce::String note, why;
                    juce::AudioBuffer<float> block (2, 512);
                    for (int i = 0; i < 50; ++i)
                    {
                        auto midi = i == 0 ? notes (true) : juce::MidiBuffer();
                        fresh.processBlock (block, midi);
                        if (const auto at = fresh.instrument->live (watch, read)) { low = juce::jmin (low, *at); high = juce::jmax (high, *at); }
                        for (auto& row : fresh.instrument->columns.back().advanced) for (auto& panel : row) if (panel.lfo == 2) { const auto view = panel.graph (read); note = view.note; why = view.why; }
                    }
                    const float knob = read (watch);
                    all = all && added == 2 && why.isEmpty() && high > knob * 1.1f && (oneWay ? low >= knob * 0.999f : low < knob * 0.95f);
                    fresh.removeLfo (2);
                    fresh.processBlock (block, *std::make_unique<juce::MidiBuffer>());
                    all = all && ! fresh.hasLfo (2) && ! fresh.instrument->live (watch, read) && fresh.addLfo() == 2 && read ("lfo4Amount") == instrument.params[(size_t) instrument.indexOf ("lfo4Amount")].initial && read ("lfo4Target") == 0.0f;
                    seen.add (watch + " " + note + " (" + juce::String (low, 2) + " to " + juce::String (high, 2) + ")" + why);
                }
        check (all, "LFO 4 added, moving other LFOs, and removed: " + seen.joinIntoString ("; "));
    }

    // Drum Designer: the LFOs and mix envelope of a pad, and of all pads, each setting heard and shown.
    if (instrument.pads > 0)
    {
        using Settings = std::vector<std::pair<juce::String, float>>;
        struct Heard { std::vector<float> sound; float low = 1e9f, high = -1e9f, dotLow = 9, dotHigh = -9; juce::String note, why; bool dot = false; };
        const auto listen = [&] (const Settings& settings, const juce::String& watch, const juce::String& rateId)
        {
            PsrProcessor fresh (id);
            fresh.loadPatch (*std::find_if (instrument.factory.begin(), instrument.factory.end(), [] (auto& f) { return f.name == "Blank Kit"; }));
            fresh.prepareToPlay (48000, 512);
            const auto read = [&] (const juce::String& param) { return fresh.state.getRawParameterValue (param)->load(); };
            for (auto& [param, v] : settings) { auto* x = fresh.state.getParameter (param); x->setValueNotifyingHost (x->convertTo0to1 (v)); }
            Heard h;
            juce::AudioBuffer<float> block (2, 512);
            for (int i = 0; i < 90; ++i)
            {
                juce::MidiBuffer midi;
                if (i % 30 == 0) midi.addEvent (juce::MidiMessage::noteOn (10, 36, 0.9f), 0);
                fresh.processBlock (block, midi);
                h.sound.insert (h.sound.end(), block.getReadPointer (0), block.getReadPointer (0) + 512);
                if (fresh.instrument->canMove (watch)) if (const auto at = fresh.instrument->live (watch, read)) { h.low = juce::jmin (h.low, *at); h.high = juce::jmax (h.high, *at); }
                for (auto& column : fresh.instrument->columns) for (auto& row : column.advanced) for (auto& panel : row) if (panel.graph && panel.ids.contains (rateId))
                { const auto view = panel.graph (read); h.note = view.note; h.why = view.why; if (view.dot) { h.dot = true; h.dotLow = juce::jmin (h.dotLow, view.dot->level); h.dotHigh = juce::jmax (h.dotHigh, view.dot->level); } }
            }
            return h;
        };
        const auto difference = [] (const Heard& a, const Heard& b) { double c = 0, s = 0; for (size_t i = 0; i < a.sound.size(); ++i) { c += juce::square (a.sound[i] - b.sound[i]); s += juce::square (a.sound[i]); } return 10 * std::log10 (c / (s + 1e-9) + 1e-12); };

        for (const juce::String pre : { "p1_", "all_" })        // LFO 1 on the filter
        {
            Settings base { { "p1_noise", 0.8f }, { "p1_noiseDecay", 400 }, { pre + "cutoff", 800 } };
            const auto plain = listen (base, pre + "cutoff", pre + "lfoRate");
            base.push_back ({ pre + "lfoFilter", 3 });
            const auto off = listen (base, pre + "cutoff", pre + "lfoRate");
            base.push_back ({ pre + "filterType", 1 });
            const auto on = listen (base, pre + "cutoff", pre + "lfoRate");
            base[3].second = 0;
            const auto still = listen (base, pre + "cutoff", pre + "lfoRate");
            check (plain.why.startsWith ("turn up") && off.why == "set FILTER Type first" && off.sound == plain.sound && off.high < off.low && on.why.isEmpty() && on.dot && difference (still, on) > -20 && on.low < 400 && on.high > 1600 && still.high < still.low,
                   pre + "LFO 1 to Filter says that the filter is off, and with it on goes from " + juce::String (on.low, 0) + " to " + juce::String (on.high, 0) + " Hz: " + on.note);
        }

        juce::StringArray seen;
        bool all = true;
        const juce::String lfo = "lfo3";
        const auto attempt = [&] (const juce::String& pre, Settings base, const Settings& aim, const juce::String& watch)
        {
            base.insert (base.end(), { { pre + lfo + "On", 1 }, { pre + lfo + "Rate", 5 }, { pre + lfo + "Amount", 0 } });
            base.insert (base.end(), aim.begin(), aim.end());
            const auto still = listen (base, watch, pre + lfo + "Rate"), again = listen (base, watch, pre + lfo + "Rate");
            base.push_back ({ pre + lfo + "Amount", 0.7f });
            const auto moved = listen (base, watch, pre + lfo + "Rate");
            const double db = difference (still, moved);
            const bool dots = watch.isEmpty() || (still.high < still.low && moved.high > moved.low);
            const bool good = still.sound == again.sound && db > -45 && dots && moved.why.isEmpty() && moved.dot && moved.dotHigh - moved.dotLow > 0.1f;
            if (! good) std::cout << "      " << watch << " " << moved.note << " " << moved.why << " " << db << " dB, " << moved.low << " to " << moved.high << ", dot " << moved.dotLow << " to " << moved.dotHigh << std::endl;
            all = all && good;
            seen.add (watch + " " + juce::String (juce::roundToInt (db)) + " dB");
        };
        static const std::vector<const char*> sources[3] = { { "tone", "toneDecay", "click", "noise", "noiseDecay", "noiseTone", "noiseClock" },
            { "opMult", "opAttack", "opDecay", "opSustain", "opRelease", "modLevel", "modMult", "modAttack", "modDecay", "modSustain", "modRelease", "feedback" }, { "chipDecay", "dacBits" } };
        static const char* menus[3] = { "AnalogTarget", "FmTarget", "DigitalTarget" };
        for (int engine = 0; engine < 3; ++engine)
            for (size_t t = 0; t < sources[engine].size(); ++t)
                attempt ("p1_", { { "p1_engine", (float) engine }, { "p1_noise", 0.6f }, { "p1_toneDecay", 300 }, { "p1_noiseDecay", 300 }, { "p1_chipDecay", 400 }, { "p1_tune", 200 }, { "p1_opAttack", 9 }, { "p1_opDecay", t == 3 || t == 4 ? 12.0f : 5.0f }, { "p1_opRelease", t == 3 ? 3.0f : 5.0f }, { "p1_modDecay", 7 }, { "p1_modAttack", 9 }, { "p1_modRelease", 6 }, { "p1_feedback", 3 }, { "p1_dacBits", 4 } },
                         { { "p1_lfo3Module", 3 }, { juce::String ("p1_lfo3") + menus[engine], (float) t } }, juce::String ("p1_") + sources[engine][t]);
        check (all, "a pad's LFO 3 on its engine: " + seen.joinIntoString ("; "));

        seen.clear(); all = true;
        static const char* places[] = { "level", "pan", "sweep", "sweepTime", "ampAttack", "ampHold", "ampDecay", "ampRelease" };
        for (int t = 0; t < 7; ++t)
            attempt ("p1_", { { "p1_toneDecay", 300 }, { "p1_tune", 200 }, { "p1_level", -12 }, { "p1_sweep", 12 }, { "p1_sweepTime", 100 }, { "p1_ampAttack", 100 }, { "p1_ampHold", 50 }, { "p1_ampDecay", 150 } },
                     { { "p1_lfo3Module", 5 }, { "p1_lfo3PadTarget", (float) t } }, juce::String ("p1_") + places[t]);
        check (all, "a pad's LFO 3 on the pad itself: " + seen.joinIntoString ("; "));

        for (const juce::String pre : { "p1_", "all_" })
        {
            seen.clear(); all = true;
            const bool pad = pre == "p1_";
            const Settings base { { "p1_engine", 2 }, { "p1_chipDecay", 400 }, { "p1_tune", 200 }, { pre + "filterType", 1 }, { pre + "cutoff", 1000 }, { pre + "resonance", 0.5f }, { pre + "crushRate", 6000 }, { pre + "crushBits", 8 } };
            attempt (pre, base, { { pre + "lfo3Module", 1 } }, pre + "cutoff");
            attempt (pre, base, { { pre + "lfo3Module", 1 }, { pre + "lfo3FilterTarget", 1 } }, pre + "resonance");
            if (pad) attempt (pre, base, { { pre + "lfo3Module", 2 } }, {});
            const juce::StringArray controls = pad ? juce::StringArray { "crushMix", "chipClock", "leak", "crushJitter", "crushRate", "crushBits" } : juce::StringArray { "crushMix", "crushJitter", "crushRate", "crushBits" };
            for (int t = 0; t < controls.size(); ++t) attempt (pre, base, { { pre + "lfo3Target", (float) (t + 1) } }, pre + controls[t]);
            auto chained = base;
            chained.insert (chained.end(), { { pre + "lfo2On", 1 }, { pre + "lfo2Module", 1 }, { pre + "lfo2Amount", 0.5f }, { pre + "lfoFilter", 1 } });
            for (float which : { 0.0f, 1.0f }) for (float what : { 0.0f, 1.0f })
                attempt (pre, chained, { { pre + "lfo3Module", pad ? 4.0f : 2.0f }, { pre + "lfo3Lfo", which }, { pre + "lfo3LfoTarget", what } }, pre + (which < 0.5f ? (what < 0.5f ? "lfoRate" : "lfoFilter") : what < 0.5f ? "lfo2Rate" : "lfo2Amount"));
            check (all, pre + "LFO 3 on everything else: " + seen.joinIntoString ("; "));

            Settings crushed { { "p1_toneDecay", 800 }, { "p1_tune", 300 }, { pre + "crushRate", 3000 }, { pre + "mixAttack", 30 }, { pre + "mixDecay", 150 } };
            const auto full = listen (crushed, pre + "crushMix", pre + "mixAttack");
            crushed.push_back ({ pre + "mixEnv", 1 });
            const auto shaped = listen (crushed, pre + "crushMix", pre + "mixAttack");
            crushed.push_back ({ pre + "mixSmooth", 1 });
            const auto smooth = listen (crushed, pre + "crushMix", pre + "mixAttack");
            check (full.why == "turn up Env Amt" && shaped.why.isEmpty() && shaped.dot && shaped.dotHigh > 0.9f && difference (full, shaped) > -20 && shaped.high > 0.9f && shaped.low < 0.1f && smooth.sound != shaped.sound,
                   pre + "mix envelope takes Mix from " + juce::String (shaped.low, 2) + " to " + juce::String (shaped.high, 2) + ", and Smooth changes it by " + juce::String (difference (shaped, smooth), 0) + " dB");
        }
    }

    bool complete = true;
    juce::StringArray shown;
    for (auto& column : instrument.columns)
    {
        for (auto& mainId : column.main) if (mainId.isNotEmpty() && mainId != "decay") shown.add (mainId);
        for (auto& row : column.advanced) for (auto& panel : row) shown.addArray (panel.ids);
    }
    if (instrument.keyPanel) shown.addArray (instrument.keyPanel->ids);
    int switches = 0;                                           // "in the kit" is set by Add and Remove instead, groups by the bar below the columns
    for (auto& d : instrument.params) if (d.id == "keyMode" || d.id == "keyGroup" || d.id.endsWith ("_group") || (instrument.pads > 0 && d.id.endsWith ("_on")) || (d.id.contains ("lfo") && d.id.endsWith ("On"))) ++switches; else if (! shown.contains (d.id)) { complete = false; std::cout << "      not on the panel: " << d.id << std::endl; }
    check (complete && shown.size() + switches == (int) instrument.params.size(), "every parameter is on the panel once");

    {
        juce::StringArray names, groups;
        bool tidy = true;
        for (auto& f : instrument.factory)
        {
            tidy = tidy && ! names.contains (f.name) && f.group.isEmpty() == instrument.factory.front().group.isEmpty();
            if (groups.isEmpty() || groups[groups.size() - 1] != f.group) { tidy = tidy && ! groups.contains (f.group); groups.add (f.group); }
            names.add (f.name);
        }
        check (tidy, "patch names are unique, and all are in " + juce::String (groups.size()) + " menu group(s)");
    }

    record = output.isDirectory();
    for (auto& patch : instrument.factory)
    {
        p.loadPatch (patch);
        run ({}, 4);
        float loud = 0;
        if (instrument.isDrums) for (int s = 0; s < 8; ++s) loud = juce::jmax (loud, run (beat (s), 18));
        else { loud = run (notes (true), 80); run (notes (false), 50); }
        record = false;
        run ({}, 1500);
        const float tail = run ({}, 10);
        record = output.isDirectory();
        check (loud > 0.05f && loud < 1.0f && tail < 0.003f, patch.name + ": peak " + juce::String (loud, 2) + ", tail " + juce::String (tail, 5));
    }
    record = false;

    const auto silence = [&] { juce::MidiBuffer m; m.addEvent (juce::MidiMessage::allSoundOff (10), 0); run (m, 4); };
    if (instrument.pads > 0)
    {
        for (int i = 0; i < 2; ++i) kitTape[i].swap (tape[i]);
        p.loadPatch (*std::find_if (instrument.factory.begin(), instrument.factory.end(), [] (auto& f) { return f.name == "Blank Kit"; }));       // nothing on All Pads
        for (auto& sound : instrument.sounds)
        {
            p.loadSound (0, sound);
            run ({}, 2);
            record = output.isDirectory();
            juce::MidiBuffer m;
            m.addEvent (juce::MidiMessage::noteOn (10, juce::roundToInt (p.padValue (0, "note")), 0.9f), 0);
            const float loud = run (m, 60);
            record = false;
            check (loud > 0.1f && loud < 1.0f && ! p.soundEdited (0), "sound " + sound.name + ": peak " + juce::String (loud, 2));
            silence();
        }

        // The decay knob in a pad's column follows whatever the pad is playing.
        const auto decayWith = [&] (float engine, float tone, float noise) { set ("p1_engine", engine); set ("p1_tone", tone); set ("p1_noise", noise); return juce::String (p.padDecayId (0)); };
        check (decayWith (0, 1, 0) == "toneDecay" && decayWith (0, 0, 1) == "noiseDecay" && decayWith (1, 1, 0) == "opDecay" && decayWith (2, 1, 0) == "chipDecay", "each pad's column shows the decay that matters");

        // A single sound moves between pads and kits; the pad keeps its note, pan and choke group.
        const juce::TemporaryFile file (PsrProcessor::soundExtension);
        set ("p1_tune", 123.0f);
        set ("p1_cutoff", 777.0f);
        check (p.soundEdited (0) && ! p.soundEdited (6), "an edited sound is noticed, on its own pad only");
        check (p.saveSound (0, file.getFile()) && ! p.soundEdited (0), "one sound saves");
        PsrProcessor q (id);
        const float note = q.padValue (6, "note"), pan = q.padValue (6, "pan"), choke = q.padValue (6, "choke"), neighbour = q.padValue (5, "tune");
        check (q.loadSound (6, file.getFile()) && std::abs (q.padValue (6, "tune") - 123.0f) < 0.1f && std::abs (q.padValue (6, "cutoff") - 777.0f) < 1.0f, "and loads onto another pad of another kit");
        check (q.padValue (6, "note") == note && q.padValue (6, "pan") == pan && q.padValue (6, "choke") == choke && q.padValue (5, "tune") == neighbour, "leaving that pad's note, pan and choke, and the other pads, alone");
        check (q.soundName (6) == file.getFile().getFileNameWithoutExtension() && q.patchEdited(), "the pad shows its name and the kit counts as edited");
        check (! q.loadPatch (file.getFile()), "a sound file isn't mistaken for a kit");
    }

    // A pad's extra LFOs: added on the selected pad only, and part of its sound.
    if (instrument.pads > 0)
    {
        p.loadPatch (instrument.factory.front());
        p.selected = 2;
        const bool none = ! p.hasLfo (0);
        const bool first = p.addLfo() == 0 && p.addLfo() == 1 && p.addLfo() == 2 && p.addLfo() == -1;
        set ("p3_lfo3Rate", 7); set ("p3_mixEnv", 0.5f);
        p.selected = 3;
        const bool alone = ! p.hasLfo (0) && p.soundEdited (2) && ! p.soundEdited (3);
        p.editing = p.editingAll = true;
        const bool apart = ! p.hasLfo (0) && p.addLfo() == 0 && p.state.getRawParameterValue ("all_lfo2On")->load() > 0.5f;
        p.editing = p.editingAll = false;
        const juce::TemporaryFile file (PsrProcessor::soundExtension);
        PsrProcessor q (id);
        const auto get = [&] (const char* param) { return q.state.getRawParameterValue (param)->load(); };
        const bool travels = p.saveSound (2, file.getFile()) && ! p.soundEdited (2) && q.loadSound (5, file.getFile()) && get ("p6_lfo4On") > 0.5f && std::abs (get ("p6_lfo3Rate") - 7) < 0.01f && std::abs (get ("p6_mixEnv") - 0.5f) < 0.01f && get ("p7_lfo4On") < 0.5f;
        q.loadSound (5, instrument.sounds.front());
        check (none && first && alone && apart && travels && get ("p6_lfo4On") < 0.5f, "extra LFOs belong to one pad, and go with its sound");
        p.selected = 0;
    }

    // Every parameter at both extremes must stay finite and bounded.
    p.loadPatch (instrument.factory.front());
    bool sane = true;
    for (size_t index = 0; index < instrument.params.size(); ++index)
    {
        const auto& d_ = instrument.params[index];
        if (instrument.pads > 0 && (int) index >= instrument.padStride && ! d_.id.startsWith ("p1_") && ! d_.id.startsWith ("all_") && d_.id != "kitLevel") continue;      // pads are alike
        const auto& d = instrument.params[index];
        for (float v : { d.min, d.max })
        {
            set (d.id, v);
            auto m = notes (true);
            m.addEvents (beat (0), 0, -1, 0);
            const float peak = run (m, 6);
            if (! std::isfinite (peak) || peak > 1.0f) { sane = false; std::cout << "      " << d.id << " = " << v << " -> " << peak << std::endl; }
        }
        set (d.id, d.initial);
    }
    check (sane, "parameter extremes stay bounded");

    // Up must mean longer or louder on every envelope control, whatever the chip's registers do.
    bool upright = true;
    for (auto& d : instrument.params)
    {
        if (d.kind != ParamDef::integer || ! juce::StringArray { "Attack", "Decay", "Sustain", "Release", "Sus Fade", "Level", "Mod Level" }.contains (d.label)) continue;
        auto* x = p.state.getParameter (d.id);
        const auto low = x->getText (0.0f, 0), high = x->getText (1.0f, 0);
        upright = upright && x->convertFrom0to1 (0.0f) == d.max && x->convertFrom0to1 (1.0f) == d.min && (low.getIntValue() < high.getIntValue() || high == "Off")
               && std::abs (x->getValueForText (high) - 1.0f) < 1e-4f && std::abs (x->getValueForText (low)) < 1e-4f;
    }
    check (upright, "envelope and level controls read upwards");

    // And to the ear: each operator alone, its knobs turned from a quarter to three quarters.
    if (instrument.indexOf ("op1Mult") >= 0 || instrument.indexOf ("carMult") >= 0)
    {
        const bool four = instrument.indexOf ("op1Mult") >= 0;
        juce::String heard;
        bool right = true;
        for (const juce::String op : four ? juce::StringArray { "op1", "op2", "op3", "op4" } : juce::StringArray { "car" })
            for (const juce::String knob : { "Attack", "Decay", "Sustain", "Fade", "Release", "Level" })
            {
                if (instrument.indexOf (op + knob) < 0) continue;
                const auto energy = [&] (float turned)          // in the part of the note that the knob is about
                {
                    PsrProcessor fresh (id);
                    fresh.prepareToPlay (48000, 512);
                    const auto turn = [&] (const juce::String& param, float to) { if (auto* x = fresh.state.getParameter (param)) x->setValueNotifyingHost (to); };
                    const auto put = [&] (const juce::String& param, float v) { if (auto* x = fresh.state.getParameter (param)) x->setValueNotifyingHost (x->convertTo0to1 (v)); };
                    put ("algorithm", 7); put ("feedback", 0); turn ("modLevel", 0);
                    for (const char* other : { "op1", "op2", "op3", "op4" }) if (op != other) turn (juce::String (other) + "Level", 0);
                    turn (op + "Level", 0.9f); turn (op + "Attack", 0); turn (op + "Release", 0.2f);
                    turn (op + "Decay", knob == "Sustain" || knob == "Fade" ? 0.1f : 0.5f); turn (op + "Sustain", knob == "Decay" ? 0.2f : 0.9f); turn (op + "Fade", 1);
                    turn (op + knob, turned);
                    juce::AudioBuffer<float> block (2, 512);
                    double sum = 0;
                    for (int i = 0; i < 90; ++i)                // the key goes up after 0.64 s
                    {
                        auto midi = i == 0 ? notes (true) : i == 60 ? notes (false) : juce::MidiBuffer();
                        fresh.processBlock (block, midi);
                        if (knob == "Attack" ? i < 8 : knob == "Release" ? i > 62 : i < 60) sum += juce::square (block.getRMSLevel (0, 0, 512));
                    }
                    return 10 * std::log10 (sum + 1e-12);
                };
                const double change = energy (0.75f) - energy (0.25f);
                heard << " " << op << knob << " " << (change > 0 ? "+" : "") << juce::String (change, 1);
                right = right && (knob == "Attack" ? change < -0.5 : change > 0.5);
            }
        check (right, "turned up, attacks are slower and everything else longer or louder (dB):" + heard);
    }
    if (id == InstrumentId::fmDrums)
    {
        const auto energy = [&] (float decay, float release)
        {
            p.loadPatch (instrument.factory.front());
            p.state.getParameter ("snareDecay")->setValueNotifyingHost (decay);
            p.state.getParameter ("snareRelease")->setValueNotifyingHost (release);
            run ({}, 100);
            juce::MidiBuffer m;
            m.addEvent (juce::MidiMessage::noteOn (10, 38, 0.9f), 0);
            run (m, 1);
            float sum = 0;
            for (int i = 0; i < 40; ++i) { run ({}); sum += buffer.getRMSLevel (0, 0, 512); }
            return sum;
        };
        check (energy (0.8f, 0.45f) > 1.3f * energy (0.2f, 0.45f) && energy (0.45f, 0.8f) > 1.3f * energy (0.45f, 0.2f), "turning Decay or Release up makes the snare longer");
    }

    // Patches and projects from when the toms shared one set of controls.
    if (instrument.indexOf ("tomLowTune") >= 0)
    {
        p.loadPatch (instrument.factory.front());
        const bool fm = id == InstrumentId::fmDrums;
        const juce::String cutoff = fm ? "tom_cutoff" : "toms_cutoff";
        set ("tomTune", fm ? 5.0f : 200.0f); set ("tomDecay", fm ? 3.0f : 300.0f); set (cutoff, 500.0f);
        const auto strip = [&] (juce::XmlElement& xml)
        { for (auto& d : instrument.params) if (d.since == 3) if (auto* e = xml.getChildByAttribute ("id", d.id)) xml.removeChildElement (e, true); };
        const auto carried = [&] (PsrProcessor& q)
        {
            const auto get = [&] (const char* param) { return q.state.getRawParameterValue (param)->load(); };
            return std::abs (get ("tomLowTune") - (fm ? -1.0f : 144.0f)) < 0.1f && std::abs (get ("tomHighTune") - (fm ? 11.0f : 280.0f)) < 0.1f
                && std::abs (get ("tomLowDecay") - get ("tomDecay")) < 0.1f && std::abs (get ("tomHighDecay") - (fm ? 3.0f : 300.0f)) < 0.1f && std::abs (get ("tomHigh_cutoff") - 500.0f) < 0.5f;
        };
        const juce::TemporaryFile old (PsrProcessor::patchExtension);
        p.savePatch (old.getFile());
        auto xml = juce::parseXML (old.getFile());
        strip (*xml);
        xml->writeTo (old.getFile());
        PsrProcessor a (id), b (id);
        check (a.loadPatch (old.getFile()) && carried (a), "an older patch sets all three toms from its one set");
        juce::MemoryBlock block;
        p.getStateInformation (block);
        auto state = juce::AudioProcessor::getXmlFromBinary (block.getData(), (int) block.getSize());
        strip (*state);
        juce::AudioProcessor::copyXmlToBinary (*state, block);
        b.setStateInformation (block.getData(), (int) block.getSize());
        check (carried (b), "and so does an older project");
    }

    // LFO 1's Attack: what was saved before there was one keeps its sound, by taking it from Delay.
    {
        PsrProcessor q (id), r (id);
        bool right = true;
        const auto put = [] (PsrProcessor& x, const juce::String& param, float v) { auto* y = x.state.getParameter (param); y->setValueNotifyingHost (y->convertTo0to1 (v)); };
        int count = 0;
        juce::String one;
        for (auto& d : instrument.params) if (d.id.endsWith ("lfoDelay")) { put (q, d.id, 300.0f + 10.0f * (float) count++); if (! d.id.startsWith ("all_")) one = d.id; }
        const juce::TemporaryFile old (PsrProcessor::patchExtension), oldSound (PsrProcessor::soundExtension);
        const auto strip = [&] (juce::XmlElement& xml) { for (auto* e = xml.getFirstChildElement(); e != nullptr;) { auto* following = e->getNextElement(); if (e->getStringAttribute ("id").endsWith ("lfoAttack")) xml.removeChildElement (e, true); e = following; } };
        const auto carried = [&]
        {
            int n = 0;
            for (auto& d : instrument.params) if (d.id.endsWith ("lfoDelay")) { const float want = 300.0f + 10.0f * (float) n++, got = r.state.getRawParameterValue (d.id.replace ("lfoDelay", "lfoAttack"))->load(); right = right && std::abs (got - want) < 0.1f; }
        };
        q.savePatch (old.getFile());
        auto xml = juce::parseXML (old.getFile()); strip (*xml); xml->writeTo (old.getFile());
        right = right && r.loadPatch (old.getFile()); carried();
        r.loadPatch (instrument.factory.front());
        juce::MemoryBlock block;
        q.getStateInformation (block);
        auto state = juce::AudioProcessor::getXmlFromBinary (block.getData(), (int) block.getSize()); strip (*state); juce::AudioProcessor::copyXmlToBinary (*state, block);
        r.setStateInformation (block.getData(), (int) block.getSize()); carried();
        if (instrument.pads > 0)
        {
            q.saveSound (2, oldSound.getFile());
            xml = juce::parseXML (oldSound.getFile()); strip (*xml); xml->writeTo (oldSound.getFile());
            right = right && r.loadSound (4, oldSound.getFile()) && std::abs (r.padValue (4, "lfoAttack") - q.padValue (2, "lfoDelay")) < 0.1f;
        }
        check (right && count > 0, juce::String (count) + " LFO 1 Attack(s) come from Delay in older patches, projects and sounds");
    }

    // A kit as one instrument, from the plugin's side.
    if (instrument.keyPanel)
    {
        p.newKit();
        for (auto& s : instrument.sounds) if (s.name == "Hand Clap" || s.name == "Rim" || s.name == "FM Cowbell") p.addPad (s);
        const auto key = [&] (int note) { silence(); juce::MidiBuffer m; m.addEvent (juce::MidiMessage::noteOn (1, note, 0.9f), 0); return run (m, 8); };
        const float before = key (72);
        p.setKeyboardMode (true);
        bool everywhere = true;
        for (int note = 24; note <= 108; note += 7) everywhere = everywhere && key (note) > 0.05f;
        silence();
        p.playPad (1);
        const bool button = run ({}, 8) > 0.05f;
        const juce::TemporaryFile file (PsrProcessor::patchExtension);
        PsrProcessor q (id);
        const bool saved = p.savePatch (file.getFile()) && q.loadPatch (file.getFile()) && q.keyboardMode();
        q.loadPatch (instrument.factory.front());
        check (before == 0.0f && everywhere && button && saved && ! q.keyboardMode(), "Keyboard Mode plays the kit on every key, and is part of the kit");
        silence();
    }

    // Building a kit: from nothing, adding, removing, putting back.
    if (instrument.pads > 0)
    {
        p.newKit();
        const auto hit = [&] (int note) { silence(); juce::MidiBuffer m; m.addEvent (juce::MidiMessage::noteOn (10, note, 0.9f), 0); return run (m, 8); };
        const auto named = [&] (const char* name) -> const Sound& { return *std::find_if (instrument.sounds.begin(), instrument.sounds.end(), [&] (auto& s) { return s.name == name; }); };
        check (p.padsInKit() == 0 && p.patchName() == "Untitled Kit" && ! p.patchEdited() && hit (36) == 0.0f, "a new kit is empty and silent");
        const int kick = p.addPad (named ("Toy Kick")), second = p.addPad (named ("Fat Kick")), hat = p.addPad (named ("Toy Open Hat")), cymbal = p.addPad (named ("FM Cymbal"));
        const auto note = [&] (int pad) { return juce::roundToInt (p.padValue (pad, "note")); };
        check (kick == 0 && note (kick) == 36 && note (second) == 35 && note (hat) == 46 && note (cymbal) == 49 && p.padsInKit() == 15 && p.patchEdited(), "added instruments get their usual notes");
        check (hit (36) > 0.1f && hit (46) > 0.05f, "and play");
        p.removePad (second);
        check (p.padsInKit() == 13 && hit (35) == 0.0f && hit (36) > 0.1f, "a removed instrument stops playing, the others don't");
        const juce::TemporaryFile file (PsrProcessor::patchExtension);
        PsrProcessor q (id);
        check (p.savePatch (file.getFile()) && q.loadPatch (file.getFile()) && q.padsInKit() == 13 && q.soundName (hat) == "Toy Open Hat", "the kit saves and loads with just its instruments");
        check (p.restorePad() == second && p.soundName (second) == "Fat Kick" && hit (35) > 0.1f, "the last one removed can be put back");
        juce::Array<int> notesUsed;
        while (p.addPad (named ("Rim")) >= 0) {}
        for (int pad = 0; pad < instrument.pads; ++pad) notesUsed.addIfNotAlreadyThere (note (pad));
        check (p.padsInKit() == (1 << instrument.pads) - 1 && notesUsed.size() == instrument.pads, "a full kit has 16 instruments, each on its own note");

        std::unique_ptr<juce::AudioProcessorEditor> view (p.createEditor());
        const auto shoot = [&] (const char* name)
        {
            if (! output.isDirectory()) return;
            const auto png = output.getChildFile (name);
            png.deleteFile();
            juce::FileOutputStream stream (png);
            juce::PNGImageFormat().writeImageToStream (view->createComponentSnapshot (view->getLocalBounds(), true, 1.6f), stream);
        };
        shoot ("Drum-Designer-16.png");
        p.newKit();
        view.reset (p.createEditor());
        shoot ("Drum-Designer-empty.png");
        p.addPad (named ("Toy Kick")); p.addPad (named ("Toy Snare")); p.addPad (named ("Toy Closed Hat"));
        view.reset (p.createEditor());
        shoot ("Drum-Designer-3.png");

        const std::function<juce::Button* (juce::Component&, const juce::String&)> button = [&] (juce::Component& c, const juce::String& text) -> juce::Button*
        {
            if (auto* b = dynamic_cast<juce::Button*> (&c); b != nullptr && b->getButtonText() == text) return b;
            for (auto* child : c.getChildren()) if (auto* b = button (*child, text)) return b;
            return nullptr;
        };
        const auto question = [] { for (int i = 0; i < juce::ModalComponentManager::getInstance()->getNumModalComponents(); ++i) if (auto* w = dynamic_cast<juce::AlertWindow*> (juce::ModalComponentManager::getInstance()->getModalComponent (i))) return w; return (juce::AlertWindow*) nullptr; };
        {
            // All Pads: opens beneath without giving up the selected pad, and stays open while others are selected.
            const std::function<juce::Button* (juce::Component&, const juce::String&)> titled = [&] (juce::Component& c, const juce::String& title) -> juce::Button*
            {
                if (auto* b = dynamic_cast<juce::Button*> (&c); b != nullptr && b->getTitle() == title) return b;
                for (auto* child : c.getChildren()) if (auto* b = titled (*child, title)) return b;
                return nullptr;
            };
            const int before = p.selected;
            titled (*view, "Edit ALL PADS")->onClick();
            const bool opened = p.editing && p.editingAll && p.selected == before && p.inKit (p.selected);
            titled (*view, "C1, Toy Kick")->onClick();
            const bool stayed = p.editingAll && p.selected == 0;
            shoot ("Drum-Designer-all-pads.png");
            titled (*view, "Edit PAD 1")->onClick();
            const bool moved = p.editing && ! p.editingAll && p.selected == 0;
            titled (*view, "Edit PAD 1")->onClick();
            check (opened && stayed && moved && ! p.editing, "All Pads opens beside the selected pad and stays open while others are picked");

            // Kits saved before All Pads existed.
            set ("all_drive", 20.0f); set ("all_overflow", 1.0f);
            const juce::TemporaryFile old (PsrProcessor::patchExtension);
            p.savePatch (old.getFile());
            auto xml = juce::parseXML (old.getFile());
            for (auto& d : instrument.params) if (d.since == 4) xml->removeChildElement (xml->getChildByAttribute ("id", d.id), true);
            xml->writeTo (old.getFile());
            PsrProcessor q2 (id);
            q2.loadPatch (*std::find_if (instrument.factory.begin(), instrument.factory.end(), [] (auto& f) { return f.name == "Alias: Driven Together"; }));
            const bool driven = q2.state.getRawParameterValue ("all_drive")->load() > 1.0f;
            check (driven && q2.loadPatch (old.getFile()) && q2.state.getRawParameterValue ("all_drive")->load() == 0.0f && q2.state.getRawParameterValue ("all_overflow")->load() == 0.0f, "older kits load with All Pads neutral");
            p.selected = 0;
            view.reset (p.createEditor());
        }
        {
            const std::function<juce::Button* (juce::Component&, const juce::String&)> titled = [&] (juce::Component& c, const juce::String& title) -> juce::Button*
            {
                if (auto* b = dynamic_cast<juce::Button*> (&c); b != nullptr && b->getTitle() == title) return b;
                for (auto* child : c.getChildren()) if (auto* b = titled (*child, title)) return b;
                return nullptr;
            };
            titled (*view, "Remove PAD 2")->onClick();
            check (p.padsInKit() == 5 && p.selected == 0 && p.restorePad() == 1 && p.padsInKit() == 7, "a pad's bin removes that pad and leaves the selected one alone");
            view.reset (p.createEditor());
        }
        button (*view, "Remove")->onClick();
        check (p.padsInKit() == 6 && p.inKit (p.selected), "Remove takes out the selected instrument and selects another");
        button (*view, "Remove")->onClick(); button (*view, "Remove")->onClick();
        check (p.padsInKit() == 0 && ! button (*view, "Remove")->isEnabled() && button (*view, "Add Instrument...")->isEnabled(), "an emptied kit can only be added to");
        p.loadPatch (instrument.factory.front());
        button (*view, "New Kit")->onClick();
        juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
        check (p.padsInKit() == 0 && question() == nullptr, "New Kit starts at once when nothing would be lost");
        p.addPad (named ("Toy Kick"));
        for (int answer : { 0, 1 })
        {
            button (*view, "New Kit")->onClick();
            for (int wait = 0; wait < 60 && question() == nullptr; ++wait) juce::MessageManager::getInstance()->runDispatchLoopUntil (50);     // it opens on a later turn
            auto* w = question();
            const bool asked = w != nullptr && p.padsInKit() == 1;
            if (w != nullptr) w->exitModalState (answer);
            juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
            check (asked && p.padsInKit() == (answer ? 0 : 1), answer ? "and does so when told to" : "asks before dropping unsaved changes, and keeps them on Cancel");
        }
    }

    // Groups: pads played, tuned and processed as one.
    if (instrument.groups > 0)
    {
        const auto named = [&] (const char* name) -> const Sound& { return *std::find_if (instrument.sounds.begin(), instrument.sounds.end(), [&] (auto& s) { return s.name == name; }); };
        // What one note sounds like in a fresh copy of the kit, so that nothing rings on or runs free.
        const auto hear = [&] (int note, int blocks = 30)
        {
            juce::MemoryBlock now;
            p.getStateInformation (now);
            PsrProcessor fresh (id);
            fresh.setStateInformation (now.getData(), (int) now.getSize());
            fresh.prepareToPlay (48000, 512);
            std::vector<float> sound;
            juce::AudioBuffer<float> block (2, 512);
            juce::MidiBuffer midi;
            midi.addEvent (juce::MidiMessage::noteOn (10, note, 0.9f), 0);
            for (int i = 0; i < blocks; ++i) { fresh.processBlock (block, midi); midi.clear(); sound.insert (sound.end(), block.getReadPointer (0), block.getReadPointer (0) + 512); }
            return sound;
        };
        const auto peak = [] (const std::vector<float>& x) { float top = 0; for (float v : x) top = juce::jmax (top, std::abs (v)); return top; };
        const auto crossings = [] (const std::vector<float>& x) { int n = 0; for (size_t i = 4801; i < x.size(); ++i) n += x[i - 1] < 0 && x[i] >= 0; return n; };
        p.newKit();
        set ("kitRepeat", 0);
        const int kick = p.addPad (named ("Toy Kick")), clap = p.addPad (named ("Hand Clap")), second = p.addPad (named ("Toy Clap")), boom = p.addPad (named ("FM Boom"));
        const auto note = [&] (int pad) { return juce::roundToInt (p.padValue (pad, "note")); };
        const auto kickBefore = hear (note (kick)), clapBefore = hear (note (clap));
        const int own = note (second);
        p.setGroup (clap, 0); p.setGroup (second, 0);
        const auto together = hear (note (clap));
        check (juce::roundToInt (p.state.getRawParameterValue ("g1_note")->load()) == note (clap) && p.padsIn (0) == ((1 << clap) | (1 << second)) && peak (together) > 0.05f && together != clapBefore
               && (own == note (clap) || peak (hear (own)) == 0.0f), "grouped pads play together on the group's note, and no longer on their own");
        set ("g1_tune", 12);
        const auto tuned = hear (note (clap));
        set ("g1_tune", 0); set ("g1_overflow", 1); set ("g1_drive", 30);
        const auto driven = hear (note (clap));
        check (tuned != together && driven != together && hear (note (kick)) == kickBefore, "a group's Tune and effects change the group and leave the other pads alone");
        set ("g1_drive", 0); set ("g1_overflow", 0); set ("g1_level", -48);
        check (peak (hear (note (clap))) < peak (together) * 0.05f, "a group's Level sets its loudness");
        set ("g1_level", 0);

        // One group on the keys.
        p.setGroup (boom, 1);
        set ("g2_note", 60); set ("p4_sweep", 0);
        p.setKeyboardMode (true); p.setKeyboardPlays (1);
        const int low = crossings (hear (60)), high = crossings (hear (72));
        check (low > 5 && std::abs (high - 2 * low) <= 2 && peak (hear (note (kick))) > 0.001f, "Keyboard Mode plays one group in tune: " + juce::String (low) + " and " + juce::String (high) + " cycles an octave apart");
        p.removePad (boom);
        check (p.keyboardPlays() == -1, "when its last pad goes, the keyboard is back to the whole kit");
        p.restorePad(); p.setKeyboardPlays (0);
        const auto clapOnly = hear (60);
        p.setKeyboardPlays (1);
        check (clapOnly != hear (60) && peak (clapOnly) > 0.01f, "and the chosen group is the one that plays");
        // Both of them, each with half the octaves.
        p.setKeyboardPlays (p.splitGroups());
        const auto zones = p.keyZones();
        const int lower = crossings (hear (84)), upper = crossings (hear (96));
        check (zones.size() == 2 && zones[0].first == 0 && zones[0].last == 59 && zones[1].first == 60 && zones[1].last == 127 && zones[1].root == 84
               && std::abs (lower - low) <= 1 && std::abs (upper - 2 * lower) <= 2 && hear (59) != hear (60) && peak (hear (24)) > 0.01f, "Split Groups gives each group its own octaves, as tuned in the middle of them");
        bool whole = true;
        for (int count = 1; count <= 4; ++count)
            for (int n = 0, next = 0; n < count; ++n)
            {
                const auto z = psr::DrumDesigner::zoneOf (n, count);
                whole = whole && z.first == next && z.root >= z.first && z.root <= z.last && (n < count - 1 || z.last == 127);
                next = z.last + 1;
            }
        check (whole, "the split has no gaps, for one to four groups");
        p.setKeyboardMode (false); p.setKeyboardPlays (-1);
        set ("g2_across", 1); set ("g2_low", 60); set ("g2_high", 84);
        const int from = crossings (hear (60)), to = crossings (hear (72));
        check (from > 5 && std::abs (to - 2 * from) <= 2 && hear (note (kick)) == kickBefore && p.state.getRawParameterValue ("kitRepeat")->load() < 0.5f, "Across Keys plays a group at the key's pitch, beside the drums");

        // Repeat Kit: the drums from any octave, where no group is in the way.
        set ("kitRepeat", 1);
        const bool repeats = hear (note (kick) - 12 * 2) == kickBefore;
        set ("kitRepeat", 0);
        check (repeats && peak (hear (note (kick) - 12 * 2)) == 0.0f, "Repeat Kit plays the kit from other octaves, and can be turned off");
        set ("kitRepeat", 1);

        // Names, and groups as files.
        p.setGroupName (0, "Big Clap");
        set ("g1_drive", 12);
        const juce::TemporaryFile kitFile (PsrProcessor::patchExtension), groupFile (PsrProcessor::groupExtension);
        PsrProcessor a (id), b (id), c (id);
        juce::MemoryBlock memory;
        p.getStateInformation (memory);
        b.setStateInformation (memory.getData(), (int) memory.getSize());
        check (p.savePatch (kitFile.getFile()) && a.loadPatch (kitFile.getFile()) && a.groupName (0) == "Big Clap" && a.groupName (1) == "Group B" && a.padsIn (0) == p.padsIn (0) && b.groupName (0) == "Big Clap", "groups and their names are saved with the kit and with the song");
        int group = -1;
        c.newKit();
        c.addPad (named ("Toy Kick"));
        const auto problem = p.saveGroup (0, groupFile.getFile()) ? c.loadGroup (groupFile.getFile(), group) : juce::String ("not saved");
        check (problem.isEmpty() && group == 0 && c.padsIn (0) == 6 && c.soundName (1) == "Hand Clap" && c.soundName (2) == "Toy Clap" && std::abs (c.state.getRawParameterValue ("g1_drive")->load() - 12.0f) < 0.01f
               && c.groupName (0) == groupFile.getFile().getFileNameWithoutExtension(), "a saved group can be added to another kit" + (problem.isEmpty() ? juce::String() : ": " + problem));
        while (c.addPad (named ("Rim")) >= 0) {}
        check (c.loadGroup (groupFile.getFile(), group).isNotEmpty() && c.padsIn (1) == 0, "but not when there is no room");
        p.ungroup (0);
        check (p.padsIn (0) == 0 && hear (note (clap)) == clapBefore, "ungrouped pads are as they were");
        silence();
    }

    // The graph of LFO 1 is as tall as its amount.
    for (auto& column : instrument.columns) for (auto& row : column.advanced) for (auto& panel : row)
    {
        const juce::String pre = instrument.pads > 0 ? "p1_" : "";
        if (! panel.graph || ! panel.ids.contains (pre + "lfoFilter")) continue;
        PsrProcessor fresh (id);
        const auto put = [&] (const juce::String& param, float v) { auto* x = fresh.state.getParameter (pre + param); x->setValueNotifyingHost (x->convertTo0to1 (v)); };
        const auto height = [&] { float low = 1, high = 0; for (auto& q : panel.graph ([&] (const juce::String& param) { return fresh.state.getRawParameterValue (param)->load(); }).curve.points) { low = juce::jmin (low, q.level); high = juce::jmax (high, q.level); } return high - low; };
        if (instrument.indexOf (pre + "lfoPitch") >= 0) put ("lfoPitch", 0);
        put ("lfoFilter", 0); put ("lfoDelay", 0); put ("lfoAttack", 0); put ("lfoAmp", 0.25f);
        const float quarter = height();
        put ("lfoAmp", 1);
        const float full = height();
        put ("lfoAmount", 0.5f);
        const float halved = height();
        check (std::abs (quarter - 0.25f) < 0.03f && full > 0.95f && std::abs (halved - 0.5f) < 0.03f, "LFO 1's graph is as tall as its amount: " + juce::String (quarter, 2) + " and " + juce::String (full, 2));
    }

    // LFO 1's Amount scales all that it does, and starts at 100 %.
    for (const juce::String pre : { juce::String (instrument.pads > 0 ? "p1_" : ""), juce::String (instrument.pads > 0 ? "all_" : ""), juce::String (instrument.groups > 0 ? "g1_" : "") })
    {
        const auto hear = [&] (float amount, float depth)
        {
            PsrProcessor fresh (id);
            if (instrument.pads > 0) { fresh.newKit(); fresh.addPad (*std::find_if (instrument.sounds.begin(), instrument.sounds.end(), [] (auto& s) { return s.name == "FM Boom"; })); fresh.setGroup (0, 0); }
            fresh.prepareToPlay (48000, 512);
            const auto put = [&] (const juce::String& param, float v) { auto* x = fresh.state.getParameter (pre + param); x->setValueNotifyingHost (x->convertTo0to1 (v)); };
            put ("lfoRate", 9); put ("lfoDelay", 0); put ("lfoAttack", 0); put ("lfoAmp", depth); put ("lfoFilter", 0);
            if (instrument.indexOf (pre + "lfoPitch") >= 0) put ("lfoPitch", depth * 4);
            if (amount >= 0.0f) put ("lfoAmount", amount);
            std::vector<float> sound;
            juce::AudioBuffer<float> block (2, 512);
            juce::MidiBuffer midi;
            midi.addEvent (juce::MidiMessage::noteOn (instrument.isDrums ? 10 : 1, instrument.isDrums ? 36 : 60, 0.9f), 0);
            for (int b = 0; b < 30; ++b) { fresh.processBlock (block, midi); midi.clear(); sound.insert (sound.end(), block.getReadPointer (0), block.getReadPointer (0) + 512); }
            return sound;
        };
        const auto apart = [] (const std::vector<float>& a, const std::vector<float>& b) { float most = 0; for (size_t i = 0; i < a.size(); ++i) most = juce::jmax (most, std::abs (a[i] - b[i])); return most; };
        const auto full = hear (-1, 0.8f), none = hear (1, 0), half = hear (1, 0.4f);
        check (apart (full, none) > 0.01f && apart (hear (1, 0.8f), full) == 0.0f && apart (hear (0, 0.8f), none) < 1e-4f && apart (hear (0.5f, 0.8f), half) < 1e-2f * apart (full, none), pre + "LFO 1's Amount scales it: none at 0 %, half at 50 %, as before at 100 %");
        if (instrument.pads == 0) break;
    }

    // Undo: each thing done by hand is one step, and automation is left alone.
    {
        PsrProcessor u (id);
        const auto& params = instrument.params;
        const auto all = [&] { std::vector<float> v; for (auto& d : params) v.push_back (value (u, d)); return v; };
        const auto alike = [&] (const std::vector<float>& a, const std::vector<float>& b) { for (size_t i = 0; i < a.size(); ++i) if (std::abs (a[i] - b[i]) > (params[i].max - params[i].min) * 1e-4f) return false; return true; };
        const auto turn = [&] (size_t i, float to) { auto* x = u.state.getParameter (params[i].id); x->beginChangeGesture(); x->setValueNotifyingHost (to * 0.5f); x->setValueNotifyingHost (to); x->endChangeGesture(); };
        std::vector<size_t> knobs;
        for (size_t i = 0; i < params.size() && knobs.size() < 3; ++i) if (params[i].kind == ParamDef::number) knobs.push_back (i);
        check (u.undoName().isEmpty() && ! u.undo() && ! u.redo(), "there is nothing to undo at first");
        const auto start = all();
        turn (knobs[0], 0.9f);
        const auto one = all();
        turn (knobs[1], 0.8f);
        const auto two = all();
        u.state.getParameter (params[knobs[2]].id)->setValueNotifyingHost (0.77f);          // automation
        const float automated = value (u, params[knobs[2]]);
        const auto with = [&] (std::vector<float> v) { v[knobs[2]] = automated; return v; };
        const bool back = u.undoName() == params[knobs[1]].name && u.undo() && alike (all(), with (one)) && u.undo() && alike (all(), with (start)) && ! u.undo();
        const bool forth = u.redo() && alike (all(), with (one)) && u.redo() && alike (all(), with (two)) && ! u.redo();
        check (back && forth, "knobs are undone and redone one by one, leaving automation as it is");
        u.undo();
        turn (knobs[0], 0.2f);
        check (u.redoName().isEmpty(), "a new edit drops what could be redone");
        for (float to : { 0.3f, 0.4f, 0.5f }) turn (knobs[0], to);
        check (u.undo() && alike (all(), with (one)), "quick turns of one knob, as with the mouse wheel, are one step");
        const auto name = u.patchName();
        const auto before = all();
        const bool wasEdited = u.patchEdited();
        u.loadPatch (instrument.factory.back());
        const auto loaded = all();
        check (u.undo() && u.patchName() == name && alike (all(), before) && u.patchEdited() == wasEdited && u.redo() && u.patchName() == instrument.factory.back().name && alike (all(), loaded) && ! u.patchEdited(), "loading a patch over edits can be undone and redone");
        juce::MemoryBlock memory;
        u.getStateInformation (memory);
        u.setStateInformation (memory.getData(), (int) memory.getSize());
        check (u.undoName().isEmpty(), "a song that loads starts with nothing to undo");

        if (instrument.groups > 0)
        {
            u.loadPatch (instrument.factory.front());
            const auto kit = all();
            const int pads = u.padsInKit();
            u.removePad (1); u.removePad (4); u.removePad (6);
            const bool three = u.undoName() == "Remove " + u.soundName (6) && u.undo() && u.selected == 6 && u.undo() && u.undo() && u.padsInKit() == pads && alike (all(), kit);
            check (three && u.removedPad() == -1, "several removed pads can be put back one after the other");
            u.redo();
            check (! u.inKit (1) && u.inKit (4) && u.undo(), "and removed again");
            u.setGroup (0, 0); u.setGroup (1, 0); u.setGroupName (0, "Kicks");
            const auto grouped = all();
            u.ungroup (0);
            const bool regrouped = u.undoName() == "Ungroup Kicks" && u.undo() && u.groupName (0) == "Kicks" && u.padsIn (0) == 3 && alike (all(), grouped);
            const bool unnamed = u.undo() && u.groupName (0) == "Group A" && u.undo() && u.undo() && u.padsIn (0) == 0 && alike (all(), kit);
            check (regrouped && unnamed, "grouping, naming and ungrouping can be undone");
            const auto sound = u.soundName (2);
            u.loadSound (2, instrument.sounds.back());
            check (u.undo() && u.soundName (2) == sound && ! u.soundEdited (2) && alike (all(), kit), "so can choosing another sound");
            const auto added = [&] { u.newKit(); return u.undo() && u.padsInKit() == pads && alike (all(), kit); };
            check (added(), "and New Kit");
        }
    }

    // Patches and host state round-trip.
    juce::Random random (42);
    for (auto& d : instrument.params) p.state.getParameter (d.id)->setValueNotifyingHost (random.nextFloat());
    check (p.patchEdited(), "edits are noticed");
    const juce::TemporaryFile temp (PsrProcessor::patchExtension);
    check (p.savePatch (temp.getFile()) && ! p.patchEdited(), "patch saves");
    juce::MemoryBlock saved;
    p.getStateInformation (saved);
    const auto same = [&] (PsrProcessor& a)
    {
        for (auto& d : instrument.params) if (std::abs (value (p, d) - value (a, d)) > (d.max - d.min) * 1e-3f) { std::cout << "      " << d.id << std::endl; return false; }
        for (int pad = 0; pad < instrument.pads; ++pad) if (a.soundName (pad) != p.soundName (pad)) return false;
        return a.patchName() == p.patchName();
    };
    PsrProcessor fromPatch (id), fromState (id), other (id == InstrumentId::ym2413 ? InstrumentId::ym3806 : InstrumentId::ym2413);
    check (fromPatch.loadPatch (temp.getFile()) && same (fromPatch), "patch loads back identically");
    fromState.setStateInformation (saved.getData(), (int) saved.getSize());
    check (same (fromState) && ! fromState.patchEdited(), "host state restores identically");
    check (! other.loadPatch (temp.getFile()), "another instrument refuses the patch");

    p.loadPatch (instrument.factory.front());
    if (output.isDirectory())
    {
        const auto base = output.getChildFile (instrument.name.replaceCharacter (' ', '-')).getFullPathName();
        writeWav (base + "-all-patches.wav", instrument.pads > 0 ? kitTape : tape);
        if (instrument.pads > 0) writeWav (base + "-all-sounds.wav", tape);
    }

    // The editor: closed, then with each Edit panel open (for kits, one pad per engine).
    if (instrument.pads > 0) for (int engine = 1; engine < 3; ++engine) set (Instrument::padPrefix (engine) + "engine", (float) engine);
    std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
    const std::function<juce::Button* (juce::Component&, const juce::String&)> find = [&] (juce::Component& c, const juce::String& title) -> juce::Button*
    {
        if (auto* b = dynamic_cast<juce::Button*> (&c); b != nullptr && b->getTitle() == title) return b;
        for (auto* child : c.getChildren()) if (auto* b = find (*child, title)) return b;
        return nullptr;
    };
    const std::function<void (juce::Component&, juce::Array<juce::Slider*>&)> collect = [&] (juce::Component& c, juce::Array<juce::Slider*>& found)
    {
        if (auto* s = dynamic_cast<juce::Slider*> (&c)) found.add (s);
        for (auto* child : c.getChildren()) collect (*child, found);
    };
    const auto knobs = [&] { juce::Array<juce::Slider*> found; collect (*editor, found); return found; };
    const auto snapshot = [&] (const juce::String& suffix)
    {
        if (! output.isDirectory()) return;
        const auto png = output.getChildFile (instrument.name.replaceCharacter (' ', '-') + suffix + ".png");
        png.deleteFile();
        juce::FileOutputStream stream (png);
        juce::PNGImageFormat().writeImageToStream (editor->createComponentSnapshot (editor->getLocalBounds(), true, 1.6f), stream);
    };

    const int closedKnobs = knobs().size(), closedHeight = editor->getHeight(), width = editor->getWidth();
    check (closedKnobs > 0 && closedHeight > 0, "editor opens at " + juce::String (width) + " x " + juce::String (closedHeight) + " with " + juce::String (closedKnobs) + " knobs");
    snapshot ({});

    const auto tipsOk = [&] (juce::Slider* k)
    {
        const auto text = k->getTextFromValue (k->getValue());
        return text.isNotEmpty() && dynamic_cast<juce::TooltipClient*> (k)->getTooltip().startsWith (k->getTitle() + ": " + text);
    };
    bool valuesShown = true;
    const auto mainKnobs = knobs();
    for (auto* k : mainKnobs) valuesShown = valuesShown && k->getTextBoxPosition() == juce::Slider::TextBoxBelow && tipsOk (k);
    check (valuesShown, "main knobs show their values");

    bool hidden = true;
    bool opens = true, graphsOk = true;
    int graphs = 0;
    for (size_t i = 0; i < instrument.columns.size(); ++i)
    {
        const auto& column = instrument.columns[i];
        if (((int) i < instrument.pads && ! p.inKit ((int) i)) || (instrument.pads > 0 && (int) i > instrument.pads)) continue;     // groups have their own check
        auto* edit = find (*editor, "Edit " + column.title);
        if (column.advanced.empty()) { opens = opens && edit == nullptr; continue; }
        if (edit == nullptr) { opens = false; continue; }
        edit->onClick();
        for (auto* k : knobs()) if (! mainKnobs.contains (k)) hidden = hidden && k->getTextBoxPosition() == juce::Slider::NoTextBox && tipsOk (k);
        const bool grew = knobs().size() > closedKnobs && editor->getHeight() * width > closedHeight * editor->getWidth() && edit->getToggleState();
        for (auto& row : column.advanced) for (auto& panel : row)           // each envelope on show has its graph
        {
            if (! panel.graph || (panel.when && ! panel.when ([&] (const juce::String& param) { return p.state.getRawParameterValue (param)->load(); })) || (panel.lfo >= 0 && ! p.hasLfo (panel.lfo)) || (panel.engine >= 0 && panel.engine != juce::roundToInt (p.padValue ((int) i, "engine")))) continue;
            const std::function<juce::Component* (juce::Component&)> graph = [&] (juce::Component& c) -> juce::Component*
            {
                if (c.getTitle() == panel.title + " graph") return &c;
                for (auto* child : c.getChildren()) if (auto* found = graph (*child)) return found;
                return nullptr;
            };
            auto* g = graph (*editor);
            ++graphs;
            if (g == nullptr || g->getWidth() < 80 || g->getHeight() < 40) { std::cout << "      no graph: " << column.title << " " << panel.title << std::endl; graphsOk = false; }
        }
        if (! grew) std::cout << "      " << column.title << std::endl;
        opens = opens && grew;
        if (instrument.pads == 0 || i < 3 || (int) i >= instrument.pads) snapshot ("-edit-" + column.title.replaceCharacter (' ', '-'));
        if (output.isDirectory() && column.title == "ALL DRUMS")
        {
            const std::pair<const char*, float> busy[] = { { "lfo2Module", 2 }, { "lfo2Drum", 2 }, { "lfo2DrumTarget", 0 }, { "lfo2Amount", 0.3f }, { "lfo2Rate", 1 }, { "crushRate", 6000 }, { "lfo3Target", 5 }, { "lfo3Rate", 2 }, { "lfo3AliasOneWay", 0 } };
            for (auto& [param, v] : busy) set (param, v);
            run (beat (0), 8);
            juce::MessageManager::getInstance()->runDispatchLoopUntil (300);
            snapshot ("-drum-lfos");
            for (auto& [param, v] : busy) set (param, instrument.params[(size_t) instrument.indexOf (param)].initial);
        }
        if (output.isDirectory() && column.title == "MASTER")   // and with the LFOs at work
        {
            const std::pair<const char*, float> busy[] = { { "lfo2Target", 5 }, { "lfo2Rate", 0.5f }, { "lfo2Amount", 0.8f }, { "lfo2Delay", 500 }, { "lfo2Attack", 1000 }, { "mixEnv", 1 }, { "mixSustain", 0.5f }, { "lfo3Target", 6 }, { "lfo3Rate", 5 }, { "lfo3Shape", 5 }, { "lfo3Amount", 0.6f } };
            std::vector<float> before;
            for (auto& [param, v] : busy) { if (instrument.indexOf (param) < 0) { before.push_back (0); continue; } before.push_back (p.state.getRawParameterValue (param)->load()); set (param, v); }
            run (notes (true), 40);
            for (int click = 0; click < 2; ++click) find (*editor, "Edit MASTER")->onClick();
            run (notes (true), 2);
            juce::MessageManager::getInstance()->runDispatchLoopUntil (60);                     // for the output display
            snapshot ("-lfos");
            if (instrument.indexOf ("lfo2Op") >= 0)             // and on an operator and the pitch
            {
                const std::pair<const char*, float> other[] = { { "lfo2Module", 3 }, { "lfo2Op", 1 }, { "lfo2OpTarget", 0 }, { "lfo3Module", 2 }, { "lfo3Shape", 1 }, { "lfo3Amount", 0.2f } };
                for (auto& [param, v] : other) set (param, v);
                run (notes (true), 2);
                juce::MessageManager::getInstance()->runDispatchLoopUntil (200);
                snapshot ("-modules");
                const int was = p.openLfos;                      // four, two of them on other LFOs and one unfolded by hand
                auto* more = find (*editor, "Add LFO");
                check (more != nullptr, "there is a button for another LFO");
                const std::pair<const char*, float> chain[] = { { "lfo2Amount", 1 }, { "lfo2OneWay", 1 }, { "lfo2Sync", 1 }, { "lfo4Module", 4 }, { "lfo4Lfo", 1 }, { "lfo4LfoTarget", 0 }, { "lfo4Amount", 0.3f }, { "lfo4Rate", 0.3f }, { "lfo5Module", 4 }, { "lfo5LfoTarget", 1 }, { "lfo5Amount", 0.3f }, { "lfo5OneWay", 1 } };
                const auto wait = [] { juce::MessageManager::getInstance()->runDispatchLoopUntil (300); };
                const int height = editor->getHeight();
                if (more != nullptr) { more->onClick(); wait(); if (auto* again = find (*editor, "Add LFO")) again->onClick(); wait(); }
                const bool grew = editor->getHeight() > height || editor->getWidth() < width;
                for (auto& [param, v] : chain) set (param, v);
                run (notes (true), 30);
                wait();
                snapshot ("-more-lfos");
                const auto press = [&] (const char* what) { if (auto* b = find (*editor, what)) { b->onClick(); wait(); return true; } return false; };
                const bool folds = press ("Show LFO 4") && find (*editor, "Remove LFO 4") == nullptr && p.hasLfo (2);
                const bool removes = press ("Remove LFO 5") && ! p.hasLfo (3) && find (*editor, "Show LFO 5") == nullptr && press ("Show LFO 4") && press ("Remove LFO 4") && ! p.hasLfo (2);
                check (grew && folds && removes, "LFOs can be added, folded away and removed");
                p.openLfos = was;
                for (auto& [param, v] : chain) set (param, instrument.params[(size_t) instrument.indexOf (param)].initial);
                for (auto& [param, v] : other) set (param, instrument.params[(size_t) instrument.indexOf (param)].initial);
            }
            if (instrument.indexOf ("algorithm") >= 0)          // every algorithm's diagram, in one picture
            {
                juce::Image sheet (juce::Image::RGB, 8 * 260, 260, true);
                juce::Graphics g (sheet);
                const float was = p.state.getRawParameterValue ("algorithm")->load();
                for (int a = 0; a < 8; ++a)
                {
                    set ("algorithm", (float) a);
                    juce::MessageManager::getInstance()->runDispatchLoopUntil (200);
                    std::function<juce::Component* (juce::Component&)> search = [&] (juce::Component& c) -> juce::Component*
                    { if (c.getTitle() == "Algorithm diagram") return &c; for (auto* child : c.getChildren()) if (auto* hit = search (*child)) return hit; return nullptr; };
                    if (auto* diagram = search (*editor)) g.drawImageAt (diagram->createComponentSnapshot (diagram->getLocalBounds(), true, 2.4f), a * 260, 0);
                }
                set ("algorithm", was);
                const auto png = output.getChildFile ("PSR-YM3806-algorithms.png");
                png.deleteFile();
                juce::FileOutputStream stream (png);
                juce::PNGImageFormat().writeImageToStream (sheet, stream);
            }
            for (size_t n = 0; n < before.size(); ++n) if (instrument.indexOf (busy[n].first) >= 0) set (busy[n].first, before[n]);
        }
    }
    check (graphsOk && graphs > 0, juce::String (graphs) + " envelope graphs are shown");
    check (hidden, "advanced knobs show theirs in the tooltip");
    check (opens, "every Edit button opens its own controls");
    if (auto* last = find (*editor, "Edit " + instrument.columns[(size_t) p.editedColumn()].title)) last->onClick();
    check (knobs().size() == closedKnobs && std::abs (editor->getHeight() - closedHeight) <= 1 && std::abs (editor->getWidth() - width) <= 1, "and closes them again, restoring the window size");

    if (instrument.pads > 0)                                    // only what the chosen engine uses, and the LFO buttons
    {
        const auto wait = [] { juce::MessageManager::getInstance()->runDispatchLoopUntil (300); };
        const std::function<bool (juce::Component&, const juce::String&)> visible = [&] (juce::Component& c, const juce::String& title)
        {
            if (&c != editor.get() && ! c.isVisible()) return false;
            if (c.getTitle() == title) return true;
            for (auto* child : c.getChildren()) if (visible (*child, title)) return true;
            return false;
        };
        const auto press = [&] (const juce::String& what) { if (auto* b = find (*editor, what)) { b->onClick(); wait(); return true; } return false; };
        press ("Edit PAD 1");
        bool right = true;
        for (int engine = 0; engine < 3; ++engine)
            for (int type : { 0, 1 })
            {
                set ("p1_engine", (float) engine); set ("p1_fmType", (float) type);
                wait(); wait();
                const bool good = visible (*editor, "P1 Click") == (engine == 0) && visible (*editor, "P1 FM Decay") == (engine == 1) && visible (*editor, "P1 Mod Decay") == (engine == 1 && type == 0)
                               && visible (*editor, "P1 Digital DAC Bits") == (engine == 2) && visible (*editor, "P1 Chip Clock") == (engine != 0) && visible (*editor, "P1 Crush Mix");
                if (! good) std::cout << "      engine " << engine << " type " << type << std::endl;
                right = right && good;
            }
        check (right, "Edit shows only the controls of the chosen engine");
        set ("p1_engine", 0); set ("p1_fmType", 0);
        for (const juce::String column : { "PAD 1", "ALL PADS" })
        {
            if (column != "PAD 1") press ("Edit " + column);
            const juce::String pre = column == "PAD 1" ? "p1_" : "all_";
            const int height = editor->getHeight() * 1000 / editor->getWidth();
            bool good = press ("Add LFO") && press ("Add LFO") && p.hasLfo (1) && editor->getHeight() * 1000 / editor->getWidth() > height;
            const std::pair<const char*, float> busy[] = { { "filterType", 1 }, { "lfoFilter", 2 }, { "crushRate", 6000 }, { "mixEnv", 1 }, { "mixDecay", 200 }, { "lfo2Module", pre == "p1_" ? 3.0f : 1.0f }, { "lfo2Amount", 0.5f }, { "lfo3Target", 3 }, { "lfo3Shape", 5 }, { "lfo3Amount", 0.5f } };
            for (auto& [param, v] : busy) set (pre + param, v);
            p.playPad (0);
            run ({}, 8);
            wait();
            snapshot ("-modulation-" + column.replaceCharacter (' ', '-'));
            good = good && press ("Show LFO 2") && find (*editor, "Remove LFO 2") == nullptr && p.hasLfo (0) && press ("Show LFO 2") && press ("Remove LFO 3") && ! p.hasLfo (1) && press ("Remove LFO 2") && ! p.hasLfo (0);
            check (good, column + ": LFOs can be added, folded away and removed");
            for (auto& [param, v] : busy) set (pre + param, instrument.params[(size_t) instrument.indexOf (pre + param)].initial);
        }
        press ("Edit ALL PADS");
        for (auto& f : instrument.factory) if (f.name == "Keys: Layered Clap") p.loadPatch (f);
        wait();
        const auto proportion = [&] { return editor->getHeight() * 1000 / editor->getWidth(); };
        const int tall = proportion();
        const bool shown = visible (*editor, "Root Note") && visible (*editor, "Filter Follow") && find (*editor, "Keyboard Mode")->getToggleState();
        press ("Edit PAD 1");
        const bool needless = visible (*editor, "P1 Note") || visible (*editor, "P1 Choke Group") || ! visible (*editor, "P1 Pan") || ! visible (*editor, "P1 Amp Release");
        run (notes (true), 2);
        snapshot ("-keyboard");
        press ("Edit PAD 1");
        press ("Keyboard Mode");
        const bool gone = ! p.keyboardMode() && ! visible (*editor, "Root Note") && proportion() < tall;
        press ("Edit PAD 1"); wait();
        const bool back = visible (*editor, "P1 Note");
        press ("Edit PAD 1");
        check (shown && ! needless && gone && back, "Keyboard Mode shows the keys and their settings, and hides each pad's note");
        p.loadPatch (instrument.factory.front());
        wait();
    }

    {
        PsrProcessor& q = p;                                    // the buttons and shortcuts
        size_t i = 0;
        while (instrument.params[i].kind != ParamDef::number) ++i;
        auto* x = q.state.getParameter (instrument.params[i].id);
        const float was = x->getValue(), to = was > 0.5f ? 0.1f : 0.9f;
        x->beginChangeGesture(); x->setValueNotifyingHost (to); x->endChangeGesture();
        juce::MessageManager::getInstance()->runDispatchLoopUntil (300);
        auto* back = find (*editor, "Undo");
        auto* forth = find (*editor, "Redo");
        const auto at = [&] (float v) { return std::abs (x->getValue() - v) < 1e-4f; };
        const bool ready = back->isEnabled() && ! forth->isEnabled();
        back->onClick();
        const bool undone = at (was) && forth->isEnabled();
        forth->onClick();
        const bool redone = at (to);
        const bool keys = editor->keyPressed ({ 'z', juce::ModifierKeys::commandModifier, 0 }) && at (was)
                       && editor->keyPressed ({ 'z', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier, 0 }) && at (to) && q.undo();
        check (ready && undone && redone && keys, "Undo and Redo work from their buttons and the keyboard");
    }

    // Typing plays notes, whatever has the focus in the window, and in both of a kit's modes.
    for (const bool keys : { false, true })
    {
        if (keys && instrument.groups == 0) continue;
        if (keys) p.setKeyboardMode (true);
        silence();
        const juce::KeyPress z ('z'), digit ('1'), save ('s', juce::ModifierKeys::commandModifier, 0);
        const bool others = ! editor->keyPressed (digit) && ! editor->keyPressed (save);
        const bool played = editor->keyPressed (z) && run ({}, 8) > 0.01f;
        const int note = instrument.isDrums && ! keys ? 36 : 48, channel = instrument.isDrums ? 10 : 1;
        const bool held = p.keyboard.isNoteOn (channel, note);
        editor->keyStateChanged (false);
        check (others && played && held && ! p.keyboard.isNoteOn (channel, note), juce::String ("typed notes play and stop") + (keys ? " in Keyboard Mode" : ""));
        if (keys) p.setKeyboardMode (false);
    }

    if (instrument.groups > 0)                                  // the group columns and selector
    {
        const auto wait = [] { juce::MessageManager::getInstance()->runDispatchLoopUntil (300); };
        const auto press = [&] (const juce::String& what) { if (auto* b = find (*editor, what); b != nullptr && b->isVisible()) { b->onClick(); wait(); return true; } return false; };
        const std::function<juce::Button* (juce::Component&, const juce::String&)> reading = [&] (juce::Component& c, const juce::String& text) -> juce::Button*
        {
            if (auto* b = dynamic_cast<juce::Button*> (&c); b != nullptr && b->isVisible() && b->getButtonText() == text) return b;
            for (auto* child : c.getChildren()) if (auto* b = reading (*child, text)) return b;
            return nullptr;
        };
        for (auto& f : instrument.factory) if (f.name == "Groups: Clap and Bass") p.loadPatch (f);
        wait();
        snapshot ("-groups");
        const bool edits = press ("Edit Big Clap") && p.editedGroup == 0 && p.groupSelected && reading (*editor, "Save Group...") != nullptr;
        press ("Add LFO");
        const bool lfo = p.state.getRawParameterValue ("g1_lfo2On")->load() > 0.5f;
        snapshot ("-group-edit");
        press ("Edit Big Clap");
        check (edits && lfo && ! p.editing, "a group has its own column, Edit and LFOs");
        const bool keyed = press ("Keyboard Mode") && p.keyboardPlays() == 0 && reading (*editor, "Big Clap") != nullptr;
        const bool stepped = press ("Next group") && p.keyboardPlays() == 1 && press ("Next group") && p.keyboardPlays() == p.splitGroups() && press ("Next group") && p.keyboardPlays() == -1 && press ("Previous group") && p.keyboardPlays() == p.splitGroups();
        snapshot ("-group-split");
        const bool tweaked = press ("Edit Big Clap") && p.keyboardPlays() == p.splitGroups() && press ("Edit Big Clap");
        p.setKeyboardPlays (1); wait();
        snapshot ("-group-keyboard");
        press ("Keyboard Mode");
        p.setKeyboardPlays (-1); p.groupSelected = false; p.wholeChosen = false; wait();
        press ("Keyboard Mode");
        const bool splits = p.keyboardPlays() == p.splitGroups();
        press ("Keyboard Mode");
        p.setKeyboardPlays (-1); wait();
        check (tweaked && splits, "Keyboard Mode splits the keys between groups, and editing one keeps the split");
        check (keyed && stepped && ! p.keyboardMode(), "in Keyboard Mode a group selector takes the pad selector's place");
        const auto columns = p.shownColumns().size();
        p.groupSelected = true; p.selectedGroup = 1; wait();
        const bool folds = press ("Hide the pads of Bass") && p.shownColumns().size() == columns - 2 && press ("Show the pads of Bass") && p.shownColumns().size() == columns;
        if (auto* b = reading (*editor, "Ungroup")) b->onClick();
        wait();
        check (folds && p.padsIn (1) == 0 && p.padsIn (0) != 0 && ! p.groupSelected, "a group's pads can be folded away, and ungrouped");
        p.loadPatch (instrument.factory.front());
        for (int pad = 12; pad < 16; ++pad) set (Instrument::padPrefix (pad) + "on", 1);
        for (int pad = 0; pad < 8; ++pad) p.setGroup (pad, pad / 2);
        wait();
        snapshot ("-group-full");
        const std::function<juce::Viewport* (juce::Component&)> pane = [&] (juce::Component& c) -> juce::Viewport*
        { if (auto* v = dynamic_cast<juce::Viewport*> (&c)) return v; for (auto* child : c.getChildren()) if (auto* v = pane (*child)) return v; return nullptr; };
        auto* view = pane (*editor);
        const auto inView = [&] (const juce::String& title) { auto* b = find (*editor, title); return b != nullptr && view->getLocalBounds().contains (view->getLocalArea (b, b->getLocalBounds())); };
        p.groupSelected = false;
        p.selected = 8; wait();
        const bool first = inView ("Edit PAD 9") && ! inView ("Edit PAD 8");
        p.selected = 7; wait();
        const bool last = inView ("Edit PAD 8") && ! inView ("Edit PAD 9");
        snapshot ("-scrolled");
        check (view != nullptr && first && last && view->getViewedComponent()->getWidth() > view->getViewWidth(), "a full kit scrolls, and to the selected pad");
        p.loadPatch (instrument.factory.front());
        p.groupSelected = false;
        wait();
    }

    if (instrument.pads > 0)
    {
        const auto press = [&] (int pad)
        {
            auto* b = find (*editor, juce::MidiMessage::getMidiNoteName (juce::roundToInt (p.padValue (pad, "note")), true, true, 3) + ", " + p.soundName (pad));
            if (b == nullptr) return false;
            b->onClick();
            return p.selected == pad && run ({}, 4) > 0.02f;
        };
        silence();
        check (press (7) && press (2), "a pad's trigger selects and plays it");
    }
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    const auto output = argc > 2 ? juce::File (argv[2]) : juce::File();
    for (int i = 0; i < (int) InstrumentId::count; ++i)
        if (argc < 2 || juce::String (argv[1]).getIntValue() == i) test ((InstrumentId) i, output);
    std::cout << "\n" << failures << " failure(s)" << std::endl;
    return failures == 0 ? 0 : 1;
}
