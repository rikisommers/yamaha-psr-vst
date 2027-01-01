# Making the main sound types

Settings are the numbers shown on the panel. Click a value to type it; hover over an advanced knob to see its value.

## FM in one minute (PSR YM3806)

A **modulator** bends the shape of a **carrier**. You hear the carrier; the modulator decides its tone.

| To change | Turn |
|---|---|
| Brightness | the modulator's **Level** |
| How the brightness fades | the modulator's **Decay** and **Sustain** |
| Loudness and length | the carrier's **Level**, **Decay**, **Sustain**, **Release** |
| Character | the modulator's **Multiple** against the carrier's |
| Bite, then noise | **Feedback** |

The label on each operator says whether it is a carrier or a modulator; that changes with **Algorithm**. **Main Carrier** is the carrier with the highest Level, so it is the one to start with. The diagram under **Algorithm** shows which operator feeds which.

Multiples, with the carrier at 1:

- **1**: every harmonic. Bass, brass, strings.
- **2**: odd harmonics only. Hollow: clarinet, square wave, organ.
- **3 and up**: gaps between harmonics. Plucks, tines.
- Carrier at **2**, modulator at an odd number such as **7**: harmonics that miss the played note. Bells.

## Fifths and chords

Each operator in PSR YM3806 has a **Pitch** in semitones, on top of Multiple: **7** is a fifth, **12** an octave. The real chip only tunes operators in pairs (**Pair Offset**), so this is an extra.

- **A fifth with full tone on both notes**: Algorithm 4, and Pitch **7** on operators 3 *and* 4. Operator 3 shapes 4, so moving both keeps the tone. See *Power Fifths*.
- **A chord from one key**: Algorithm 7, where all four operators are heard. Pitches 0, 3, 7, 12 are minor; 0, 4, 7, 12 are major. See *Minor Stab*.
- **Pitch on a modulator only** adds no note. It changes the tone: 7 is rough and metallic, 12 is the same as doubling Multiple.

PSR YM2413 has **Pitch** too, but you only hear its carrier, so it plays one note per key:

- **Carrier and modulator at the same Pitch**: the whole sound moves, tone unchanged.
- **Modulator at 7**: a rough tone that seems to sit an octave lower.
- **For fifths**, play two keys, or use PSR YM3806.

## Eight starting points

1. In PSR YM3806 click **Init**. That gives Algorithm 4: operator 1 bends 2, and 3 bends 4.
2. Turn the **Level** of operators 3 and 4 to **0**. Only one pair is left.
3. Set operators 1 and 2 as below. **Sus Fade** is the same for both. Leave everything else.

| Sound | Feedback | Op 1: Multiple | Level | Attack | Decay | Sustain | Op 2: Multiple | Attack | Decay | Sustain | Release | Sus Fade |
|---|--:|--:|--:|--:|--:|--:|--:|--:|--:|--:|--:|--:|
| **Bass** (play C1-C2) | 5 | 1 | 99 | 0 | 19 | 10 | 1 | 0 | 23 | 12 | 6 | 26 |
| **Electric piano** | 0 | 14 | 77 | 0 | 16 | 8 | 1 | 0 | 22 | 12 | 8 | 25 |
| **Bell** | 1 | 7 | 93 | 0 | 23 | 11 | 2 | 0 | 23 | 12 | 11 | 24 |
| **Organ** | 0 | 2 | 87 | 0 | 31 | 15 | 1 | 3 | 31 | 15 | 3 | Off |
| **Pad, strings** | 4 | 1 | 95 | 18 | 26 | 13 | 1 | 19 | 27 | 14 | 10 | Off |
| **Brass** | 5 | 1 | 103 | 14 | 22 | 12 | 1 | 11 | 25 | 14 | 7 | Off |
| **Lead** | 6 | 1 | 105 | 0 | 25 | 14 | 1 | 3 | 27 | 14 | 7 | Off |
| **Pluck** | 3 | 3 | 95 | 0 | 15 | 7 | 1 | 0 | 19 | 10 | 7 | 22 |

What makes each one work:

- **Bass**: starts bright, then dulls while the note holds. For more punch, shorten operator 1's Decay.
- **Electric piano**: a quiet, very high modulator adds the "tink", then gets out of the way.
- **Bell**: slow decay, and overtones that don't line up with the note.
- **Organ**: nothing decays.
- **Pad**: both operators fade in. Swell comes from operator 2's Attack.
- **Brass**: the tone brightens a moment after the note starts. That is operator 1's Attack being longer than operator 2's.
- **Lead**: high Feedback. In MASTER, set **Voices** to 1; in PITCH, add some **Glide**.
- **Pluck**: everything short.

Then thicken it: raise operator 4's Level again and give it a small opposite **Detune** (for example 5 against -5), with operator 3 copying operator 1.

## What the DX-FILES samples show

I measured single notes from Legowelt's DX-FILES pack (Yamaha 4-operator synths and others) and searched for YM3806 settings that come close. These are now factory patches; open one to see how it is built.

| Patch | Measured from | What to notice |
|---|---|---|
| Deep Bass | RonHardySensationBass | Rich up to the 8th harmonic and barely decays: about 5 dB in 3 seconds |
| Solid Bass | SolidBazzz | First two harmonics about equal, the rest falling away; 9 dB down after 0.8 s |
| Soft Tines | SoftRhodez1 | Harmonics 1, 2 and 4 lead, 3 is weak; about 20 dB down after 2.6 s |
| Round E. Piano | LomarzOneNote | Almost only harmonics 1, 2 and 4 |
| Swell Pad | Europapad2 | Takes half a second to rise, then slowly beats |
| Horn Synth | BrasseyCornPadLOW | First two harmonics equal, then a long fall |
| Hollow Bell | Bellishform1 | Odd harmonics only: a modulator at twice the carrier |
| Metal Bell | Bellsynth1 | Harmonics 2, 3 and 7, with the played note itself missing |
| Classic FM | ClassicDXtone | Odd harmonics lead; 12 dB down after 1 s |
| Square Synth | SquareSynth | Harmonics 1, 2 and 4, held |
| Space Harp | CosmoHarp2 | Harmonics 2 to 4 and 6, short; the loosest match of the set |
| Log Bass | Africabass1 | A tone an octave up with its 3rd harmonic, gone in half a second; almost exact |
| Hollow Bass | Thickbasss | Odd harmonics only, each weaker than the last |
| Mono Bass | Monobazzz | A full, even fall of harmonics |
| Buzz Bass | DVABazzz | Harmonics 2 to 4 louder than the note itself |
| Saw Bass | Synthbazzz | Like a sawtooth: harmonics level out instead of fading |
| Dark Metal | Evilmetalbazzz | The octave leads, with metallic harmonics above, and it holds |
| Simple Keys | SimpleFM | Harmonics fall away evenly; 17 dB down after 2.5 s |
| Quartz Keys | Timex2 | Harmonics 1, 2 and 4 |
| Medieval Lute | MedivalSynzzz6 | Harmonics 1, 3, 4 and 6; no 2nd or 5th |
| Cold Metal | 90sAutechre1 | Led by the 2nd and 6th harmonics |
| Soft Swell | CoolFMsingleNote | Swells for a third of a second, then falls away |
| Glass Strings | PAD-Strings | Harmonics 2, 3, 4 and 6 with the played note missing |
| Soft Glow | Softtone1 | Harmonics 4 and 8 lead: sounds high for its key |
| Steel Pad | Swordfizh | Harmonics 1, 3 and 6, held |
| Slow Chorus | PWM-FM-Low | Detuned operators beating slowly |
| Bright Brass | Brassysynth3 | The 4th harmonic leads; a looser match |
| Drone Reed | FluteSawRaw | A strong fundamental over a flat row of odd harmonics |
| Wasp Lead | Beevilzzz | Mostly the fundamental, with a buzz on top |
| Nasal Lead | NasalDuckz | Fundamental and 6th harmonic, little between |
| Old Radio | Radiotone1 | Fundamental and octave; a looser match |
| Techno Blip | TechnoBlip3 | Harmonics 2, 3, 7 and 8, over in 0.3 s; very close |

Play basses low and bells high: each patch was matched at the sample's own pitch, and FM gets brighter or duller away from it. Chords, sequences and sliding effects in the pack can't be copied by one voice, so they aren't here.

## Drums (Drum Designer)

**New Kit**, **Add Instrument**, choose **Init**, then **Edit**. All of these use the **Analog** engine.

| Drum | Tune | Tone | Tone Dec | Sweep | Swp Time | Click | Noise | Noise Dec | Noise Tone |
|---|--:|--:|--:|--:|--:|--:|--:|--:|--:|
| **Kick** | 48 Hz | 1 | 120 ms | 23 st | 40 ms | 0.3 | 0 | | |
| **Boomy kick** | 42 Hz | 1 | 420 ms | 30 st | 60 ms | 0.25 | 0 | | |
| **Snare** | 185 Hz | 0.8 | 45 ms | 7 st | 12 ms | 0.05 | 0.7 | 70 ms | 2.5 kHz |
| **Low / mid / high tom** | 94 / 130 / 182 Hz | 1 | 110 ms | 4.5 st | 50 ms | 0.05 | 0 | | |
| **Closed hat** | | 0 | | | | 0 | 0.7 | 25 ms | 6 kHz |
| **Open hat** | | 0 | | | | 0 | 0.7 | 160 ms | 6 kHz |
| **Clap** (Bursts 4, Filter Band, Cutoff 1.3 kHz, Reso 0.45) | | 0 | | | | 0 | 1.4 | 110 ms | 500 Hz |

- A kick is mostly **Sweep**: more semitones for snap, more time for boom.
- For grit, lower a hat's or snare's **Noise Clk** to about 5 kHz.
- **Gritty attack**: on a snare, Crush Rate 4 kHz, then in its mix envelope Env Amt 100 %, Decay 60 ms, Sustain 0.
- **No two hats alike**: Filter Type **Band**, Cutoff 6 kHz, + Add LFO with Module Filter, Shape Random S&H, Rate 8 Hz, Amount 20 %. Leave Key Sync off.
- **Wandering toms** (the two drum machines): in ALL DRUMS, **Edit**, LFO 2 with Module Drum, Mid Tom, Target Tune, Shape Random S&H, Rate 8 Hz, Amount 10 %.
- **Auto-pan**: on a pad, + Add LFO with Module Pad, Target Pan, Shape Triangle, Rate 0.5 Hz, Amount 60 %.
- **Rolling kit**: on **All Pads**, + Add LFO on Crush Rate, Shape Triangle, Rate 0.25 Hz, Amount 50 %. The whole kit sinks into aliasing and comes back.
- **Layered clap in a kit**: add *Hand Clap*, *Toy Clap* and *Stick*, and put all three in one group. Lower the second and third until the first one leads, then turn up the group's **Drive** with **Overflow** on Clip, so they distort as one sound.
- **Layered clap on the keys**: **New Kit**, add *Hand Clap*, *Toy Clap* and *Stick*, then turn on **Keyboard Mode**. Lower the layers until the first one leads. Turn **Noise** down if the top keys get too thin, and use **All Pads** to drive the layers together. To cut the sound with the key, set each pad's Amp **Release** to about 100 ms.
- To glue a kit, use **All Pads**: Overflow **Clip**, Drive about 12 dB, then lower its Level. Each drum keeps its own Tune.

## Aliasing that moves (PSR YM3806)

In MASTER, open **Edit**:

- **Crushed attack**: Crush Rate 5 kHz, Mix 100 %, then in the mix envelope Env Amt 100 %, Decay 250 ms, Sustain 0. Each key starts gritty and clears.
- **Slow rust**: Crush Rate 7 kHz, Mix 80 %, Env Amt 100 %, Attack 2500 ms, Sustain 100 %, **Smooth** on. Held notes decay into aliasing.
- **Crush sweep**: LFO 2 with Target Crush Rate, Rate 0.5 Hz, Amount 60 %. Add LFO 3 on Bits with Shape Random S&H for a broken sampler.
- **Vibrato that fades in**: LFO 2 with Module Pitch, Shape Sine, Rate 5.5 Hz, Amount 20 %, Delay 300 ms, Attack 500 ms.
- **Random harmonics** (PSR YM3806): LFO 2 with Module Operator, a modulator, Target Multiple, Shape Random S&H, Rate 8 Hz.
- **Every note a different length** (PSR YM3806): LFO 2 with Module Operator, a carrier, Target Decay, Shape Random S&H, Rate 8 Hz, Amount 40 %.
- **Harmonic staircase** (PSR YM3806): a modulator's Multiple at 1, then LFO 2 with Module Operator, that modulator, Target Multiple, Shape Triangle, Rate 0.5 Hz, Amount 50 %, **One Way** on. It climbs step by step and comes back down. The knob is the floor.
- **Staircase that speeds up and slows down**: as above, then **+ Add LFO** and set LFO 4 to Module LFO, LFO 2, Target Rate, Rate 0.1 Hz, Amount 30 %.
- **Moving tone**: LFO 3 with Module Operator, a modulator, Target Level, Rate 0.3 Hz, Amount 20 %.
- **Breathing aliasing**: Chip Clock 25 %, Mix 100 %, then LFO 2 with Target Mix, Rate 0.3 Hz, Amount 100 %. The clean sound turns into the aliased one and back.
- **By hand**: leave Env Amt at 0 and automate **Crush Mix** in your DAW. Turn **Smooth** on if you don't want to hear the steps.

These two are the factory patches *Alias: Crushed Attack* and *Alias: Rusting Strings*.
