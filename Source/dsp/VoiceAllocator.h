// Note bookkeeping shared by the melodic engines (including the sustain pedal).
#pragma once
#include <array>
#include <cstdint>

namespace psr
{
template <int N>
class VoiceAllocator
{
public:
    struct Voice
    {
        int note = -1;          // last note played; kept through release so pitch stays put
        float velocity = 0.0f;
        bool gate = false;      // sounding: key down, or held by the pedal
        bool keyDown = false;
        uint32_t stamp = 0;     // time of last note-on / release, for stealing
    };

    int noteOn (int note, float velocity, int limit = N)
    {
        int best = -1;
        for (int i = 0; i < limit && best < 0; ++i)        // the same key retriggers its own voice
            if (voices[(size_t) i].gate && voices[(size_t) i].note == note) best = i;
        if (best < 0) best = oldest (limit, false);
        if (best < 0) best = oldest (limit, true);
        voices[(size_t) best] = { note, velocity, true, true, ++clock };
        return best;
    }

    template <typename Release>
    void noteOff (int note, Release&& release)
    {
        for (int i = 0; i < N; ++i)
        {
            auto& v = voices[(size_t) i];
            if (! v.keyDown || v.note != note) continue;
            v.keyDown = false;
            if (! pedal) stop (i, release);
        }
    }

    template <typename Release>
    void setPedal (bool down, Release&& release)
    {
        pedal = down;
        if (down) return;
        for (int i = 0; i < N; ++i)
            if (voices[(size_t) i].gate && ! voices[(size_t) i].keyDown) stop (i, release);
    }

    void reset() { voices.fill ({}); pedal = false; clock = 0; }

    Voice& operator[] (int i) { return voices[(size_t) i]; }

private:
    template <typename Release>
    void stop (int i, Release&& release)
    {
        voices[(size_t) i].gate = false;
        voices[(size_t) i].stamp = ++clock;
        release (i);
    }

    int oldest (int limit, bool gated) const
    {
        int best = -1;
        for (int i = 0; i < limit; ++i)
            if (voices[(size_t) i].gate == gated
                && (best < 0 || voices[(size_t) i].stamp < voices[(size_t) best].stamp)) best = i;
        return best;
    }

    std::array<Voice, N> voices {};
    uint32_t clock = 0;
    bool pedal = false;
};
} // namespace psr
