#include "FmChips.h"
#include "ymfm/ymfm_fm.ipp"     // OpllChip::rhythm needs the operator templates themselves
#include <algorithm>
#include <cmath>

namespace psr
{
const std::array<OpllRomVoice, 15> opllRom { {
    { "Violin", { { 0x71, 0x61, 0x1E, 0x17, 0xEF, 0x7F, 0x00, 0x17 } } },
    { "Guitar", { { 0x13, 0x41, 0x1A, 0x0D, 0xF8, 0xF7, 0x23, 0x13 } } },
    { "Piano", { { 0x13, 0x01, 0x99, 0x00, 0xF2, 0xC4, 0x11, 0x23 } } },
    { "Flute", { { 0x31, 0x61, 0x0E, 0x07, 0x98, 0x64, 0x70, 0x27 } } },
    { "Clarinet", { { 0x22, 0x21, 0x1E, 0x06, 0xBF, 0x76, 0x00, 0x28 } } },
    { "Oboe", { { 0x31, 0x22, 0x16, 0x05, 0xE0, 0x71, 0x0F, 0x18 } } },
    { "Trumpet", { { 0x21, 0x61, 0x1D, 0x07, 0x82, 0x8F, 0x10, 0x07 } } },
    { "Organ", { { 0x23, 0x21, 0x2D, 0x14, 0xFF, 0x7F, 0x00, 0x07 } } },
    { "Horn", { { 0x41, 0x61, 0x1B, 0x06, 0x64, 0x65, 0x10, 0x17 } } },
    { "Synthesizer", { { 0x61, 0x61, 0x0B, 0x18, 0x85, 0xFF, 0x81, 0x07 } } },
    { "Harpsichord", { { 0x13, 0x01, 0x83, 0x11, 0xFA, 0xE4, 0x10, 0x04 } } },
    { "Vibraphone", { { 0x17, 0x81, 0x23, 0x07, 0xF8, 0xF8, 0x22, 0x12 } } },
    { "Synth Bass", { { 0x61, 0x50, 0x0C, 0x05, 0xF2, 0xF5, 0x29, 0x42 } } },
    { "Acoustic Bass", { { 0x01, 0x01, 0x54, 0x03, 0xC3, 0x92, 0x03, 0x02 } } },
    { "Electric Guitar", { { 0x41, 0x41, 0x89, 0x03, 0xF1, 0xE5, 0x11, 0x13 } } },
} };

// Original patches in the style of the PSR-60/70, not dumps of their voice ROM.
//                     mult det  tl  ar d1r d2r sl rr ksr wave
const std::array<NamedOpqPatch, 12> opqPresets { {
    { "E. Piano",    { 4, 3, { { {  1,  2, 36, 31, 10,  5,  4, 6, 1, 0 }, {  1, -2,  4, 31,  9,  6, 3, 7, 1, 0 },
                                 { 14,  0, 46, 31, 15,  8,  7, 7, 2, 0 }, {  1,  3,  8, 31, 10,  6, 3, 7, 1, 0 } } } } },
    { "Brass",       { 4, 5, { { {  1,  2, 26, 17,  9,  0,  3, 7, 0, 0 }, {  1, -2,  4, 20,  6,  0, 1, 8, 0, 0 },
                                 {  1, -4, 30, 16,  8,  0,  3, 7, 0, 0 }, {  1,  4,  6, 19,  6,  0, 1, 8, 0, 0 } } } } },
    { "Strings",     { 4, 4, { { {  1,  6, 32, 15,  5,  0,  2, 5, 0, 0 }, {  1, -6,  6, 13,  4,  0, 1, 6, 0, 0 },
                                 {  2, -5, 38, 14,  5,  0,  2, 5, 0, 0 }, {  1,  7,  8, 13,  4,  0, 1, 6, 0, 0 } } } } },
    { "Jazz Organ",  { 7, 2, { { {  0,  0, 10, 31,  0,  0,  0,12, 0, 0 }, {  1,  1,  8, 31,  0,  0, 0,12, 0, 0 },
                                 {  2, -1, 14, 31,  0,  0,  0,12, 0, 0 }, {  4,  0, 22, 31, 14,  0, 6,12, 0, 0 } } } } },
    { "Pipe Organ",  { 5, 3, { { {  2,  0, 40, 24,  0,  0,  0, 9, 0, 0 }, {  1,  2,  8, 22,  0,  0, 0, 9, 0, 0 },
                                 {  4, -2, 16, 22,  0,  0,  0, 9, 0, 0 }, {  8,  1, 24, 22,  0,  0, 0, 9, 0, 0 } } } } },
    { "Vibes",       { 4, 0, { { {  4,  0, 46, 31, 12,  8,  5, 5, 1, 0 }, {  1,  1,  2, 31,  8,  6, 2, 5, 1, 0 },
                                 { 10,  0, 52, 31, 16, 10,  8, 6, 1, 0 }, {  1, -1, 10, 31,  9,  6, 2, 5, 1, 0 } } } } },
    { "Flute",       { 4, 2, { { {  1,  0, 48, 16,  8,  0,  2, 7, 0, 0 }, {  1,  1,  2, 17,  4,  0, 1, 8, 0, 0 },
                                 {  3,  0, 56, 18, 14,  0,  6, 7, 0, 0 }, {  2, -1, 26, 16,  6,  0, 2, 8, 0, 0 } } } } },
    { "Clavi",       { 2, 6, { { {  3,  0, 34, 31,  8,  4,  3, 8, 1, 0 }, {  1,  0, 40, 31,  9,  4, 3, 8, 1, 0 },
                                 {  4,  0, 38, 31, 11,  6,  4, 8, 1, 1 }, {  1,  0,  2, 31,  9,  7, 3,10, 1, 0 } } } } },
    { "Bell",        { 4, 1, { { {  7,  3, 34, 31,  8,  6,  4, 4, 0, 0 }, {  2, -3,  6, 31,  8,  7, 3, 4, 0, 0 },
                                 { 11, -4, 38, 31,  9,  6,  5, 4, 0, 0 }, {  1,  4,  8, 31,  7,  7, 3, 4, 0, 0 } } } } },
    { "Finger Bass", { 0, 5, { { {  1,  0, 34, 31, 12,  4,  5, 8, 1, 0 }, {  2,  0, 40, 31, 13,  6, 6, 8, 1, 0 },
                                 {  0,  0, 32, 31, 10,  4,  4, 8, 1, 0 }, {  1,  0,  0, 31,  7,  5, 2, 9, 1, 0 } } } } },
    { "Synth Lead",  { 4, 6, { { {  1,  5, 22, 31,  6,  0,  1, 7, 0, 1 }, {  1, -5,  4, 28,  4,  0, 1, 8, 0, 0 },
                                 {  2, -6, 28, 31,  6,  0,  1, 7, 0, 0 }, {  1,  6,  6, 28,  4,  0, 1, 8, 0, 0 } } } } },
    { "Marimba",     { 4, 0, { { {  4,  0, 38, 31, 18, 12,  8, 8, 2, 0 }, {  1,  0,  0, 31, 14, 11, 4, 7, 2, 0 },
                                 { 10,  0, 50, 31, 21, 14, 10, 8, 2, 0 }, {  1,  1, 10, 31, 15, 12, 5, 7, 2, 0 } } } } },
} };

// Matched by measurement to notes from Yamaha 4-operator synths (Legowelt's free DX-FILES sample pack), then renamed.
// Round E. Piano is quiet by nature: turning its operators up would also raise operator 1's feedback.
const std::array<NamedOpqPatch, 32> opqMatchedPresets { {
    { "Deep Bass",      { 2, 0, { { {  1,  6, 15, 27,  5,  0,  0,  7,  0,  0 }, { 14, -1, 28, 20, 11, 10,  9,  6,  0,  0 },
                                  {  2,  3, 33, 17,  0, 10,  0,  6,  0,  0 }, {  1,  5,  0, 26,  8,  5,  0,  6,  0,  0 } } } } },
    { "Solid Bass",     { 2, 1, { { {  1,  0, 28, 29, 10,  2,  4,  6,  1,  0 }, {  1, -3, 13, 25, 10,  6,  5,  7,  1,  1 },
                                  {  6, -2, 33, 28, 17, 16,  9,  7,  2,  0 }, {  1, -3,  0, 31, 10,  5,  4,  7,  1,  0 } } } } },
    { "Soft Tines",     { 6, 7, { { {  2, -7, 34, 31, 12,  2,  3,  8,  1,  0 }, {  1, -5, 20, 27,  6,  0,  1,  8,  0,  0 },
                                  {  4, -3,  9, 21,  8,  1,  5,  7,  0,  0 }, {  1,  1,  0, 22,  6,  7,  2,  8,  0,  1 } } } } },
    { "Round E. Piano", { 7, 7, { { {  2,  0, 32, 31, 15,  3,  8,  8,  1,  0 }, {  2,  1, 48, 27,  3,  9,  1,  6,  0,  0 },
                                  {  1, -3, 35, 31, 10,  0,  4,  8,  1,  0 }, {  4,  2, 39, 31, 10,  6,  3,  6,  0,  0 } } } }, 21.0f },
    { "Swell Pad",      { 5, 4, { { {  2,  0, 40, 22,  2,  0,  0,  9,  0,  1 }, {  1,  0,  0, 14,  0,  0,  1,  8,  0,  1 },
                                  { 14,  5, 50, 29,  4, 14,  3,  6,  0,  0 }, {  2,  0,  2, 16, 10,  0,  2,  8,  0,  0 } } } } },
    { "Horn Synth",     { 4, 6, { { {  1, -1, 22, 31,  2,  2,  1,  7,  0,  0 }, {  1, -5,  2, 10,  5,  0,  4,  8,  0,  0 },
                                  {  1,  6, 32, 30, 12,  0,  2,  6,  0,  1 }, {  2,  2,  0, 22, 12, 10,  0,  6,  0,  0 } } } } },
    { "Hollow Bell",    { 4, 6, { { {  2,  1, 35, 31,  9,  9,  7,  5,  1,  0 }, {  1,  1,  0, 31,  8,  4,  0,  5,  1,  0 },
                                  { 10,  0, 62, 28, 16,  8,  8,  6,  1,  0 }, {  1, -1, 14, 31, 11,  0,  1,  5,  1,  0 } } } } },
    { "Metal Bell",     { 2, 7, { { {  5, -4, 28, 20,  7,  7,  8,  6,  0,  0 }, { 10,  9, 26, 23,  9,  8,  5,  6,  0,  1 },
                                  {  5, -4, 39, 25, 15,  6,  5,  6,  0,  0 }, {  2, -8,  0, 26, 19, 10,  2,  6,  0,  0 } } } } },
    { "Classic FM",     { 0, 7, { { {  2,  0, 31, 31,  4,  3,  3,  8,  1,  0 }, {  1,  4, 40, 31,  9,  1,  4,  8,  1,  0 },
                                  {  1,  0, 31, 30, 10,  8,  4,  8,  1,  0 }, {  1,  0,  1, 24,  9, 10,  2, 10,  1,  0 } } } } },
    { "Square Synth",   { 5, 7, { { {  2,  2, 39, 21,  8,  3,  5,  6,  0,  0 }, {  1,  0,  2, 22,  0,  2,  0,  9,  0,  1 },
                                  {  4,  0, 13, 20,  0,  0,  0,  9,  0,  0 }, {  2,  1, 11, 26,  6,  0,  0,  9,  0,  0 } } } } },
    { "Space Harp",     { 4, 7, { { {  3,  4, 19, 15, 19,  3,  3,  6,  0,  0 }, {  3, -1,  8, 27,  8,  6,  7,  6,  0,  0 },
                                  {  2, -1, 14, 19, 17,  6,  8,  6,  0,  0 }, {  2, -3,  0, 27, 14,  4,  5,  6,  0,  1 } } } } },
    { "Log Bass",       { 5, 4, { { {  4, -1, 20, 29, 18, 11,  6,  8,  2,  0 }, {  2,  0,  0, 31, 13, 10,  3,  7,  2,  0 },
                                  {  1,  1, 53, 16, 11,  5,  5,  6,  0,  0 }, {  1,  2,  8, 29, 15, 17,  0,  7,  2,  0 } } } } },
    { "Hollow Bass",    { 2, 5, { { {  4,  1, 27, 30, 15, 13, 13,  8,  2,  0 }, {  4,  0, 47, 27,  6, 11,  4,  6,  0,  1 },
                                  { 11, -6, 30, 25, 23, 13, 11,  8,  2,  0 }, {  1, -1,  0, 28, 12,  9,  2,  7,  1,  0 } } } }, 3.0f },
    { "Mono Bass",      { 0, 4, { { {  1, -3, 38, 29,  0,  0,  0,  8,  1,  1 }, {  1,  9, 35, 31, 12,  2, 11,  8,  1,  0 },
                                  {  1,  1, 17, 26, 10, 12,  2,  8,  1,  0 }, {  1,  1,  0, 26,  9, 13,  6, 10,  1,  0 } } } }, 1.0f },
    { "Buzz Bass",      { 3, 6, { { {  3,  0, 27, 31,  9,  6,  3,  8,  1,  0 }, {  2, -5, 10, 23, 17,  1,  7,  6,  0,  0 },
                                  {  1, -8, 34, 23,  3,  1,  0,  7,  0,  0 }, {  1,  0,  0, 26,  9, 13,  3, 10,  1,  0 } } } }, 2.0f },
    { "Saw Bass",       { 3, 7, { { {  1,  0, 28, 31, 12,  2,  6,  6,  1,  0 }, {  1, -1, 19, 23,  9,  7,  7,  7,  1,  0 },
                                  {  1,  3, 34, 23, 13, 13,  4,  8,  1,  0 }, {  1,  2,  0, 22,  8, 21,  2, 10,  1,  0 } } } }, 2.0f },
    { "Dark Metal",     { 5, 4, { { {  2,  0, 20, 22,  4,  0,  0,  9,  0,  1 }, {  1,  0, 16, 13,  2,  1,  0,  8,  0,  0 },
                                  {  5,  0, 19, 11, 16,  6,  7,  6,  0,  0 }, {  4,  3,  0, 19, 11,  1,  2,  8,  0,  0 } } } }, 2.0f },
    { "Simple Keys",    { 5, 7, { { {  1,  6, 34, 17,  4,  2,  4,  5,  0,  0 }, {  1,  2,  0, 29,  6,  6,  0,  8,  0,  0 },
                                  {  6, 10, 18, 30, 16, 11,  9,  6,  0,  1 }, {  1,  1, 10, 20,  8,  1,  3,  6,  0,  0 } } } }, -1.0f },
    { "Quartz Keys",    { 5, 5, { { {  0, -5, 36, 31, 13,  6,  5,  8,  1,  1 }, {  3,  0,  6, 28, 11,  9,  1,  6,  0,  1 },
                                  {  4, -1, 11, 16,  8,  2,  6,  7,  0,  0 }, {  1, -1,  0, 22,  6, 10,  2,  8,  0,  1 } } } }, 3.0f },
    { "Medieval Lute",  { 6, 7, { { {  3, -3, 18, 30, 15, 10,  3,  6,  0,  0 }, {  3, -5,  1, 20, 14, 12,  6,  6,  0,  1 },
                                  {  4, -1,  9, 22,  8,  0,  6,  7,  0,  0 }, {  1,  1,  0, 31,  9,  8,  9, 10,  1,  0 } } } }, -3.0f },
    { "Cold Metal",     { 5, 3, { { {  2,  2, 16, 15, 20,  8,  3,  6,  0,  1 }, {  3,  2, 18, 19,  9,  4,  7,  6,  0,  0 },
                                  {  6,  0,  7, 21,  7,  0,  7,  6,  0,  0 }, {  2, -3,  0, 27, 15,  6,  5,  6,  0,  0 } } } } },
    { "Soft Swell",     { 4, 3, { { { 10,  3, 62, 20, 15,  4,  8,  6,  0,  0 }, {  0, -4, 31, 28, 12,  4,  2,  8,  1,  0 },
                                  {  1, -2, 16, 27, 14, 10,  0,  6,  0,  0 }, {  1, -3,  0, 14,  7, 10,  3, 10,  1,  0 } } } }, 3.0f },
    { "Glass Strings",  { 4, 3, { { {  3,  3, 24, 28,  1,  0,  3,  6,  0,  0 }, {  3,  3,  1, 14,  0,  8,  1,  6,  0,  0 },
                                  {  2, -12, 23, 31,  8,  0,  1,  7,  0,  1 }, {  2,  0,  0, 30,  0,  2, 10,  6,  0,  1 } } } }, -2.0f },
    { "Soft Glow",      { 7, 7, { { {  3,  2, 18, 15, 25,  1,  2,  6,  0,  0 }, {  4, -3, 11, 27,  7,  4,  0,  6,  0,  0 },
                                  {  8, -2, 21, 23,  4,  3,  7,  6,  0,  0 }, {  2,  0,  0, 24, 19,  4,  6,  6,  0,  0 } } } }, 2.0f },
    { "Steel Pad",      { 7, 5, { { {  3, -2,  0, 29, 15,  1,  0,  6,  0,  1 }, {  4, -7, 13, 22, 10,  5,  0,  6,  0,  1 },
                                  {  1,  6,  0, 18,  0,  9,  4,  6,  0,  1 }, {  3,  4, 55, 14, 12,  4,  6,  6,  0,  1 } } } }, -1.0f },
    { "Slow Chorus",    { 5, 7, { { {  1,  5, 22, 30,  9,  0,  0,  7,  0,  1 }, {  1, -5,  0, 15,  0,  2,  0,  8,  0,  0 },
                                  {  5,  7, 46, 24,  1,  8,  7,  6,  0,  1 }, {  2,  6,  5, 28,  5,  0,  0,  8,  0,  0 } } } }, -4.0f },
    { "Bright Brass",   { 4, 0, { { {  1,  5, 23, 27,  1,  4,  3,  6,  0,  1 }, {  3, -2,  0, 24,  2,  4,  1,  6,  0,  0 },
                                  {  4,  0, 16, 17,  2,  0,  1,  9,  0,  0 }, {  8,  1,  4, 18,  0,  0,  0,  9,  0,  0 } } } }, -2.0f },
    { "Drone Reed",     { 5, 7, { { {  2, -4, 24, 25,  8, 11,  6,  6,  0,  0 }, { 15, -3,  0, 31, 15,  3,  0,  6,  0,  0 },
                                  {  0,  3, 33, 21,  2,  2,  4,  6,  0,  1 }, {  1, -5,  3, 25, 14,  1,  0,  6,  0,  0 } } } }, -3.0f },
    { "Wasp Lead",      { 5, 6, { { {  2,  4, 25, 31,  4,  2,  0,  7,  0,  1 }, {  1, -10,  4, 28,  9,  2,  0,  8,  0,  1 },
                                  {  4, -3, 14, 26,  6,  4,  0,  6,  0,  1 }, {  1,  3,  0, 26,  0,  1,  1,  8,  0,  0 } } } }, -3.0f },
    { "Nasal Lead",     { 6, 7, { { {  6,  1, 20, 30,  1,  9,  5,  6,  0,  0 }, {  6, -2,  0, 11, 13,  3,  1,  6,  0,  0 },
                                  {  6, -4, 50, 25,  2,  7,  7,  6,  0,  1 }, {  1, -1,  0, 27,  3,  0,  6,  6,  0,  0 } } } }, -4.0f },
    { "Old Radio",      { 1, 2, { { {  0,  4, 30, 23,  1,  0,  0,  9,  0,  0 }, {  1,  5, 47, 29,  4,  0,  3,  6,  0,  1 },
                                  { 11,  9, 59, 30,  0, 16,  1,  6,  0,  0 }, {  1,  4,  0, 22,  2,  0,  4,  8,  0,  1 } } } }, 5.0f },
    { "Techno Blip",    { 2, 1, { { {  5, -2, 33, 21, 10,  8,  6,  6,  0,  0 }, {  0,  3, 19, 29,  3,  9,  2,  6,  0,  1 },
                                  {  6, -2, 24, 28, 17, 21,  6,  7,  2,  0 }, {  3, -2,  0, 27, 14,  1, 15,  6,  0,  0 } } } }, 3.0f },
} };

namespace
{
int attenuationFor (float velocity) { return std::clamp ((int) std::lround ((1.0f - velocity) * 8.0f), 0, 15); }    // 3 dB steps

// Splits a pitch into the chip's octave block and frequency number.
struct FreqWord { int block, fnum; };
FreqWord frequencyWord (double fnum, int maximum)
{
    int block = 0;
    while (fnum > maximum && block < 7) { fnum *= 0.5; ++block; }
    while (fnum > maximum) fnum *= 0.5;                         // beyond the chip's range (low chip clocks): fold down an octave
    return { block, std::max (0, (int) std::lround (fnum)) };
}
int moved (int value, float by, int lowest, int highest) { return std::clamp ((int) std::lround ((float) value + by), lowest, highest); }
// Envelopes: up is longer or louder, so a lower number for the chip. An attack rate of 0 would never start, so only the knob can choose it.
template <typename Op> void moveEnvelope (Op& o, int target, float change, int fastest)
{
    using L = ShapeParams::AliasLfo;
    if (target == L::attackTime)        o.attack = moved (o.attack, (float) -fastest * change, std::min (1, o.attack), fastest);
    else if (target == L::decayTime)    o.decay = moved (o.decay, (float) -fastest * change, 0, fastest);
    else if (target == L::sustainLevel) o.sustainLevel = moved (o.sustainLevel, -15 * change, 0, 15);
    else if (target == L::releaseTime)  o.release = moved (o.release, -15 * change, 0, 15);
}
uint32_t ratioFor (float semitones) { return semitones == 0 ? 0x10000u : (uint32_t) std::lround (65536.0 * std::exp2 ((double) semitones / 12.0)); }     // 16.16
double hertz (float note) { return 440.0 * std::exp2 ((note - 69.0) / 12.0); }
} // namespace

// ---- Chips ------------------------------------------------------------------------------------
void OpllChip::clear() { reset(); shadow.fill (-1); }

void OpllChip::set (int reg, int value)
{
    if (shadow[(size_t) reg] == value) return;
    shadow[(size_t) reg] = value;
    write_address ((uint8_t) reg);
    write_data ((uint8_t) value);
}

float OpllChip::channel (int index)
{
    output_data out;
    m_fm.output (out.clear(), 5, 256, 1u << index);             // 9-bit DAC
    return (float) (out.data[0] + out.data[1]) / 256.0f;
}

// ymfm's output_rhythm_ch6-8 with the two drums of each channel kept separate. Where a pair would
// clip at the DAC's limit, both are turned down so that they still add up to the clipped value.
void OpllChip::rhythm (float* out)
{
    using ymfm::bitfield;
    const auto* hatSnare = m_fm.debug_channel (7);
    const auto* tomCymbal = m_fm.debug_channel (8);
    const uint32_t a = hatSnare->op_phase (0), b = tomCymbal->op_phase (1);
    const uint32_t select = (bitfield (a, 2) ^ bitfield (a, 7)) | (bitfield (a, 3) ^ bitfield (b, 5)) | (bitfield (b, 5) ^ bitfield (b, 3));
    const uint32_t noise = bitfield (m_fm.regs().noise_state(), 0);
    const auto volume = [this] (const auto* channel, uint32_t op, uint32_t phase)
    { return channel->debug_operator (op)->compute_volume (phase, m_fm.regs().lfo_am_offset (channel->choffs())) >> 5; };
    const auto add = [] (float& first, float& second, int x, int y)
    {
        const int sum = x + y, clipped = std::clamp (sum, -257, 256);
        const float share = sum == clipped ? (float) x : (float) x * (float) clipped / (float) sum;
        first += share / 128.0f;
        second += ((float) clipped - share) / 128.0f;
    };

    out[0] += channel (6);
    add (out[1], out[2], volume (hatSnare, 1, (0x100u << bitfield (a, 8)) ^ (noise << 8)),
                         volume (hatSnare, 0, (select << 9) | (0xd0u >> (2 * (noise ^ select)))));
    add (out[3], out[4], volume (tomCymbal, 0, tomCymbal->op_phase (0)),
                         volume (tomCymbal, 1, ymfm::opll_registers::CYMBAL_PHASE | (select << 9)));
}

void OpqChip::clear() { reset(); shadow.fill (-1); }

void OpqChip::set (int reg, int value)
{
    // 40-5F holds both detune and multiple, selected by the data's top bit.
    const int slot = reg + ((reg & 0xe0) == 0x40 && (value & 0x80) ? 0x100 : 0);
    if (shadow[(size_t) slot] == value) return;
    shadow[(size_t) slot] = value;
    write ((uint32_t) reg, (uint8_t) value);
}

float OpqChip::channel (int index)
{
    output_data out;
    m_fm.output (out.clear(), 0, 32767, 1u << index);
    out.roundtrip_fp();                                         // the YM3012's floating-point DAC
    return (float) out.data[0] / 8192.0f;
}

// ---- YM2413 melody ----------------------------------------------------------------------------
std::array<uint8_t, 8> OpllPatch::toRegisters() const
{
    const auto flags = [] (const OpllOperator& o)
    { return (o.tremolo ? 0x80 : 0) | (o.vibrato ? 0x40 : 0) | (o.held ? 0x20 : 0) | (o.keyScaleRate ? 0x10 : 0) | o.mult; };
    return { (uint8_t) flags (mod), (uint8_t) flags (car),
             (uint8_t) ((mod.keyScaleLevel << 6) | modLevel),
             (uint8_t) ((car.keyScaleLevel << 6) | (car.halfSine ? 0x10 : 0) | (mod.halfSine ? 0x08 : 0) | feedback),
             (uint8_t) ((mod.attack << 4) | mod.decay), (uint8_t) ((car.attack << 4) | car.decay),
             (uint8_t) ((mod.sustainLevel << 4) | mod.release), (uint8_t) ((car.sustainLevel << 4) | car.release) };
}

OpllPatch OpllPatch::fromRegisters (const std::array<uint8_t, 8>& r)
{
    OpllPatch p;
    const auto op = [&r] (OpllOperator& o, size_t i)
    {
        o.tremolo = r[i] & 0x80; o.vibrato = r[i] & 0x40; o.held = r[i] & 0x20; o.keyScaleRate = r[i] & 0x10; o.mult = r[i] & 15;
        o.keyScaleLevel = r[2 + i] >> 6;
        o.attack = r[4 + i] >> 4;       o.decay = r[4 + i] & 15;
        o.sustainLevel = r[6 + i] >> 4; o.release = r[6 + i] & 15;
    };
    op (p.mod, 0);
    op (p.car, 1);
    p.modLevel = r[2] & 63;
    p.feedback = r[3] & 7;
    p.mod.halfSine = r[3] & 0x08;
    p.car.halfSine = r[3] & 0x10;
    return p;
}

void OpllCore::reset()
{
    chip.clear();
    delay = {};
    pitch.fill (0);
    keyed.fill (false);
}

void OpllCore::modulate (Params& p, int op, int target, float change)
{
    using L = ShapeParams::AliasLfo;
    auto& o = op == 0 ? p.patch.mod : p.patch.car;
    if (target == L::multiple)     o.mult = moved (o.mult, 15 * change, 0, 15);
    else if (target == L::opPitch) o.pitchMoved += change;
    else if (target == L::level && op == 0) p.patch.modLevel = moved (p.patch.modLevel, 63 * change, 0, 63);
    else if (target == L::level)   p.shape.levelLost = std::max (0.0f, p.shape.levelLost + 48.0f * change);     // the carrier has no level of its own, so its sound is turned down
    else                           moveEnvelope (o, target, change, 15);
}

void OpllCore::setParams (const Params& p)
{
    const auto registers = p.patch.toRegisters();
    for (int i = 0; i < 8; ++i) chip.set (i, registers[(size_t) i]);
    for (int v = 0; v < numVoices; ++v)
    {
        chip.setRatio (2 * v, ratioFor ((float) p.patch.mod.pitch + p.patch.mod.pitchMoved));
        chip.setRatio (2 * v + 1, ratioFor ((float) p.patch.car.pitch + p.patch.car.pitchMoved));
    }
    if (sustain != p.sustain) { sustain = p.sustain; for (int v = 0; v < numVoices; ++v) writeKey (v); }
}

void OpllCore::writeKey (int v) { chip.set (0x20 + v, (sustain ? 0x20 : 0) | (keyed[(size_t) v] ? 0x10 : 0) | (pitch[(size_t) v] >> 8)); }

void OpllCore::keyOn (int v, float velocity)
{
    chip.set (0x30 + v, attenuationFor (velocity));             // instrument 0: the programmable patch
    delay.start (v);
}

void OpllCore::keyOff (int v)
{
    if (delay.cancel (v)) { keyed[(size_t) v] = true; writeKey (v); chip.clock(); }     // very short notes must still sound
    keyed[(size_t) v] = false;
    writeKey (v);
}

void OpllCore::setPitch (int v, float note)
{
    // f = fnum * rate / 2^(19 - block)
    const auto w = frequencyWord (hertz (note) * 524288.0 / (nativeRate * clock), 511);
    pitch[(size_t) v] = (w.block << 9) | w.fnum;
    chip.set (0x10 + v, w.fnum & 0xff);
    writeKey (v);
}

void OpllCore::tick (float* out)
{
    delay.tick ([this] (int v) { keyed[(size_t) v] = true; writeKey (v); });
    chip.clock();
    for (int v = 0; v < numVoices; ++v) out[v] += chip.channel (v);
}

// ---- YM3806 -----------------------------------------------------------------------------------
void OpqCore::reset()
{
    chip.clear();
    delay = {};
    velocity.fill (1.0f);
}

void OpqCore::modulate (Params& p, int op, int target, float change)
{
    using L = ShapeParams::AliasLfo;
    auto& o = p.patch.ops[(size_t) std::clamp (op, 0, 3)];
    if (target == L::multiple)     o.mult = moved (o.mult, 15 * change, 0, 15);
    else if (target == L::opPitch) o.pitchMoved += change;
    else if (target == L::level)   o.level = moved (o.level, 127 * change, 0, 127);
    else if (target == L::detune)  o.detune = moved (o.detune, 62 * change, -31, 31);
    else if (target == L::sustainFade) o.sustainRate = moved (o.sustainRate, -31 * change, 0, 31);
    else                           moveEnvelope (o, target, change, 31);
}

void OpqCore::setParams (const Params& p)
{
    params = p;
    chip.set (0x04, p.lfoRate | (p.lfoPitch > 0 || p.lfoAmp > 0 ? 0 : 0x08));
    for (int v = 0; v < numVoices; ++v) writeVoice (v);
}

void OpqCore::writeVoice (int v)
{
    const auto& patch = params.patch;
    chip.set (0x10 + v, 0xc0 | (patch.feedback << 3) | patch.algorithm);
    chip.set (0x18 + v, (params.reverb ? 0x80 : 0) | (params.lfoPitch << 4) | params.lfoAmp);

    for (int i = 0; i < 4; ++i)
    {
        const auto& op = patch.ops[(size_t) i];
        const bool carrier = (opqCarriers[patch.algorithm] >> i) & 1;
        const int softer = (int) std::lround ((1.0f - velocity[(size_t) v]) * (carrier ? 32.0f : 12.0f));     // 0.75 dB steps
        const int reg = i * 8 + v;
        chip.set (0x40 + reg, 0x20 + op.detune);
        chip.set (0x40 + reg, 0x80 | op.mult);
        chip.setRatio (reg, ratioFor ((float) op.pitch + op.pitchMoved));
        chip.set (0x60 + reg, std::min (127, op.level + softer));
        chip.set (0x80 + reg, (op.keyScaleRate << 6) | op.attack);
        chip.set (0xa0 + reg, (op.tremolo ? 0x80 : 0) | (op.wave << 6) | op.decay);
        chip.set (0xc0 + reg, op.sustainRate);
        chip.set (0xe0 + reg, (op.sustainLevel << 4) | op.release);
    }
}

void OpqCore::keyOn (int v, float newVelocity)
{
    velocity[(size_t) v] = newVelocity;
    writeVoice (v);
    delay.start (v);
}

void OpqCore::keyOff (int v)
{
    if (delay.cancel (v)) { chip.key (v, true); chip.clock(); }
    chip.key (v, false);
}

void OpqCore::setPitch (int v, float note)
{
    // f = fnum * 2^block * rate / 2^22, separately for operators 2+4 (20/30) and 1+3 (28/38)
    for (const int pair : { 0, 8 })
    {
        const auto w = frequencyWord (hertz (note + (pair ? params.pairOffset : 0.0f)) * 4194304.0 / (nativeRate * clock), 4095);
        chip.set (0x20 + pair + v, (w.block << 4) | (w.fnum >> 8));
        chip.set (0x30 + pair + v, w.fnum & 0xff);
    }
}

void OpqCore::tick (float* out)
{
    delay.tick ([this] (int v) { chip.key (v, true); });
    chip.clock();
    for (int v = 0; v < numVoices; ++v) out[v] += chip.channel (v);
}

// ---- YM2413 rhythm mode -----------------------------------------------------------------------
namespace { enum { hatBit = 0x01, cymbalBit = 0x02, tomBit = 0x04, snareBit = 0x08, kickBit = 0x10, rhythmMode = 0x20 }; }

void FmDrumCore::reset()
{
    chip.clear();
    chip.set (0x0e, rhythmMode);
    loaded.fill (0xff);
    attenuation.fill (0);
    keys = pending = delay = 0;
    playing = pitched = Drum::tomMid;
}

void FmDrumCore::tune (int channel, float hz)
{
    const auto w = frequencyWord (hz * 524288.0 / (nativeRate * clock), 511);
    chip.set (0x10 + channel, w.fnum & 0xff);
    chip.set (0x20 + channel, (w.block << 1) | (w.fnum >> 8));
}

void FmDrumCore::setParams (const Params& p)
{
    params = p;
    // Overwrite the drum half of the instrument ROM: 3 channels x 8 registers.
    std::array<uint8_t, 144> rom {};
    const auto pack = [&rom] (int channel, const FmDrumOperator& m, const FmDrumOperator& c, int modLevel, int feedback)
    {
        uint8_t* r = rom.data() + 8 * (15 + channel);
        r[0] = (uint8_t) m.mult;                               r[1] = (uint8_t) c.mult;
        r[2] = (uint8_t) modLevel;                             r[3] = (uint8_t) ((c.halfSine ? 0x10 : 0) | (m.halfSine ? 0x08 : 0) | feedback);
        r[4] = (uint8_t) ((m.attack << 4) | m.decay);          r[5] = (uint8_t) ((c.attack << 4) | c.decay);
        r[6] = (uint8_t) ((m.sustainLevel << 4) | m.release);  r[7] = (uint8_t) ((c.sustainLevel << 4) | c.release);
    };
    pack (0, p.kickMod, p.kick, p.kickMod.level, p.kickFeedback);
    pack (1, p.hat, p.snare, 0, 0);
    const auto& tomNow = playing == Drum::tomLow ? p.tomLow : playing == Drum::tomHigh ? p.tomHigh : p.tom;
    pack (2, tomNow, p.cymbal, 0, 0);
    if (! std::equal (loaded.begin(), loaded.end(), rom.begin() + 120))
    {
        std::copy_n (rom.begin() + 120, 24, loaded.begin());
        chip.set_instrument_data (rom.data());
        chip.invalidate_caches();
    }

    // Base pitches are the ones Yamaha's application manual recommends.
    const auto semis = [] (float s) { return std::exp2 (s / 12.0f); };
    tune (6, 98.5f * semis (p.kickTune));
    tune (7, 127.4f * semis (p.snareTune));
    tune (8, 42.5f * semis (pitched == Drum::tomLow ? p.tomLowTune : pitched == Drum::tomHigh ? p.tomHighTune : p.tomTune));
    const auto level = [this] (int i, const FmDrumOperator& o) { return std::min (15, attenuation[(size_t) i] + o.level); };
    chip.set (0x36, level (0, p.kick));
    chip.set (0x37, (level (1, p.hat) << 4) | level (2, p.snare));
    chip.set (0x38, (level (3, tomNow) << 4) | level (4, p.cymbal));
}

int FmDrumCore::trigger (Drum d, float velocity)
{
    int bit = 0, voice = kick;
    size_t slot = 0;
    switch (d)
    {
        case Drum::kick:                                    bit = kickBit;   slot = 0; voice = kick; break;
        case Drum::hatClosed:                               bit = hatBit;    slot = 1; voice = hat; break;
        case Drum::snare: case Drum::rim: case Drum::clap:  bit = snareBit;  slot = 2; voice = snare; break;
        case Drum::tomLow: case Drum::tomMid: case Drum::tomHigh: bit = tomBit; slot = 3; voice = tom; playing = pitched = d; break;
        case Drum::hatOpen: case Drum::cymbal:              bit = cymbalBit; slot = 4; voice = cymbal; pitched = Drum::tomMid; break;
        case Drum::none:                                    return -1;
    }
    attenuation[slot] = attenuationFor (velocity);
    setParams (Params (params));
    keys &= ~bit;
    chip.set (0x0e, rhythmMode | keys);
    pending |= bit;
    delay = 2;
    return voice;
}

void FmDrumCore::tick (float* out)
{
    if (delay > 0 && --delay == 0)
    {
        keys |= pending;
        pending = 0;
        chip.set (0x0e, rhythmMode | keys);
    }
    chip.clock();
    float drums[numVoices] {};
    chip.rhythm (drums);
    for (int v = 0; v < numVoices; ++v) out[v] += drums[v] * 0.35f;                 // the rhythm output runs hot
}
} // namespace psr
