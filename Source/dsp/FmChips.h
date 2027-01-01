// The two FM chips of the early PSR/PSS line, emulated by ymfm and tapped per channel.
#pragma once
#include <array>
#include <cstdint>
#include "Drums.h"
#include "Resampler.h"
#include "VoiceShaper.h"
#include "ymfm/ymfm_opl.h"
#include "ymfm/ymfm_opq.h"

namespace psr
{
constexpr double fmClock = 3579545.0;

// ymfm's chips with their channel outputs separated, ahead of the shared DAC. The free-running
// audio needs none of the host timer/IRQ callbacks, so the default interface is enough.
class OpllChip : private ymfm::ymfm_interface, public ymfm::ym2413
{
public:
    static constexpr double nativeRate = fmClock / 72.0;        // 49,715.9 Hz
    OpllChip() : ymfm::ym2413 (static_cast<ymfm::ymfm_interface&> (*this)) { clear(); }
    void clear();
    void set (int reg, int value);                              // skips writes that change nothing
    void setRatio (int op, uint32_t ratio) { if (m_fm.regs().op_ratio ((uint32_t) op) != ratio) { m_fm.regs().set_op_ratio ((uint32_t) op, ratio); m_fm.invalidate_caches(); } }
    void clock() { m_fm.clock (fm_engine::ALL_CHANNELS); }
    float channel (int index);                                  // melody full scale = 1
    void rhythm (float* out);                                   // adds kick, snare, hat, tom, cymbal: channels 6-8 taken apart
private:
    std::array<int, 64> shadow {};
};

class OpqChip : private ymfm::ymfm_interface, public ymfm::ym3806
{
public:
    static constexpr double nativeRate = fmClock / 64.0;        // 55,930.4 Hz
    OpqChip() : ymfm::ym3806 (static_cast<ymfm::ymfm_interface&> (*this)) { clear(); }
    void clear();
    void set (int reg, int value);
    void setRatio (int op, uint32_t ratio) { if (m_fm.regs().op_ratio ((uint32_t) op) != ratio) { m_fm.regs().set_op_ratio ((uint32_t) op, ratio); m_fm.invalidate_caches(); } }
    void key (int channel, bool on) { write (0x05, (uint8_t) ((on ? 0x78 : 0) | channel)); }
    void clock() { m_fm.clock (fm_engine::ALL_CHANNELS); }
    float channel (int index);
private:
    std::array<int, 512> shadow {};
};

// A chip only sees a retrigger if it runs for a sample with the key bit low.
template <int N>
struct KeyDelay
{
    std::array<int, N> count {};
    void start (int v) { count[(size_t) v] = 2; }
    bool cancel (int v) { const bool pending = count[(size_t) v] > 0; count[(size_t) v] = 0; return pending; }
    template <typename Fn> void tick (Fn&& fire) { for (int v = 0; v < N; ++v) if (count[(size_t) v] > 0 && --count[(size_t) v] == 0) fire (v); }
};

// ---- YM2413 melody ----------------------------------------------------------------------------
struct OpllOperator
{
    int mult = 1, attack = 15, decay = 4, sustainLevel = 4, release = 6, keyScaleLevel = 0;
    bool held = true, keyScaleRate = false, tremolo = false, vibrato = false, halfSine = false;
    int pitch = 0;                                              // semitones: an extra, not one of the chip's registers
    float pitchMoved = 0.0f;                                    // and what an LFO adds
};

struct OpllPatch
{
    OpllOperator mod, car;
    int modLevel = 24, feedback = 3;                            // modLevel: attenuation, 0 = loudest
    std::array<uint8_t, 8> toRegisters() const;
    static OpllPatch fromRegisters (const std::array<uint8_t, 8>&);
};

// The chip's 15 built-in voices, as ordinary editable patches (from ymfm's ROM table).
struct OpllRomVoice { const char* name; std::array<uint8_t, 8> registers; };
extern const std::array<OpllRomVoice, 15> opllRom;

class OpllCore
{
public:
    static constexpr int numVoices = 9;
    static constexpr double nativeRate = OpllChip::nativeRate;
    static constexpr int numOps = 2;                            // modulator, carrier
    struct Params { OpllPatch patch; bool sustain = false; ShapeParams shape; };

    void reset();
    void setClock (double ratio) { clock = ratio; }
    void setParams (const Params&);
    static void modulate (Params&, int op, int target, float change);
    void keyOn (int v, float velocity);
    void keyOff (int v);
    void setPitch (int v, float note);
    void tick (float* out);

private:
    void writeKey (int v);
    OpllChip chip;
    KeyDelay<numVoices> delay;
    std::array<int, numVoices> pitch {};                        // block and fnum bits of 2x
    std::array<bool, numVoices> keyed {};
    double clock = 1.0;
    bool sustain = false;
};

// ---- YM3806 -----------------------------------------------------------------------------------
struct OpqOperator
{
    int mult = 1, detune = 0, level = 0;                        // detune -31..31, level: attenuation 0-127
    int attack = 31, decay = 8, sustainRate = 0, sustainLevel = 2, release = 7, keyScaleRate = 0, wave = 0;
    bool tremolo = false;
    int pitch = 0;                                              // semitones: an extra, the chip only tunes operators in pairs
    float pitchMoved = 0.0f;                                    // and what an LFO adds
};

struct OpqPatch
{
    int algorithm = 4, feedback = 3;
    std::array<OpqOperator, 4> ops {};
};

inline constexpr int opqCarriers[8] = { 0x8, 0x8, 0x8, 0x8, 0xa, 0xe, 0xe, 0xf };    // by algorithm: the operators that are heard, bit 0 = operator 1
// By algorithm, which operators modulate which: bits 0-3 are those feeding operator 1, 4-7 operator 2 and so on.
inline constexpr int opqRoutes[8] = { 0x4210, 0x4300, 0x5200, 0x6010, 0x4010, 0x1110, 0x0010, 0x0000 };
inline constexpr bool opqFeeds (int algorithm, int from, int to) { return (opqRoutes[algorithm] >> (4 * to + from) & 1) != 0; }

struct NamedOpqPatch { const char* name; OpqPatch patch; float trim = 0.0f; };     // trim: dB, to sit level with the others
extern const std::array<NamedOpqPatch, 12> opqPresets;
extern const std::array<NamedOpqPatch, 32> opqMatchedPresets;

class OpqCore
{
public:
    static constexpr int numVoices = 8;
    static constexpr double nativeRate = OpqChip::nativeRate;
    struct Params
    {
        OpqPatch patch;
        float pairOffset = 0.0f;                                // semitones: operators 1+3 against 2+4
        int lfoRate = 5, lfoPitch = 0, lfoAmp = 0;              // the chip's own LFO
        bool reverb = false;                                    // the chip's slow second release
        ShapeParams shape;
    };

    void reset();
    void setClock (double ratio) { clock = ratio; }
    void setParams (const Params&);
    static void modulate (Params&, int op, int target, float change);
    void keyOn (int v, float velocity);
    void keyOff (int v);
    void setPitch (int v, float note);
    void tick (float* out);

private:
    void writeVoice (int v);
    OpqChip chip;
    KeyDelay<numVoices> delay;
    std::array<float, numVoices> velocity {};
    Params params;
    double clock = 1.0;
};

// ---- YM2413 rhythm mode -----------------------------------------------------------------------
struct FmDrumOperator { int mult = 1, attack = 15, decay = 8, sustainLevel = 5, release = 8, level = 0; bool halfSine = false; };

class FmDrumCore
{
public:
    enum Voice { kick, snare, hat, tom, cymbal, numVoices };
    static constexpr double nativeRate = OpllChip::nativeRate;
    struct Params
    {
        FmDrumOperator kickMod { 1, 13, 15, 6, 10, 24, true }, kick { 1, 15, 8, 6, 13, 0, false };
        int kickFeedback = 7;
        FmDrumOperator hat { 1, 12, 8, 10, 7, 0, false }, snare { 1, 13, 8, 4, 8, 0, false };
        FmDrumOperator tom { 5, 15, 8, 5, 9, 0, false }, cymbal { 1, 10, 10, 5, 5, 0, false };
        FmDrumOperator tomLow = tom, tomHigh = tom;             // the chip has one tom: it takes on the settings of whichever was hit
        float kickTune = 0.0f, snareTune = 0.0f, tomTune = 0.0f, tomLowTune = -6.0f, tomHighTune = 6.0f;    // semitones
        ShapeParams shape;
    };

    void reset();
    void setClock (double ratio) { clock = ratio; }
    void setParams (const Params&);
    int trigger (Drum, float velocity);                         // returns the Voice it plays, or -1
    void tick (float* out);
    Drum lastTom() const { return playing; }

private:
    void tune (int channel, float hz);
    OpllChip chip;
    Params params;
    std::array<uint8_t, 24> loaded {};
    std::array<int, 5> attenuation {};
    Drum playing = Drum::tomMid, pitched = Drum::tomMid;        // which tom's settings, and whose tuning for its channel
    double clock = 1.0;
    int keys = 0, pending = 0, delay = 0;
};
} // namespace psr
