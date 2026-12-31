// Drum vocabulary shared by the three percussion sources, and its GM mapping.
#pragma once

namespace psr
{
enum class Drum { none, kick, snare, rim, clap, tomLow, tomMid, tomHigh, hatClosed, hatOpen, cymbal };

inline Drum drumForNote (int note)
{
    switch (note)
    {
        case 35: case 36:                               return Drum::kick;
        case 38: case 40:                               return Drum::snare;
        case 37:                                        return Drum::rim;
        case 39:                                        return Drum::clap;
        case 41: case 43: case 64:                      return Drum::tomLow;
        case 45: case 47: case 63: case 61:             return Drum::tomMid;
        case 48: case 50: case 62: case 60:             return Drum::tomHigh;
        case 42: case 44: case 54: case 69: case 70:    return Drum::hatClosed;
        case 46:                                        return Drum::hatOpen;
        case 49: case 51: case 52: case 53: case 55: case 57: case 59: return Drum::cymbal;
        default:                                        return Drum::none;
    }
}
} // namespace psr
