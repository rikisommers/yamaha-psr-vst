# PSR and Rhythmic 6 instruments

Emulations of early Yamaha PSR FM keyboards and the VTech Rhythmic 6, as six AU / VST3 / standalone instruments.

| Plugin | Engine | Voices |
|---|---|---|
| PSR YM2413 | 2-operator FM (OPLL) | 9 |
| PSR YM3806 | 4-operator FM (OPQ, PSR-60/70) | 8 |
| Rhythmic 6 | YM2163 "DSG" square-wave synth | 4 |
| PSR FM Drums | YM2413 rhythm mode, with the drum patches opened up for editing | GM notes |
| Rhythmic 6 Drums | Analog percussion plus the YM2163's digital drums | GM notes |
| Drum Designer | Up to 16 pads, each analog, FM (YM2413) or digital (YM2163) | One note per pad, your choice, or the whole kit on every key |

All of them answer on every MIDI channel. 

Each drum, pad, operator or section is a narrow column with its main controls. Row names are in the key at the left where the columns share them. **Edit** at the foot of a column opens its envelope, effects and other advanced controls below; click it again to close them. Effects that act on the whole plugin are under **Master** or **All Drums**.

Every amp, filter and mix envelope has a graph beside its knobs. It is drawn to time, with the length at the right and a dashed line where the key is let go; FM ones are for middle C, 48 dB from top to bottom. A dimmed graph means the envelope has no effect yet, and an upside-down one that Env Amt is negative. The graphs of LFO 2 and 3 always show 4 seconds of the control they move, over its whole range, so faster rates show more waves.

Hover over a control for its name, value and an explanation. Main knobs show their value; click it to type one. Double-click a knob to reset it.

## Patches

Every control is part of the patch; factory patches are ordinary starting points. **Save** writes to `~/Library/Audio/Presets/PSR/<plugin>/`. **Init** starts from plain settings.

FM envelopes and levels use the chips' own steps, turned so that higher is longer (Attack, Decay, Release) or louder (Sustain, Level); the chips and saved patches count the other way. The filter envelope and the Rhythmic 6's ADSR use milliseconds and levels.

[docs/sound-design.md](docs/sound-design.md) is a short tutorial: basses, electric pianos, bells, pads, brass, leads and drums.

## Drum machines

In PSR FM Drums and Rhythmic 6 Drums, each drum has its own filter, LFO and crusher under its **Edit** button. The low, mid and high toms are separate drums. Each chip has only one tom voice, so FM or digital toms cut each other off; the analog ones overlap. **All Drums** then adds a second set over the whole kit. Chip Clock, Output and Leak are only there, because all the drums come from one chip. LFO 2 and up are there too: with **Module** on Drum, each one moves a control of one drum, such as the Low Tom's Tune or the Hat's Cutoff. Targets that the drum doesn't have are greyed out. FM Snare's Multiple does nothing, as on the chip, which makes its snare from the hat's phase.

**Drum Designer** gives each pad its own engine, sweep, envelopes, filter, LFOs and aliasing. Touch a column to select that pad; click its trigger to hear it. **Edit** shows only what the pad's engine uses.

- **New Kit** starts empty. **Add Instrument** puts a factory sound or one of yours on a free pad, on its usual General MIDI note if that is free. **Remove**, or the bin beside a pad's **Edit**, takes a pad out; Add Instrument can put the last one back.
- **Save Sound** stores one pad's sound in `~/Library/Audio/Presets/PSR/Drum Designer/Sounds/`; it loads onto any pad of any kit. **Save Kit** stores the whole kit.
- Note, choke group and pan belong to the pad, so loading a sound leaves them alone.
- Pads with the same **Note** play together, as layers. Pads in the same **Choke** group cut each other off.
- **All Pads** is a crusher, filter and set of LFOs on the mix of every pad, so the drums distort and crush together. Each pad keeps its own tuning and effects, which come first. **Overflow** and **Drive** are on the column, the rest under its **Edit**; **Level** comes last.
- **Modulation**: every pad, and All Pads, has an LFO 1, a mix envelope on its aliasing with an optional **Smooth**, and room for LFO 2 to 4 with **+ Add LFO**. A pad's LFOs move its Aliasing, Filter, Pitch, another of its LFOs, its **Engine** (tone, noise and their decays on Analog, both operators on FM, decay and DAC Bits on Digital), or the **Pad** itself: Level, Pan, Sweep and the amp envelope. Those of All Pads move its crusher, filter or LFOs. They are saved with the sound.
- A filter does nothing until its **Type** is set, and then an LFO can move it. The LFO's graph says so if it is off.
- **Amp Decay** fades any engine out on top of its own decay; short values gate the sound. **Amp Release** fades it once the key is let go; it starts Off, so a drum rings to its end however short the note.
- **Keyboard Mode** (next to Paste) plays the whole kit as one instrument: every pad in the kit sounds on every key, for a layered clap or a pitched stack. Notes and choke groups don't count then, and All Pads processes the result. **Root** is the key that plays the pads as tuned. **Noise** and **Filter** set how far the noise and every Cutoff follow the keys; FM noise always moves with its tone. It plays one note at a time. The *Keys:* kits are examples.
- **Groups** play several pads as one. Select a pad and use **Group...** to start a group or join one; there is room for four. A group gets its own column: one Note, Tune and Level, its own Overflow, Drive, crusher, filter, mix envelope and LFOs for all its pads together, and Pan and Choke under **Edit**. Its pads follow, and **-** folds them away. **Rename** or a double-click on the title names it. **Save Group...** keeps it for other kits, under *My groups* in **Add Instrument**.
- A coloured frame surrounds each group and its pads. When the columns no longer fit, scroll sideways or drag the bar beneath them; **ALL PADS** stays in place.
- **Across Keys** (under a group's **Edit**) also plays the group from **Low** to **High** at the pitch of the key, while the other pads stay on their own notes. In **Keyboard Mode** the pad selector turns into a selector for what the keys play: the whole kit, or one group. Click a pad to get its sound selector back, and a group or the title of ALL PADS to return. *Groups: Clap and Bass* is an example.
- **Split Groups**, in the same selector, puts all groups on the keys at once, each with an equal number of whole octaves: five each for two groups, three for three, two for four, and the last one also gets what is left over. A group plays as tuned in the middle of its octaves, where the strip over the keys has a notch. Keyboard Mode starts this way when a kit has two or more groups and none is selected. Pads without a group are silent.
- **Repeat** (under **Edit** of ALL PADS, on to start with) repeats the kit's notes in the octaves above and below, so that the kit can be played whichever octave the keyboard is set to.

## Aliasing

Signal path per voice: chip > output conversion > crusher > filter > tremolo. The two drum machines and Drum Designer run crusher > filter > tremolo twice: once per drum, then for all of them.

- **Chip Clock**: slows the emulated chip while keeping notes in tune, so the chip itself aliases. Envelopes slow down too, and very high notes fold down an octave.
- **Output**: Clean, Linear or Stepped conversion to your sample rate. **Leak** blends aliasing into Clean.
- **Crush Rate / Pre-filter / Bits / Jitter**: a second, low-quality converter.
- **Overflow + Drive**: clip, wrap or fold at full scale.
- **Mix**: how much of all the above you hear. 0 % is the clean sound, whatever else is set, and 100 % is all of it. A single drum's own crusher in the two drum machines has its own Mix, for that crusher only.
- **Output display** (top of every plugin): the waveform, the spectrum and the peak level. Aliasing shows up in the spectrum as peaks between the harmonics.
- **LFO 1** waits for **Delay** and then fades in over **Attack**, on every note. Delay used to set both, and older patches still sound that way.
- **Random S&H** (any LFO): sample and hold. A new random value on every cycle, held until the next.
- **Undo** and **Redo** (the arrows at the top, or Cmd+Z and Shift+Cmd+Z while the plugin's window has the focus) take back up to 200 steps: turned knobs, loaded patches and sounds, removed pads and LFOs, groups and their names. Automation from the host isn't touched. The steps are forgotten when a song is loaded.
- **Typing plays notes** while the plugin's window has the focus, laid out as in a tracker: Z to / is the lower octave, Q to P the one above, and [ and ] shift both. Keys that the host takes for itself go to the host instead.
- **LFO 1** moves pitch, filter and level at once, each by its own knob; **Amount** scales the three together, from 0 % to 100 %. The graph is as tall as the largest of them.
- **LFO 2 to LFO 8** (the synths and the two drum machines; 2 to 4 on each pad of Drum Designer), with a dot on the target's knob showing where it is now. 2 and 3 are there from the start; **+ Add LFO** under **Edit** of MASTER or ALL DRUMS adds more, the x beside a title removes one, and the buttons beside + Add LFO fold them away. **Module** chooses what each one moves: Aliasing, Filter (Cutoff or Resonance), Pitch, LFO (the Rate or Amount of any LFO), or on the FM synths an Operator (Multiple, Pitch, Level, Attack, Decay, Sustain or Release, plus Detune and Sus Fade on the YM3806). The graph says how far it goes. For Aliasing, each moves Mix, Crush Rate, Bits, Chip Clock, Leak or Jitter. With Mix as the target, the aliasing swings between none and whatever Mix is set to; Crush Rate and Bits go from their knob's setting towards the most crushed; the others travel between their knob's setting and that plus **Amount**. Everything else swings both ways from the knob's setting, and goes flat where the knob runs out of range; with **One Way** on, the knob's setting is the floor and Amount is how far above it the LFO goes, or below it if Amount is negative. Aliasing has its own **One Way**, on to start with; turn it off and those targets swing both ways from the knob too, so set the knob somewhere in the middle. A negative Amount turns the swing upside down. **Delay** holds the target at its knob's setting first, and **Attack** then fades the LFO in; they start on every note with Key Sync on, and only on notes played from silence with it off.
- **Aliasing Mix Envelope** (PSR YM3806, Drum Designer): shapes the aliasing on every key press. Mix is the most it reaches; at 0 % there is none. **Env Amt** is how much of that follows the envelope, and below 0 the envelope takes aliasing away instead. **Smooth** makes Mix glide, for automation too; off, it moves in small steps. The dot on the graph follows the newest note. Drum Designer's has no Release.

The filter comes after all of this, so it can tame what the aliasing adds. Output is soft-limited just below full scale.

## Build

    cmake -B build
    cmake --build build -j8
    ctest --test-dir build -j8

`-DPSR_INSTALL_PLUGIN=ON` copies the plugins into your plug-in folders. `-DPSR_BUILD_PLUGIN=OFF` builds only the engine and its tests. `PluginTests <0-5> <dir>` saves a screenshot and a WAV of every factory patch.

## Layout

- `Source/dsp`: C++17, no JUCE, no allocation while rendering. `ChipSynth<Core>` wraps a chip core with voices and `VoiceShaper` (pitch, crusher, filter, LFO). `DrumSynths.h` holds the two drum machines, `DrumDesigner.h` the 16-pad designer.
- `Source/plugin/Instruments.cpp`: parameters, factory patches and panel layout for each plugin. The processor and editor are shared.

## How authentic is each part?

- **YM2413, YM3806**: ymfm at the chips' native rates. The YM2413 factory voices are the chip's ROM patches as published with ymfm. ymfm marks some YM3806 behaviour (LFO, detune, key scaling, reverb) as guesswork.
- **YM3806 voices**: original patches in the PSR style, not Yamaha's ROM data. The PSR-70's sampled drums (YM2154) are not included.
- **YM2163**: register map, 32-step waves, envelopes, 7-bit DAC and 2-bit volume follow DSGemuEngine, whose wave table was traced from the datasheet (about +/-1 step). Its digital drums are approximations.
- **Rhythmic 6 presets**: the ten names are those documented for the Rhythmic 2, its sibling with the same preset names. Which wave and envelope each uses is inferred.
- **Analog drums**: modelled on the type of circuit, not on a Rhythmic 6 schematic.
- **Not on the hardware**: per-voice filter, LFO, glide, pitch envelope, spread, crusher, the Rhythmic 6's ADSR, its notes below 122 Hz, editable drum voices, and everything in Drum Designer beyond the drum voices themselves.
