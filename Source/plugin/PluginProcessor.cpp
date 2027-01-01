#include "PluginProcessor.h"
#include "../dsp/DrumDesigner.h"
#include "PluginEditor.h"

// A whole-number parameter that the host and the knobs turn the other way; its stored value is the chip's own.
struct ReversedParameter : juce::AudioParameterFloat
{
    ReversedParameter (const juce::ParameterID& id, const ParamDef& d)
        : AudioParameterFloat (id, d.name, rangeOf (d), d.initial, juce::AudioParameterFloatAttributes()
              .withStringFromValueFunction ([d] (float v, int) { return d.text (v); })
              .withValueFromStringFunction ([d] (const juce::String& t) { return t.trim().equalsIgnoreCase ("off") ? d.min : d.min + d.max - t.getFloatValue(); })),
          steps ((int) (d.max - d.min) + 1) {}
    int getNumSteps() const override { return steps; }

private:
    static juce::NormalisableRange<float> rangeOf (const ParamDef& d)
    {
        juce::NormalisableRange<float> r (d.min, d.max,
            [] (float lo, float hi, float x) { return hi - x * (hi - lo); },
            [] (float lo, float hi, float v) { return (hi - v) / (hi - lo); },
            [] (float lo, float hi, float v) { return juce::jlimit (lo, hi, std::round (v)); });
        r.interval = 1.0f;
        return r;
    }
    const int steps;
};

static juce::AudioProcessorValueTreeState::ParameterLayout createLayout (const Instrument& instrument)
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    std::vector<std::unique_ptr<juce::AudioProcessorParameterGroup>> groups;        // one submenu per pad in the host
    for (int pad = 0; pad < instrument.pads; ++pad)
        groups.push_back (std::make_unique<juce::AudioProcessorParameterGroup> ("pad" + juce::String (pad + 1), "Pad " + juce::String (pad + 1), " | "));

    const auto keyboardGroup = [&] { groups.push_back (std::make_unique<juce::AudioProcessorParameterGroup> ("keyboard", "Keyboard", " | ")); };
    size_t keyGroup = 0;
    std::vector<size_t> blockGroups;
    for (auto& block : instrument.soundBlocks)                  // what came later goes last
    {
        if (keyGroup == 0 && block.first > instrument.keyFirst) { keyGroup = groups.size(); keyboardGroup(); }
        blockGroups.push_back (groups.size());
        for (int pad = 0; pad <= instrument.pads; ++pad)
        {
            const auto name = pad < instrument.pads ? "Pad " + juce::String (pad + 1) : juce::String ("All Pads");
            groups.push_back (std::make_unique<juce::AudioProcessorParameterGroup> (block.name.toLowerCase() + juce::String (pad + 1), name + " " + block.name, " | "));
        }
    }
    const size_t sections = groups.size();
    for (auto& [name, from] : instrument.sections) groups.push_back (std::make_unique<juce::AudioProcessorParameterGroup> (name.toLowerCase().removeCharacters (" "), name, " | "));
    const auto groupOf = [&] (int index)                        // or groups.size() for none
    {
        int newest = -1;                                        // whichever began last
        size_t found = groups.size();
        for (size_t s = 0; s < instrument.sections.size(); ++s) if (const int first = instrument.sections[s].second; index >= first && first > newest) { newest = first; found = sections + s; }
        if (newest >= 0)
        {
            for (size_t b = 0; b < instrument.soundBlocks.size(); ++b)
                if (const auto& block = instrument.soundBlocks[b]; index >= block.first && block.first > newest) { newest = block.first; found = blockGroups[b] + (size_t) std::min (instrument.pads, (index - block.first) / block.size); }
            return found;
        }
        if (index < instrument.pads * instrument.padStride) return (size_t) (index / instrument.padStride);
        int from = 0;
        size_t group = groups.size();
        if (instrument.keyFirst > 0 && index >= instrument.keyFirst) { from = instrument.keyFirst; group = keyGroup; }
        for (int b = (int) instrument.soundBlocks.size(); --b >= 0;)
            if (const auto& block = instrument.soundBlocks[(size_t) b]; index >= block.first && block.first >= from)
                return blockGroups[(size_t) b] + (size_t) std::min (instrument.pads, (index - block.first) / block.size);
        return group;
    };

    for (size_t index = 0; index < instrument.params.size(); ++index)
    {
        const auto& d = instrument.params[index];
        const size_t pad = groupOf ((int) index);
        const auto add = [&] (std::unique_ptr<juce::RangedAudioParameter> p) { if (pad < groups.size()) groups[pad]->addChild (std::move (p)); else layout.add (std::move (p)); };
        const juce::ParameterID id { d.id, d.since };
        switch (d.kind)
        {
            case ParamDef::integer:
                if (d.reversed) { add (std::make_unique<ReversedParameter> (id, d)); break; }
                add (std::make_unique<juce::AudioParameterInt> (id, d.name, (int) d.min, (int) d.max, (int) d.initial,
                    juce::AudioParameterIntAttributes().withStringFromValueFunction ([d] (int v, int) { return d.text ((float) v); })));
                break;
            case ParamDef::choice:  add (std::make_unique<juce::AudioParameterChoice> (id, d.name, d.choices, (int) d.initial)); break;
            case ParamDef::toggle:  add (std::make_unique<juce::AudioParameterBool> (id, d.name, d.initial > 0.5f)); break;
            case ParamDef::number:
            {
                juce::NormalisableRange<float> range (d.min, d.max);
                range.setSkewForCentre (d.mid);
                add (std::make_unique<juce::AudioParameterFloat> (id, d.name, range, d.initial, juce::AudioParameterFloatAttributes()
                    .withStringFromValueFunction ([d] (float v, int) { return d.text (v); })
                    .withValueFromStringFunction ([d] (const juce::String& t)
                    {
                        if (t.trim().equalsIgnoreCase ("off")) return d.off == ParamDef::atMax ? d.max : d.min;
                        return t.getFloatValue() * (d.percent ? 0.01f : d.unit == " Hz" && t.containsIgnoreCase ("k") ? 1000.0f : 1.0f);
                    })));
                break;
            }
        }
    }
    for (auto& g : groups) layout.add (std::move (g));
    return layout;
}

PsrProcessor::PsrProcessor (InstrumentId id)
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      instrument (createInstrument (id)),
      state (*this, nullptr, "PSR", createLayout (*instrument))
{
    for (auto& d : instrument->params) values.push_back (state.getRawParameterValue (d.id));
    applied.assign (values.size(), std::numeric_limits<float>::quiet_NaN());
    loadPatch (instrument->factory.front());
    done.clear();
    places.resize ((size_t) getParameters().size());
    for (size_t i = 0; i < values.size(); ++i)
    {
        auto* p = state.getParameter (instrument->params[i].id);
        places[(size_t) p->getParameterIndex()] = i;
        p->addListener (this);
    }
}

PsrProcessor::~PsrProcessor() { for (auto* p : getParameters()) p->removeListener (this); }

// ---- Undo -------------------------------------------------------------------------------------
juce::NamedValueSet PsrProcessor::names() const
{
    juce::NamedValueSet set;
    for (int i = 0; i < state.state.getNumProperties(); ++i) { const auto id = state.state.getPropertyName (i); set.set (id, state.state.getProperty (id)); }
    return set;
}

PsrProcessor::Step::Step (PsrProcessor& p, const juce::String& w) : psr (p), what (w)
{
    if (psr.steps++ > 0) return;                                // part of a larger one
    before = psr.currentValues();
    reference = psr.reference;
    soundReference = psr.soundReference;
    names = psr.names();
}

PsrProcessor::Step::~Step()
{
    if (--psr.steps > 0) return;
    Edit edit;
    edit.what = what;
    for (size_t i = 0; i < before.size(); ++i) if (const float v = psr.values[i]->load(); v != before[i]) edit.values.push_back ({ i, before[i], v });
    auto now = psr.names();
    for (auto& n : names) if (! now.contains (n.name)) now.set (n.name, {});
    for (auto& n : now) if (names[n.name] != n.value) edit.names.push_back ({ n.name, names[n.name], n.value });
    if (edit.values.empty() && edit.names.empty()) return;
    if (reference != psr.reference)           { edit.reference[0] = reference;           edit.reference[1] = psr.reference; }
    if (soundReference != psr.soundReference) { edit.soundReference[0] = soundReference; edit.soundReference[1] = psr.soundReference; }
    psr.record (std::move (edit));
}

// A control moved by hand. Automation makes no gestures here.
void PsrProcessor::parameterGestureChanged (int parameter, bool starting)
{
    if (steps > 0 || ! juce::MessageManager::existsAndIsCurrentThread()) return;
    const size_t index = places[(size_t) parameter];
    const float now = values[index]->load();
    const auto at = std::find_if (held.begin(), held.end(), [&] (auto& h) { return h.first == index; });
    if (starting) { if (at == held.end()) held.push_back ({ index, now }); return; }
    if (at == held.end()) return;
    const float before = at->second;
    held.erase (at);
    if (now == before) return;
    const auto& d = instrument->params[index];
    const auto time = juce::Time::getMillisecondCounter();
    const bool turned = d.kind == ParamDef::number || d.kind == ParamDef::integer;
    if (turned && undone.empty() && ! done.empty())             // the clicks of a mouse wheel are one turn
        if (auto& last = done.back(); last.time != 0 && time - last.time < 700 && last.values.front().index == index)
        {
            last.values.front().after = now;
            last.time = time;
            return;
        }
    Edit edit;
    edit.what = d.name;
    edit.values.push_back ({ index, before, now });
    edit.time = time;
    record (std::move (edit));
}

void PsrProcessor::record (Edit edit)
{
    undone.clear();
    done.push_back (std::move (edit));
    if (done.size() > 200) done.erase (done.begin());
}

void PsrProcessor::apply (const Edit& edit, bool back)
{
    const int padsBefore = padsInKit();
    ++steps;                                                    // not a step itself
    for (auto& v : edit.values) setValue (v.index, back ? v.before : v.after);
    for (auto& n : edit.names)
    {
        const auto& to = back ? n.before : n.after;
        if (to.isVoid()) state.state.removeProperty (n.id, nullptr); else state.state.setProperty (n.id, to, nullptr);
    }
    if (const auto& r = edit.reference[back ? 0 : 1]; ! r.empty()) reference = r;
    if (const auto& r = edit.soundReference[back ? 0 : 1]; ! r.empty()) soundReference = r;
    --steps;
    const int there = padsInKit();
    if (removed >= 0 && inKit (removed)) removed = -1;
    for (int pad = instrument->pads; --pad >= 0;)
    {
        if (((there & ~padsBefore) >> pad) & 1) { selected = pad; groupSelected = false; }          // show what came back
        if (edit.values.size() < 4 && (((padsBefore & ~there) >> pad) & 1)) removed = pad;
    }
}

bool PsrProcessor::undo()
{
    if (done.empty() || ! held.empty()) return false;
    apply (done.back(), true);
    done.back().time = 0;
    undone.push_back (std::move (done.back()));
    done.pop_back();
    return true;
}

bool PsrProcessor::redo()
{
    if (undone.empty() || ! held.empty()) return false;
    apply (undone.back(), false);
    done.push_back (std::move (undone.back()));
    undone.pop_back();
    return true;
}

void PsrProcessor::pullParameters()
{
    bool changed = false;
    for (size_t i = 0; i < values.size(); ++i)
    {
        const float v = values[i]->load (std::memory_order_relaxed);
        if (v == applied[i]) continue;
        applied[i] = v;
        instrument->set (i, v);
        changed = true;
    }
    if (changed) instrument->commit();
}

void PsrProcessor::prepareToPlay (double sampleRate, int)
{
    pullParameters();
    pressed = 0;
    instrument->prepare (sampleRate);
    output.rate = sampleRate;
}

bool PsrProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    return layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

void PsrProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    const int total = buffer.getNumSamples();
    keyboard.processNextMidiBuffer (midi, 0, total, true);
    pullParameters();
    if (const int pads = pressed.exchange (0); pads != 0)
        for (int pad = 0; pad <= instrument->pads + instrument->groups; ++pad) if ((pads >> pad) & 1) instrument->play (pad, 0.9f);

    auto* left = buffer.getWritePointer (0);
    auto* right = buffer.getWritePointer (1);
    int position = 0;
    for (const auto event : midi)       // render up to each event, so timing is sample-accurate
    {
        const int at = juce::jlimit (position, total, event.samplePosition);
        instrument->render (left + position, right + position, at - position);
        position = at;
        if (event.numBytes >= 2 && event.data[0] < 0xf0)
            instrument->midi (event.data[0], event.data[1], event.numBytes > 2 ? event.data[2] : (juce::uint8) 0);
    }
    instrument->render (left + position, right + position, total - position);
    output.push (left, right, total);
}

std::vector<float> PsrProcessor::currentValues() const
{
    std::vector<float> v;
    for (auto* x : values) v.push_back (x->load());
    return v;
}

bool PsrProcessor::edited (const std::vector<float>& from, size_t first, size_t count) const
{
    for (size_t i = first; i < first + count; ++i)
    {
        const auto& d = instrument->params[i];
        if (std::abs (values[i]->load() - from[i]) > (d.max - d.min) * 1e-4f) return true;
    }
    return false;
}

bool PsrProcessor::patchEdited() const { return edited (reference, 0, values.size()); }

void PsrProcessor::setValue (size_t i, float value)
{
    auto* p = state.getParameter (instrument->params[i].id);
    const float target = p->convertTo0to1 (value);
    if (std::abs (p->getValue() - target) < 1e-7f) return;
    p->beginChangeGesture();
    p->setValueNotifyingHost (target);
    p->endChangeGesture();
}

void PsrProcessor::loadPatch (const Patch& patch)
{
    const Step step (*this, "Load " + patch.name);
    for (size_t i = 0; i < values.size(); ++i) setValue (i, patch.values[i]);
    reference = soundReference = currentValues();
    for (int pad = 0; pad < instrument->pads; ++pad) nameSound (pad, pad < patch.sounds.size() ? patch.sounds[pad] : juce::String ("Init"));
    for (int g = 0; g < instrument->groups; ++g) setGroupName (g, g < patch.groups.size() ? patch.groups[g] : juce::String());
    state.state.setProperty ("patch", patch.name, nullptr);
    removed = -1;
}

int PsrProcessor::addLfo()
{
    const Step step (*this, "Add LFO");
    for (int n = 0; n < Instrument::moreLfos; ++n)
    {
        const auto id = lfoPrefix() + Instrument::lfoId (n), on = id + "On";
        if (instrument->indexOf (on) < 0 || hasLfo (n)) continue;
        for (size_t i = 0; i < values.size(); ++i) if (const auto& d = instrument->params[i]; d.id.startsWith (id) && d.id != on) setValue (i, d.initial);
        setValue ((size_t) instrument->indexOf (on), 1.0f);
        openLfos |= 1 << n;
        return n;
    }
    return -1;
}

void PsrProcessor::removeLfo (int n) { const Step step (*this, "Remove LFO " + juce::String (n + 2)); if (const int i = instrument->indexOf (lfoPrefix() + Instrument::lfoId (n) + "On"); i >= 0) setValue ((size_t) i, 0.0f); }

juce::File PsrProcessor::patchFolder() const
{
   #if JUCE_MAC
    const auto root = juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("Library/Audio/Presets");
   #else
    const auto root = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
   #endif
    return root.getChildFile ("PSR").getChildFile (instrument->name);
}

bool PsrProcessor::savePatch (const juce::File& file)
{
    juce::XmlElement xml ("PSRPATCH");
    xml.setAttribute ("instrument", instrument->name);
    for (size_t i = 0; i < values.size(); ++i)
    {
        auto* e = xml.createNewChildElement ("PARAM");
        e->setAttribute ("id", instrument->params[i].id);
        e->setAttribute ("value", (double) values[i]->load());
    }
    for (int pad = 0; pad < instrument->pads; ++pad) xml.createNewChildElement ("PAD")->setAttribute ("sound", soundName (pad));
    for (int g = 0; g < instrument->groups; ++g) xml.createNewChildElement ("GROUP")->setAttribute ("name", groupName (g));
    if (file.getParentDirectory().createDirectory().failed() || ! xml.writeTo (file)) return false;
    reference = currentValues();
    state.state.setProperty ("patch", file.getFileNameWithoutExtension(), nullptr);
    return true;
}

bool PsrProcessor::loadPatch (const juce::File& file)
{
    const auto xml = juce::parseXML (file);
    if (xml == nullptr || ! xml->hasTagName ("PSRPATCH") || xml->getStringAttribute ("instrument") != instrument->name) return false;

    Patch patch { file.getFileNameWithoutExtension(), {} };
    std::vector<bool> given (values.size());
    for (auto& d : instrument->params) patch.values.push_back (d.initial);      // parameters added since it was saved
    for (auto* e : xml->getChildWithTagNameIterator ("PAD")) patch.sounds.add (e->getStringAttribute ("sound"));
    for (auto* e : xml->getChildWithTagNameIterator ("GROUP")) patch.groups.add (e->getStringAttribute ("name"));
    for (auto* e : xml->getChildWithTagNameIterator ("PARAM"))
        if (const int i = instrument->indexOf (e->getStringAttribute ("id")); i >= 0)
        {
            const auto& d = instrument->params[(size_t) i];
            const float v = (float) e->getDoubleAttribute ("value");
            if (! std::isfinite (v)) continue;
            patch.values[(size_t) i] = juce::jlimit (d.min, d.max, v);
            given[(size_t) i] = true;
        }
    for (size_t i = 0; i < given.size(); ++i)
        if (const auto& d = instrument->params[i]; ! given[i] && d.from.isNotEmpty())
            if (const auto source = (size_t) instrument->indexOf (d.from); given[source])
            {
                patch.values[i] = juce::jlimit (d.min, d.max, patch.values[source] * d.fromScale + d.fromOffset);
                given[i] = true;                                // others may take theirs from this one
            }
    loadPatch (patch);
    return true;
}

// ---- Single sounds ----------------------------------------------------------------------------
void PsrProcessor::nameSound (int pad, const juce::String& name) { state.state.setProperty (soundProperty (pad), name, nullptr); }

bool PsrProcessor::soundEdited (int pad) const 
{
    bool any = edited (soundReference, instrument->soundParam (pad, 0), (size_t) instrument->soundSize);
    for (auto& b : instrument->soundBlocks) any = any || edited (soundReference, (size_t) (b.first + pad * b.size), (size_t) b.size);
    return any;
}

Sound PsrProcessor::soundOn (int pad) const
{
    Sound sound { {}, soundName (pad), {} };
    for (int i = 0; i < instrument->soundLength(); ++i) sound.values.push_back (values[instrument->soundParam (pad, i)]->load());
    return sound;
}

void PsrProcessor::loadSound (int pad, const Sound& sound)
{
    const Step step (*this, "Load " + sound.name);
    for (int i = 0; i < instrument->soundLength(); ++i)
    {
        const auto index = instrument->soundParam (pad, i);
        setValue (index, sound.values[(size_t) i]);
        soundReference[index] = values[index]->load();
    }
    nameSound (pad, sound.name);
}

void PsrProcessor::writeSound (juce::XmlElement& xml, int pad) const
{
    for (int i = 0; i < instrument->soundLength(); ++i)
    {
        auto* e = xml.createNewChildElement ("PARAM");
        e->setAttribute ("id", instrument->params[instrument->soundParam (0, i)].id.substring (Instrument::padPrefix (0).length()));
        e->setAttribute ("value", (double) values[instrument->soundParam (pad, i)]->load());
    }
}

bool PsrProcessor::saveSound (int pad, const juce::File& file)
{
    juce::XmlElement xml ("PSRSOUND");
    xml.setAttribute ("instrument", instrument->name);
    const auto sound = soundOn (pad);
    writeSound (xml, pad);
    if (file.getParentDirectory().createDirectory().failed() || ! xml.writeTo (file)) return false;
    for (int i = 0; i < instrument->soundLength(); ++i) soundReference[instrument->soundParam (pad, i)] = sound.values[(size_t) i];
    nameSound (pad, file.getFileNameWithoutExtension());
    return true;
}

std::optional<Sound> PsrProcessor::readSound (const juce::File& file) const
{
    const auto xml = juce::parseXML (file);
    if (xml == nullptr || ! xml->hasTagName ("PSRSOUND") || xml->getStringAttribute ("instrument") != instrument->name) return {};

    auto sound = soundFrom (*xml);
    sound.name = file.getFileNameWithoutExtension();
    return sound;
}

Sound PsrProcessor::soundFrom (const juce::XmlElement& xml) const
{
    Sound sound;
    std::map<juce::String, int> places;
    std::set<int> given;
    for (int i = 0; i < instrument->soundLength(); ++i)
    {
        const auto& d = instrument->params[instrument->soundParam (0, i)];
        sound.values.push_back (d.initial);
        places[d.id.substring (Instrument::padPrefix (0).length())] = i;
    }
    for (auto* e : xml.getChildWithTagNameIterator ("PARAM"))
        if (const auto place = places.find (e->getStringAttribute ("id")); place != places.end())
        {
            const auto& d = instrument->params[instrument->soundParam (0, place->second)];
            const float v = (float) e->getDoubleAttribute ("value");
            if (std::isfinite (v)) { sound.values[(size_t) place->second] = juce::jlimit (d.min, d.max, v); given.insert (place->second); }
        }
    for (auto& [id, i] : places)                                // parameters added since it was saved
    {
        const auto& from = instrument->params[instrument->soundParam (0, i)].from;
        if (from.isEmpty() || given.count (i) > 0) continue;
        if (const auto source = places.find (from.substring (Instrument::padPrefix (0).length())); source != places.end() && given.count (source->second) > 0)
            sound.values[(size_t) i] = sound.values[(size_t) source->second];
    }
    return sound;
}

bool PsrProcessor::loadSound (int pad, const juce::File& file)
{
    const auto sound = readSound (file);
    if (sound) loadSound (pad, *sound);
    return sound.has_value();
}

// ---- What is in the kit -----------------------------------------------------------------------
void PsrProcessor::setPad (int pad, const char* id, float value) { setValue ((size_t) instrument->indexOf (Instrument::padPrefix (pad) + id), value); }

int PsrProcessor::padsInKit() const
{
    int mask = 0;
    for (int pad = 0; pad < instrument->pads; ++pad) if (inKit (pad)) mask |= 1 << pad;
    return mask;
}

void PsrProcessor::newKit()
{
    const Step step (*this, "New Kit");
    Patch empty { "Untitled Kit", {} };
    for (auto& d : instrument->params) empty.values.push_back (d.id.endsWith (juce::String ("_") + Instrument::inKit) ? 0.0f : d.initial);
    loadPatch (empty);
}

int PsrProcessor::addPad (const Sound& sound)
{
    const Step step (*this, "Add " + sound.name);
    juce::Array<int> taken;
    int pad = -1;
    for (int i = instrument->pads; --i >= 0;)
        if (inKit (i)) taken.add (juce::roundToInt (padValue (i, "note"))); else pad = i;
    if (pad < 0) return -1;
    const int note = Instrument::noteFor (sound.name, sound.category, taken);
    loadSound (pad, sound);
    setPad (pad, "note", (float) note);
    setPad (pad, "choke", note == 42 || note == 44 || note == 46 ? 1.0f : 0.0f);        // closed hats stop open ones
    setPad (pad, "pan", 0.0f);
    setPad (pad, "group", 0.0f);
    setPad (pad, Instrument::inKit, 1.0f);
    if (pad == removed) removed = -1;
    return pad;
}

void PsrProcessor::removePad (int pad)
{
    const Step step (*this, "Remove " + soundName (pad));
    const int group = groupOf (pad);
    setPad (pad, Instrument::inKit, 0.0f);
    if (group >= 0 && padsIn (group) == 0 && (keyboardPlays() == group || (keyboardPlays() == splitGroups() && keyZones().empty()))) setKeyboardPlays (-1);
    removed = pad;
}

int PsrProcessor::restorePad()
{
    const int pad = removed;
    const Step step (*this, "Put back " + (pad >= 0 ? soundName (pad) : juce::String()));
    if (pad >= 0) setPad (pad, Instrument::inKit, 1.0f);
    removed = -1;
    return pad;
}

// ---- Groups of pads ---------------------------------------------------------------------------
int PsrProcessor::padsIn (int group) const
{
    int mask = 0;
    for (int pad = 0; pad < instrument->pads; ++pad) if (inKit (pad) && groupOf (pad) == group) mask |= 1 << pad;
    return mask;
}

std::vector<PsrProcessor::KeyZone> PsrProcessor::keyZones() const
{
    std::vector<KeyZone> zones;
    for (int g = 0; g < instrument->groups; ++g) if (padsIn (g) != 0) zones.push_back ({ g, 0, 0, 0 });
    for (size_t i = 0; i < zones.size(); ++i)
    {
        const auto z = psr::DrumDesigner::zoneOf ((int) i, (int) zones.size());
        zones[i] = { zones[i].group, z.first, z.last, z.root };
    }
    return zones;
}

int PsrProcessor::freeGroup() const
{
    for (int g = 0; g < instrument->groups; ++g) if (padsIn (g) == 0) return g;
    return -1;
}

void PsrProcessor::setGroup (int pad, int group)
{
    const int before = groupOf (pad);
    if (before == group) return;
    const Step step (*this, group < 0 ? "Leave group" : "Group " + soundName (pad));
    if (group >= 0 && padsIn (group) == 0)                      // a new one starts plain, on this pad's note
    {
        const auto pre = Instrument::groupPrefix (group);
        for (size_t i = 0; i < values.size(); ++i) if (const auto& d = instrument->params[i]; d.id.startsWith (pre)) setValue (i, d.initial);
        setValue ((size_t) instrument->indexOf (pre + "note"), padValue (pad, "note"));
        setGroupName (group, {});
        foldedGroups &= ~(1 << group);
    }
    setPad (pad, "group", (float) group + 1.0f);
    if (before >= 0 && padsIn (before) == 0 && (keyboardPlays() == before || (keyboardPlays() == splitGroups() && keyZones().empty()))) setKeyboardPlays (-1);
}

void PsrProcessor::ungroup (int group) { const Step step (*this, "Ungroup " + groupName (group)); const int mask = padsIn (group); for (int pad = 0; pad < instrument->pads; ++pad) if ((mask >> pad) & 1) setGroup (pad, -1); }

static juce::Identifier groupProperty (int group) { return "group" + juce::String (group + 1); }
juce::String PsrProcessor::groupName (int group) const
{
    const auto name = state.state.getProperty (groupProperty (group)).toString();
    return name.isNotEmpty() ? name : "Group " + juce::String::charToString ((juce::juce_wchar) ('A' + group));
}
void PsrProcessor::setGroupName (int group, const juce::String& name) { const Step step (*this, "Rename group"); state.state.setProperty (groupProperty (group), name.trim().substring (0, 40), nullptr); }

bool PsrProcessor::saveGroup (int group, const juce::File& file)
{
    juce::XmlElement xml ("PSRGROUP");
    xml.setAttribute ("instrument", instrument->name);
    const auto pre = Instrument::groupPrefix (group);
    for (size_t i = 0; i < values.size(); ++i)
        if (const auto& id = instrument->params[i].id; id.startsWith (pre))
        {
            auto* e = xml.createNewChildElement ("PARAM");
            e->setAttribute ("id", id.substring (pre.length()));
            e->setAttribute ("value", (double) values[i]->load());
        }
    for (int pad = 0, mask = padsIn (group); pad < instrument->pads; ++pad)
        if ((mask >> pad) & 1)
        {
            auto* e = xml.createNewChildElement ("PAD");
            e->setAttribute ("sound", soundName (pad));
            e->setAttribute ("pan", (double) padValue (pad, "pan"));
            e->setAttribute ("note", (double) padValue (pad, "note"));
            writeSound (*e, pad);
        }
    if (file.getParentDirectory().createDirectory().failed() || ! xml.writeTo (file)) return false;
    state.state.setProperty (groupProperty (group), file.getFileNameWithoutExtension(), nullptr);       // saving isn't a step
    return true;
}

juce::String PsrProcessor::loadGroup (const juce::File& file, int& group)
{
    const auto xml = juce::parseXML (file);
    if (xml == nullptr || ! xml->hasTagName ("PSRGROUP") || xml->getStringAttribute ("instrument") != instrument->name) return "This isn't a Drum Designer group.";
    juce::Array<int> room;
    for (int pad = 0; pad < instrument->pads; ++pad) if (! inKit (pad)) room.add (pad);
    int needed = 0;
    for (auto* e : xml->getChildWithTagNameIterator ("PAD")) { juce::ignoreUnused (e); ++needed; }
    const int to = freeGroup();
    if (needed == 0) return "The group has no pads in it.";
    if (to < 0) return "All four groups are in use. Ungroup one first.";
    if (needed > room.size()) return "The group needs " + juce::String (needed) + " free pads, and there " + (room.size() == 1 ? "is 1." : "are " + juce::String (room.size()) + ".");

    const Step step (*this, "Add " + file.getFileNameWithoutExtension());
    int next = 0;
    for (auto* e : xml->getChildWithTagNameIterator ("PAD"))
    {
        const int pad = room[next++];
        auto sound = soundFrom (*e);
        sound.name = e->getStringAttribute ("sound", "Init");
        loadSound (pad, sound);
        setPad (pad, "pan", juce::jlimit (-1.0f, 1.0f, (float) e->getDoubleAttribute ("pan")));
        setPad (pad, "note", juce::jlimit (0.0f, 127.0f, (float) e->getDoubleAttribute ("note", 60)));
        setPad (pad, "choke", 0.0f);
        setGroup (pad, to);
        setPad (pad, Instrument::inKit, 1.0f);
        if (pad == removed) removed = -1;
    }
    const auto pre = Instrument::groupPrefix (to);
    for (auto* e : xml->getChildWithTagNameIterator ("PARAM"))
        if (const int i = instrument->indexOf (pre + e->getStringAttribute ("id")); i >= 0)
        {
            const auto& d = instrument->params[(size_t) i];
            const float v = (float) e->getDoubleAttribute ("value");
            if (std::isfinite (v)) setValue ((size_t) i, juce::jlimit (d.min, d.max, v));
        }
    setGroupName (to, file.getFileNameWithoutExtension());
    group = to;
    return {};
}

std::vector<int> PsrProcessor::shownColumns() const
{
    std::vector<int> order;
    const int pads = instrument->pads, count = (int) instrument->columns.size();
    if (pads == 0) { for (int i = 0; i < count; ++i) order.push_back (i); return order; }
    for (int pad = 0; pad < pads; ++pad) if (inKit (pad) && groupOf (pad) < 0) order.push_back (pad);
    for (int g = 0; g < instrument->groups; ++g)
    {
        const int mask = padsIn (g);
        if (mask == 0) continue;
        order.push_back (pads + 1 + g);
        if (((foldedGroups >> g) & 1) == 0) for (int pad = 0; pad < pads; ++pad) if ((mask >> pad) & 1) order.push_back (pad);
    }
    order.push_back (pads);
    return order;
}

float PsrProcessor::padValue (int pad, const char* id) const { return values[(size_t) instrument->indexOf (Instrument::padPrefix (pad) + id)]->load(); }

const char* PsrProcessor::padDecayId (int pad) const
{
    switch (juce::roundToInt (padValue (pad, "engine")))
    {
        case 1:  return "opDecay";
        case 2:  return "chipDecay";
        default: return padValue (pad, "noise") > padValue (pad, "tone") ? "noiseDecay" : "toneDecay";
    }
}

void PsrProcessor::playPad (int pad)
{
    pressed.fetch_or (1 << pad);
}

void PsrProcessor::getStateInformation (juce::MemoryBlock& data)
{
    if (auto xml = state.copyState().createXml()) copyXmlToBinary (*xml, data);
}

void PsrProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
        if (xml->hasTagName (state.state.getType()))
        {
            auto tree = juce::ValueTree::fromXml (*xml);
            for (auto& d : instrument->params)                  // a project from before these parameters existed
                if (d.from.isNotEmpty() && ! tree.getChildWithProperty ("id", d.id).isValid())
                    if (const auto source = tree.getChildWithProperty ("id", d.from); source.isValid())
                        tree.appendChild ({ "PARAM", { { "id", d.id }, { "value", juce::jlimit (d.min, d.max, (float) source["value"] * d.fromScale + d.fromOffset) } } }, nullptr);
            state.replaceState (tree);
            reference = soundReference = currentValues();
            done.clear();                                       // these were about another state
            undone.clear();
            held.clear();
        }
}

juce::AudioProcessorEditor* PsrProcessor::createEditor() { return new PsrEditor (*this); }

#ifdef PSR_INSTRUMENT
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new PsrProcessor (InstrumentId::PSR_INSTRUMENT); }
#endif
