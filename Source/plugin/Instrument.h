// An Instrument is everything that differs between the plugins: engine, parameter table,
// factory patches and panel layout. Processor and editor are shared.
#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <optional>
#include <unordered_map>
#include "../dsp/EnvelopeCurve.h"
#include "../dsp/VoiceShaper.h"

struct ParamDef
{
    enum Kind { number, integer, choice, toggle };
    juce::String id, name, label;       // name is what the host shows; label is the short panel text
    Kind kind;
    float min, max, initial, mid;       // mid: value at the knob's centre (numbers only)
    juce::String unit;
    juce::StringArray choices;
    juce::String tip;
    enum Off { never, atMin, atMax } off = never;       // the end of the range that shows as "Off"
    int since = 1;                                      // plugin parameter version, so hosts keep the order of older ones
    bool reversed = false;                              // chip rates and attenuations: stored as the chip has them, shown and turned the other way
    bool percent = false;                               // stored as 0-1, shown as 0-100 %
    juce::String from {};                               // patches older than this parameter: take it from this one instead,
    float fromScale = 1.0f, fromOffset = 0.0f;          // scaled and shifted

    juce::String text (float value) const;
};

struct Patch { juce::String name; std::vector<float> values; juce::StringArray sounds {}; juce::String group {}; juce::StringArray groups {}; };     // values in parameter order; sounds: what each pad holds; group: menu heading; groups: names of a kit's pad groups
struct Sound { juce::String category, name; std::vector<float> values; };                      // one pad's parameters

// What a panel's graph shows. 'amount' below 0 turns the shape upside down; at 0 it has no effect, and is dimmed.
// 'why' is what to do about that, in a few words.
// 'dot' is where it is now, if the engine says.
struct EnvelopeView { psr::EnvelopeCurve curve; float amount = 1.0f; juce::String why {}; std::optional<psr::EnvelopeCurve::Point> dot {}; juce::String note {}; };     // note: a few words on what it reaches
using ValueOf = std::function<float (const juce::String& id)>;
using EnvelopeGraph = std::function<EnvelopeView (const ValueOf&)>;

struct PanelSpec { juce::String title; juce::Colour colour; juce::StringArray ids; int engine = -1; EnvelopeGraph graph {};      // engine: only shown while the pad uses it
                   std::function<bool (const juce::String& id, const ValueOf&)> shows {};
                   int lfo = -1;                               // 0 for LFO 2 and so on: one that can be added, removed and folded away
                   std::function<bool (const ValueOf&)> when {};
                   std::function<bool (const juce::String& id, int item, const ValueOf&)> allows {}; };     // false greys out an item of a menu           // the whole panel is only shown then
using RowSpec = std::vector<PanelSpec>;

// One column per drum, pad, operator or section: its main controls in a stack, any trigger pads,
// and an Edit button that opens the advanced rows. In 'main', an empty id leaves a gap and
// "decay" is a pad's most relevant decay, whichever engine it uses.
struct ColumnSpec
{
    juce::String title;
    juce::StringArray main;
    std::vector<RowSpec> advanced;
    std::vector<std::pair<juce::String, int>> pads {};
    enum Role { modulator, carrier, mainCarrier };
    bool diagram = false;                                       // draw the algorithm under the controls
    std::function<Role (const ValueOf&)> role {};               // for an FM operator whose part depends on the algorithm
};

class Instrument
{
public:
    virtual ~Instrument() = default;
    virtual void prepare (double sampleRate) = 0;
    virtual void reset() = 0;
    virtual void set (size_t param, float value) = 0;               // takes effect at commit()
    virtual void commit() = 0;
    virtual void midi (juce::uint8, juce::uint8, juce::uint8) = 0;
    virtual void play (int /*pad*/, float /*velocity*/) {}          // for kits: one pad, from the panel; pads for all of them, or pads + 1 and up for a group
    virtual void render (float* left, float* right, int numSamples) = 0;

    // Where a control is now if an envelope or LFO is moving it; and whether one ever could. Safe from the message thread.
    virtual bool canMove (const juce::String&) const { return false; }
    virtual std::optional<float> live (const juce::String&, const ValueOf&) const { return {}; }

    juce::String name, subtitle;
    juce::Colour accent;
    bool isDrums = false;
    std::vector<ParamDef> params;
    std::vector<Patch> factory;
    std::vector<ColumnSpec> columns;

    // Pad kits: the parameters start with 'pads' equal blocks of padStride. The first soundSize of
    // a block make up a sound; the rest (note, choke, pan) belong to the pad's place in the kit.
    int pads = 0, padStride = 0, soundSize = 0;
    // Parameters that sounds gained later come after all the others, in blocks: 'size' for each pad and then those for
    // all pads, so that hosts keep the order of the older ones. Those for playing the kit across the keys begin at keyFirst, between two blocks.
    struct SoundBlock { juce::String name; int first = 0, size = 0; };
    std::vector<SoundBlock> soundBlocks;
    int keyFirst = 0;
    // And after the last block: these, each up to the next one, as the host's menus have them.
    std::vector<std::pair<juce::String, int>> sections;
    int groups = 0;                                      // that pads can be put in. Their columns come after the one for all pads
    static juce::String groupPrefix (int group) { return "g" + juce::String (group + 1) + "_"; }
    std::vector<PanelSpec> groupKeyPanels;               // as keyPanel, for playing just that group
    std::optional<PanelSpec> keyPanel;                   // shown beside the keys while a kit is played as one instrument
    int soundLength() const { int n = soundSize; for (auto& b : soundBlocks) n += b.size; return n; }
    size_t soundParam (int pad, int i) const
    {
        if (i < soundSize) return (size_t) (pad * padStride + i);
        i -= soundSize;
        for (auto& b : soundBlocks) { if (i < b.size) return (size_t) (b.first + pad * b.size + i); i -= b.size; }
        jassertfalse;
        return 0;
    }
    std::vector<Sound> sounds;
    static constexpr const char* inKit = "on";           // the pad parameter that says whether it is part of the kit
    static int noteFor (const juce::String& soundName, const juce::String& category, const juce::Array<int>& taken);     // where General MIDI has it, if free
    static juce::String padPrefix (int pad) { return "p" + juce::String (pad + 1) + "_"; }
    static constexpr const char* allPads = "all_";       // what the ids for the mix of all pads start with

    // The LFOs that can be added. The parameter lfoId (n) + "On" says whether one has been.
    static constexpr int moreLfos = (int) psr::ShapeParams::moreLfos;
    int lfoCount = moreLfos;                             // how many this instrument has room for; a kit, for each pad
    static juce::String lfoId (int n) { return "lfo" + juce::String (n + 2); }

    int indexOf (const juce::String& id) const;
private:
    mutable std::unordered_map<juce::String, int> places;       // complete once the parameters are
};

enum class InstrumentId { ym2413, ym3806, rhythmic6, fmDrums, rhythmicDrums, drumDesigner, count };
std::unique_ptr<Instrument> createInstrument (InstrumentId);
