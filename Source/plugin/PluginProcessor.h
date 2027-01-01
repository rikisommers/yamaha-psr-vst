#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include "Instrument.h"
#include "Scope.h"
#include <optional>

class PsrProcessor : public juce::AudioProcessor, private juce::AudioProcessorParameter::Listener
{
public:
    explicit PsrProcessor (InstrumentId);
    ~PsrProcessor() override;

    void prepareToPlay (double sampleRate, int) override;
    void releaseResources() override {}
    void reset() override { instrument->reset(); }
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return instrument->name; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 3.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return "Default"; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    // Patches (message thread)
    void loadPatch (const Patch&);
    bool loadPatch (const juce::File&);
    bool savePatch (const juce::File&);
    juce::String patchName() const { return state.state.getProperty ("patch", "Init").toString(); }
    bool patchEdited() const;                       // differs from what was last loaded or saved
    juce::File patchFolder() const;
    static constexpr const char* patchExtension = ".psrpatch";

    // Undo (message thread): what was done here by hand, one step for each. The host's automation isn't part of it,
    // and stays as it is when a step is taken back: only what the step changed goes back.
    class Step                                      // makes one step of everything that happens while it exists
    {
    public:
        Step (PsrProcessor&, const juce::String& what);
        ~Step();
    private:
        PsrProcessor& psr;
        const juce::String what;
        std::vector<float> before, reference, soundReference;
        juce::NamedValueSet names;
        JUCE_DECLARE_NON_COPYABLE (Step)
    };
    bool undo();
    bool redo();
    juce::String undoName() const { return done.empty() ? juce::String() : done.back().what; }          // or nothing
    juce::String redoName() const { return undone.empty() ? juce::String() : undone.back().what; }

    // Single sounds, for instruments with pads
    void loadSound (int pad, const Sound&);
    bool loadSound (int pad, const juce::File&);
    std::optional<Sound> readSound (const juce::File&) const;
    bool saveSound (int pad, const juce::File&);
    Sound soundOn (int pad) const;
    juce::String soundName (int pad) const { return state.state.getProperty (soundProperty (pad), "Init").toString(); }
    bool soundEdited (int pad) const;
    juce::File soundFolder() const { return patchFolder().getChildFile ("Sounds"); }
    void playPad (int pad);                         // as tuned, with any others on its note; in Keyboard mode by itself
    bool keyboardMode() const { auto* v = state.getRawParameterValue ("keyMode"); return v != nullptr && v->load() > 0.5f; }
    void setKeyboardMode (bool on) { setValue ((size_t) instrument->indexOf ("keyMode"), on ? 1.0f : 0.0f); }
    float padValue (int pad, const char* id) const;

    // Groups of pads. One exists while it has a pad in it. Keyboard Mode plays the whole kit (-1) or a group.
    int groupOf (int pad) const { return instrument->groups == 0 ? -1 : juce::roundToInt (padValue (pad, "group")) - 1; }       // or -1
    int padsIn (int group) const;                   // one bit per pad
    void setGroup (int pad, int group);             // the first pad gives the group its note
    void ungroup (int group);
    int freeGroup() const;                          // or -1
    juce::String groupName (int group) const;
    void setGroupName (int group, const juce::String& name);
    int keyboardPlays() const { return instrument->groups == 0 ? -1 : juce::roundToInt (state.getRawParameterValue ("keyGroup")->load()) - 1; }
    void setKeyboardPlays (int group) { setValue ((size_t) instrument->indexOf ("keyGroup"), (float) group + 1.0f); }
    int splitGroups() const { return instrument->groups; }      // as what the keyboard plays: each group has octaves of its own
    struct KeyZone { int group, first, last, root; };
    std::vector<KeyZone> keyZones() const;
    bool wholeChosen = false;                       // on the keys, rather than just never having chosen
    void playGroup (int group) { pressed.fetch_or (1 << (instrument->pads + 1 + group)); }                                      // or -1 for the whole kit
    bool saveGroup (int group, const juce::File&);
    juce::String loadGroup (const juce::File&, int& group);     // onto free pads; returns what went wrong, or nothing
    juce::File groupFolder() const { return patchFolder().getChildFile ("Groups"); }
    static constexpr const char* groupExtension = ".psrgroup";
    std::vector<int> shownColumns() const;          // from left to right: pads, then each group with its pads, then All Pads
    const char* padDecayId (int pad) const;         // the decay that matters most for what the pad is playing
    static constexpr const char* soundExtension = ".psrsound";

    // Which pads are in the kit. The others keep their settings but don't play.
    bool inKit (int pad) const { return pad >= 0 && pad < instrument->pads && padValue (pad, Instrument::inKit) > 0.5f; }
    int padsInKit() const;                          // one bit per pad
    void newKit();                                  // with nothing in it
    int addPad (const Sound&);                      // returns the pad, or -1 when all are taken
    void removePad (int pad);
    int removedPad() const { return removed; }      // the last one removed, while it can still be put back; or -1
    int restorePad();

    // LFOs that come and go. One that has been removed keeps its number for the next.
    // In a kit these are the selected pad's, or those for all pads while that is what's open.
    juce::String lfoPrefix() const { return instrument->pads == 0 ? juce::String() : editingAll ? juce::String (Instrument::allPads) : editedGroup >= 0 ? Instrument::groupPrefix (editedGroup) : Instrument::padPrefix (selected); }
    bool hasLfo (int n) const { auto* v = state.getRawParameterValue (lfoPrefix() + Instrument::lfoId (n) + "On"); return v != nullptr && v->load() > 0.5f; }
    int addLfo();                                   // returns which, or -1 when all are taken
    void removeLfo (int n);
    int openLfos = 3;                               // editor: one bit for each whose controls are unfolded

    // Editor view, kept while the window is closed
    int selected = 0;                               // column; for kits, also the pad the sound browser works on
    bool editing = false;                           // that column's advanced controls are open
    bool editingAll = false;                        // for kits: the open ones are All Pads', while a pad stays selected
    int editedGroup = -1;                           // or a group's
    int editedColumn() const { return editingAll ? instrument->pads : editedGroup >= 0 ? instrument->pads + 1 + editedGroup : selected; }
    bool groupSelected = false;                     // the sound browser shows a group, or what the keyboard plays, instead of a pad
    int selectedGroup = 0;
    int foldedGroups = 0;                           // one bit for each whose pads are out of sight
    int octave = 0;                                 // for notes typed on the computer's keyboard, up or down from the usual one

    const std::unique_ptr<Instrument> instrument;
    juce::AudioProcessorValueTreeState state;
    juce::MidiKeyboardState keyboard;
    OutputTap output;

private:
    static juce::Identifier soundProperty (int pad) { return "sound" + juce::String (pad + 1); }
    void setPad (int pad, const char* id, float value);
    Sound soundFrom (const juce::XmlElement&) const;
    void writeSound (juce::XmlElement&, int pad) const;
    void nameSound (int pad, const juce::String& name);
    void setValue (size_t index, float value);
    bool edited (const std::vector<float>& from, size_t first, size_t count) const;
    void pullParameters();
    std::vector<float> currentValues() const;

    struct Edit
    {
        struct Value { size_t index; float before, after; };
        struct Name { juce::Identifier id; juce::var before, after; };
        juce::String what;
        std::vector<Value> values;
        std::vector<Name> names;
        std::vector<float> reference[2], soundReference[2];     // before and after; empty if they stayed
        juce::uint32 time = 0;
    };
    void parameterValueChanged (int, float) override {}
    void parameterGestureChanged (int, bool starting) override;
    juce::NamedValueSet names() const;
    void record (Edit);
    void apply (const Edit&, bool back);
    std::vector<Edit> done, undone;
    std::vector<std::pair<size_t, float>> held;     // controls being moved, and where they were
    std::vector<size_t> places;                     // from the host's order of parameters to ours
    int steps = 0;                                  // how many are open, one inside the other

    int removed = -1;
    std::atomic<int> pressed { 0 };                 // pads to play in the next block, one bit each
    std::vector<std::atomic<float>*> values;
    std::vector<float> applied, reference, soundReference;     // as last loaded or saved: the whole patch, each pad's sound
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PsrProcessor)
};
