// The output as it was a moment ago, for the editor to draw.
#pragma once
#include <juce_dsp/juce_dsp.h>

// Written by the audio thread, read by the editor. A reader can catch a block half written, which a picture doesn't mind.
class OutputTap
{
public:
    static constexpr int size = 8192;
    void push (const float* left, const float* right, int count)
    {
        auto at = written.load (std::memory_order_relaxed);
        for (int i = 0; i < count; ++i) ring[(at++) % size].store (0.5f * (left[i] + right[i]), std::memory_order_relaxed);
        written.store (at, std::memory_order_release);
    }
    juce::uint32 position() const { return written.load (std::memory_order_acquire); }
    void latest (float* out, int count) const                   // oldest first
    {
        const auto at = position() - (juce::uint32) count;
        for (int i = 0; i < count; ++i) out[i] = ring[(at + (juce::uint32) i) % size].load (std::memory_order_relaxed);
    }
    std::atomic<double> rate { 48000.0 };

private:
    std::array<std::atomic<float>, size> ring {};
    std::atomic<juce::uint32> written { 0 };
};

// What the display shows of it.
class OutputAnalysis
{
public:
    static constexpr int order = 12, length = 1 << order, bands = 160;
    static constexpr float lowest = 30.0f, highest = 20000.0f, floorDb = -90.0f, waveSeconds = 0.02f;
    std::vector<float> wave;                                    // starts where the signal rises through 0, so that it holds still
    std::array<float, bands> spectrum;                          // dB, evenly spaced in pitch; a full-scale sine is 0
    float peak = 0.0f;

    OutputAnalysis() { spectrum.fill (floorDb); }
    static float hertz (float band) { return lowest * std::pow (highest / lowest, band / (float) (bands - 1)); }

    void update (const float* x, double rate)                   // 'length' samples
    {
        peak = 0.0f;
        for (int i = 0; i < length; ++i) peak = juce::jmax (peak, std::abs (x[i]));

        const int shown = juce::jlimit (16, length / 2, (int) (rate * waveSeconds)), last = length - shown;
        int start = last;
        float best = 0.0f;
        for (int i = last - 1; i > 0;)                          // of the places where it rises through 0, the one before the highest crest
        {
            if (! (x[i - 1] < 0.0f && x[i] >= 0.0f)) { --i; continue; }
            float crest = 0.0f;
            for (int j = i; j < length && x[j] >= 0.0f; ++j) crest = juce::jmax (crest, x[j]);
            if (crest > best * 1.02f) { best = crest; start = i; }
            --i;
        }
        wave.assign (x + start, x + start + shown);

        std::array<float, 2 * length> f {};
        std::copy_n (x, length, f.begin());
        window.multiplyWithWindowingTable (f.data(), (size_t) length);
        fft.performFrequencyOnlyForwardTransform (f.data(), true);
        const float hz = (float) rate / (float) length;
        for (int b = 0; b < bands; ++b)
        {
            const float from = hertz ((float) b - 0.5f) / hz, to = hertz ((float) b + 0.5f) / hz;
            float level = 0.0f;
            if (from < (float) (length / 2 - 1))
            {
                const auto at = [&] (float bin) { const int i = juce::jlimit (0, length / 2 - 1, (int) bin); return f[(size_t) i] + (bin - (float) i) * (f[(size_t) i + 1] - f[(size_t) i]); };
                level = juce::jmax (at (from), at (juce::jmin (to, (float) (length / 2 - 1))));
                for (int i = (int) std::ceil (from); (float) i <= to && i < length / 2; ++i) level = juce::jmax (level, f[(size_t) i]);
            }
            const float db = juce::jmax (floorDb, juce::Decibels::gainToDecibels (level * 4.0f / (float) length, floorDb));     // Hann halves a sine, and so does the negative half
            spectrum[(size_t) b] = juce::jmax (db, spectrum[(size_t) b] - 4.0f);
        }
    }

private:
    juce::dsp::FFT fft { order };
    juce::dsp::WindowingFunction<float> window { (size_t) length, juce::dsp::WindowingFunction<float>::hann, false };
};
