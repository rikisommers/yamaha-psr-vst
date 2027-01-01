#pragma once
#include "PluginProcessor.h"

class PanelLook : public juce::LookAndFeel_V4
{
public:
    PanelLook();
    void drawRotarySlider (juce::Graphics&, int, int, int, int, float, float, float, juce::Slider&) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool, bool) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool, bool) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override;
    void positionComboBoxText (juce::ComboBox&, juce::Label&) override;
    void drawComboBox (juce::Graphics&, int, int, bool, int, int, int, int, juce::ComboBox&) override;
};

class PsrEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit PsrEditor (PsrProcessor&);
    ~PsrEditor() override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;           // notes, laid out as in a tracker
    bool keyStateChanged (bool isKeyDown) override;

private:
    struct Content : juce::Component
    {
        void paint (juce::Graphics&) override;
        juce::String title, subtitle;
        juce::Colour accent;
    };
    struct Strip : juce::Component              // a kit's columns, which scroll when there are many
    {
        void paint (juce::Graphics&) override;
        void paintOverChildren (juce::Graphics&) override;
        std::vector<std::pair<juce::Rectangle<int>, juce::Colour>> frames;      // one around each group and its pads
    };
    void timerCallback() override;
    void showColumn (int column);               // scrolls to it
    void showPatchMenu();
    void stepPatch (int delta);
    void savePatch();
    juce::Array<juce::File> userPatches() const;

    // A column per instrument; the selected one's advanced controls open beneath when its Edit is on.
    void addSoundBar();
    void layoutColumns();
    void newKit();
    void showAddMenu();
    void listSounds (juce::PopupMenu&, const juce::String& current, std::function<void (const Sound&)> use);
    void showGroupMenu();                       // for the selected pad
    void selectGroup (int group);               // or -1 for the whole kit, in Keyboard Mode
    void stepGroup (int delta);
    void renameGroup (int group);
    void saveGroup (int group);
    bool groupBar() const;                      // the bar below the columns is a group's, or chooses what the keyboard plays
    int barGroup() const;                       // that group; -1 is the whole kit
    void releaseKeys (bool all);
    void select (int column);
    void toggleEdit (int column);
    void rebuildAdvanced();
    bool isShown (const PanelSpec&) const;
    int panelsNow() const;                      // one bit for each that is shown
    int lfosNow() const;                        // which there are, and which of them are unfolded
    void fitWindow();
    void showSoundMenu();
    void stepSound (int delta);
    void saveSound();
    juce::Array<juce::File> userSounds() const;
    void askWhereToSave (const juce::String& title, const juce::File& suggestion, const char* extension, std::function<bool (const juce::File&)> write);

    PsrProcessor& psr;
    PanelLook look;
    Content content;                            // laid out at a fixed size, scaled to the window
    Strip strip;
    juce::Viewport scroller;
    int lastShown = -1;                         // the column last scrolled to
    std::unique_ptr<juce::Button> undo, redo;
    std::unique_ptr<juce::Component> scope;     // the output display
    std::unique_ptr<juce::Component> key;       // row names, where the columns share them
    juce::OwnedArray<juce::Component> columns, panels;
    const int contentWidth;
    int columnsHeight = 0, soundBarTop = 0, shownPanels = 0, shownPads = -1, shownLfos = 0, shownPlays = -1;
    juce::String shownZones;                    // over the keys
    juce::String zonesNow() const;
    void choosePlays (int group);               // for the keyboard: -1 for the whole kit, a group, or all of them side by side
    std::vector<int> shownOrder;                // of the columns
    struct TypedNote { int key, channel, note; };
    std::vector<TypedNote> typed;               // that are held down
    std::unique_ptr<juce::AlertWindow> nameBox;
    bool shownKeys = false;                     // a kit played as one instrument
    float zoom = 1.0f;                          // as the user last sized it
    bool fitting = false;
    juce::Label soundTitle;
    juce::TextButton previousSound { "<" }, nextSound { ">" }, sound, play { "Play" }, saveSoundButton { "Save Sound..." }, copy { "Copy" }, paste { "Paste" }, add { "Add Instrument..." }, remove { "Remove" }, keyboardMode { "Keyboard Mode" }, groupButton { "Group" };
    juce::Label emptyKit;
    Sound clipboard;
    juce::TextButton previous { "<" }, next { ">" }, patch, save { "Save..." }, init { "Init" };
    juce::MidiKeyboardComponent keys;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::ScopedMessageBox question;
    juce::TooltipWindow tips { this, 250 };
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PsrEditor)
};
