#include "PluginProcessor.h"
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
    const auto groupOf = [&] (int index)                        // or groups.size() for none
    {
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
        for (int pad = 0; pad < instrument->pads; ++pad) if ((pads >> pad) & 1) instrument->play (pad, 0.9f);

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
    for (size_t i = 0; i < values.size(); ++i) setValue (i, patch.values[i]);
    reference = soundReference = currentValues();
    for (int pad = 0; pad < instrument->pads; ++pad) nameSound (pad, pad < patch.sounds.size() ? patch.sounds[pad] : juce::String ("Init"));
    state.state.setProperty ("patch", patch.name, nullptr);
    removed = -1;
}

int PsrProcessor::addLfo()
{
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

void PsrProcessor::removeLfo (int n) { if (const int i = instrument->indexOf (lfoPrefix() + Instrument::lfoId (n) + "On"); i >= 0) setValue ((size_t) i, 0.0f); }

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
    for (int i = 0; i < instrument->soundLength(); ++i)
    {
        const auto index = instrument->soundParam (pad, i);
        setValue (index, sound.values[(size_t) i]);
        soundReference[index] = values[index]->load();
    }
    nameSound (pad, sound.name);
}

bool PsrProcessor::saveSound (int pad, const juce::File& file)
{
    juce::XmlElement xml ("PSRSOUND");
    xml.setAttribute ("instrument", instrument->name);
    const auto sound = soundOn (pad);
    for (int i = 0; i < instrument->soundLength(); ++i)
    {
        auto* e = xml.createNewChildElement ("PARAM");
        e->setAttribute ("id", instrument->params[instrument->soundParam (0, i)].id.substring (Instrument::padPrefix (0).length()));
        e->setAttribute ("value", (double) sound.values[(size_t) i]);
    }
    if (file.getParentDirectory().createDirectory().failed() || ! xml.writeTo (file)) return false;
    for (int i = 0; i < instrument->soundLength(); ++i) soundReference[instrument->soundParam (pad, i)] = sound.values[(size_t) i];
    nameSound (pad, file.getFileNameWithoutExtension());
    return true;
}

std::optional<Sound> PsrProcessor::readSound (const juce::File& file) const
{
    const auto xml = juce::parseXML (file);
    if (xml == nullptr || ! xml->hasTagName ("PSRSOUND") || xml->getStringAttribute ("instrument") != instrument->name) return {};

    Sound sound { {}, file.getFileNameWithoutExtension(), {} };
    std::map<juce::String, int> places;
    std::set<int> given;
    for (int i = 0; i < instrument->soundLength(); ++i)
    {
        const auto& d = instrument->params[instrument->soundParam (0, i)];
        sound.values.push_back (d.initial);
        places[d.id.substring (Instrument::padPrefix (0).length())] = i;
    }
    for (auto* e : xml->getChildWithTagNameIterator ("PARAM"))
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
    Patch empty { "Untitled Kit", {} };
    for (auto& d : instrument->params) empty.values.push_back (d.id.endsWith (juce::String ("_") + Instrument::inKit) ? 0.0f : d.initial);
    loadPatch (empty);
}

int PsrProcessor::addPad (const Sound& sound)
{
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
    setPad (pad, Instrument::inKit, 1.0f);
    if (pad == removed) removed = -1;
    return pad;
}

void PsrProcessor::removePad (int pad)
{
    setPad (pad, Instrument::inKit, 0.0f);
    removed = pad;
}

int PsrProcessor::restorePad()
{
    const int pad = removed;
    if (pad >= 0) setPad (pad, Instrument::inKit, 1.0f);
    removed = -1;
    return pad;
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
        }
}

juce::AudioProcessorEditor* PsrProcessor::createEditor() { return new PsrEditor (*this); }

#ifdef PSR_INSTRUMENT
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new PsrProcessor (InstrumentId::PSR_INSTRUMENT); }
#endif
