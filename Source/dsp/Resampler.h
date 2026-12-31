// Takes a chip from its native rate to the host rate. How cleanly it does so is a sound
// control: band-limited, band-limited with a deliberate leak, or not filtered at all.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>

namespace psr
{
constexpr float kPi = 3.14159265358979323846f;

enum class ResampleMode { clean, linear, stepped };

template <int Channels>
class Resampler
{
public:
    // leak 0..1 opens the anti-alias filter past Nyquist, letting progressively more fold back.
    void configure (double nativeRate, double clock, double outRate, ResampleMode newMode, float leak)
    {
        const double full = nativeRate / outRate;
        step = full * clock;
        mode = newMode;
        const double clean = std::min (1.0, 1.0 / step) * 0.92;
        cutoff = (float) (clean * std::pow (2.0 / clean, (double) leak));
        half = std::clamp ((int) std::ceil (crossings / cutoff), 2, maxTaps / 2);
        // Every mode is as late as the clean one at full clock, so that they can be mixed. Only a slow, clean chip needs longer.
        delay = std::clamp ((int) std::lround (std::ceil (crossings * std::max (1.0, full) / 0.92) * clock), 1, maxTaps / 2);
        if (mode == ResampleMode::clean) delay = std::max (delay, half);
    }

    // Lines this one up with another that has been running on the same clock.
    void follow (const Resampler& other) { history = other.history; write = other.write; frac = other.frac; }

    void reset()
    {
        for (auto& h : history) h.fill (0.0f);
        write = 0;
        frac = 0.0;
    }

    // tick (float* frame) must add one native-rate sample to each channel of a zeroed frame.
    template <typename Tick>
    void next (Tick&& tick, float* out)
    {
        for (frac += step; frac >= 1.0; frac -= 1.0)
        {
            float frame[Channels] {};
            tick (frame);
            write = (write + maxTaps - 1) % maxTaps;       // newest first, mirrored so reads never wrap
            for (int c = 0; c < Channels; ++c)
                history[(size_t) c][(size_t) write] = history[(size_t) c][(size_t) (write + maxTaps)] = frame[c];
        }
        read (*this, out);
    }

    // What 'source' has just been given, heard with this one's settings.
    void read (const Resampler& source, float* out) const
    {
        const auto& history = source.history;
        const int write = source.write;
        const float t = (float) source.frac;
        if (mode != ResampleMode::clean)
        {
            for (int c = 0; c < Channels; ++c)
            {
                const float* h = history[(size_t) c].data() + write + delay - 1;
                out[c] = mode == ResampleMode::stepped ? h[1] : h[1] + t * (h[0] - h[1]);
            }
            return;
        }

        std::array<float, maxTaps> weights;
        float sum = 0.0f;
        const int taps = half * 2;
        for (int i = 0; i < taps; ++i)
        {
            const float at = std::abs ((float) (half - i) - t) * cutoff * (float) resolution;
            const int k = (int) at;
            const float w = k >= tableSize ? 0.0f : table[(size_t) k] + (at - (float) k) * (table[(size_t) k + 1] - table[(size_t) k]);
            weights[(size_t) i] = w;
            sum += w;
        }
        const float norm = 1.0f / sum;
        for (int c = 0; c < Channels; ++c)
        {
            const float* h = history[(size_t) c].data() + write + delay - half;
            float acc = 0.0f;
            for (int i = 0; i < taps; ++i) acc += h[i] * weights[(size_t) i];
            out[c] = acc * norm;
        }
    }

private:
    static constexpr int crossings = 8, resolution = 512, tableSize = crossings * resolution, maxTaps = 256;
    using Table = std::array<float, tableSize + 1>;
    static const Table& windowedSinc()                          // shared by every instance
    {
        static const Table shared = []
        {
            Table t {};
            for (int i = 0; i <= tableSize; ++i)
            {
                const double u = (double) i / resolution, x = u * 3.14159265358979323846, w = x / crossings;
                const double sinc = i == 0 ? 1.0 : std::sin (x) / x;
                t[(size_t) i] = (float) (sinc * (0.42 + 0.5 * std::cos (w) + 0.08 * std::cos (2.0 * w)));
            }
            return t;
        }();
        return shared;
    }
    const Table& table = windowedSinc();
    std::array<std::array<float, maxTaps * 2>, Channels> history {};
    double step = 1.0, frac = 0.0;
    float cutoff = 0.92f;
    int half = 9, delay = 9, write = 0;
    ResampleMode mode = ResampleMode::clean;
};

// First-order high-pass: the AC coupling found on every one of these boards.
struct DcBlocker
{
    void prepare (double sampleRate, float hz = 12.0f) { r = std::exp (-2.0f * kPi * hz / (float) sampleRate); reset(); }
    void reset() { x1 = y1 = 0.0f; }
    float operator() (float x)
    {
        const float y = x - x1 + r * y1;
        x1 = x;
        y1 = std::abs (y) < 1e-15f ? 0.0f : y;
        return y;
    }
    float r = 0.999f, x1 = 0.0f, y1 = 0.0f;
};
} // namespace psr
