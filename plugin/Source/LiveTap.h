#pragma once

#include <atomic>
#include <cstdint>
#include <vector>

// The last moments of Inspector's input (before the plugin) and output (after it), for the live view.
// Channel 1 only: a guitar is on one input.
//
// The audio thread writes, with no locks and no allocation. The message thread copies out the newest part, lined
// up by the plugin's latency, and checks afterwards that the audio thread did not write over it meanwhile.
class LiveTap
{
public:
    static constexpr int size = 1 << 16;  // 1.4 s at 48 kHz

    // Audio thread. ---------------------------------------------------------
    // writeInput before the plugin runs, writeOutput after it (same n): together they add n samples.
    void writeInput (const float* in, int n) noexcept
    {
        const auto start = written.load (std::memory_order_relaxed);

        for (int i = 0; i < n; ++i)
            inRing[(size_t) ((start + i) & (size - 1))] = in[i];
    }

    void writeOutput (const float* out, int n) noexcept
    {
        const auto start = written.load (std::memory_order_relaxed);

        for (int i = 0; i < n; ++i)
            outRing[(size_t) ((start + i) & (size - 1))] = out[i];

        written.store (start + n, std::memory_order_release);
    }

    // Any thread: the plugin's latency, so output sample t is paired with input sample t - latency.
    void setLatency (int samples) noexcept  { latency.store (samples); }
    int getLatency() const noexcept         { return latency.load(); }

    // Message thread. -------------------------------------------------------
    // The newest n output samples, and the n input samples that made them. False if there are not enough yet.
    bool read (std::vector<float>& in, std::vector<float>& out, int n) const
    {
        const auto lag = (int64_t) latency.load();
        const auto end = written.load (std::memory_order_acquire);

        if (n + lag > size / 2 || end - n - lag < 0)
            return false;

        in.resize ((size_t) n);
        out.resize ((size_t) n);

        for (int i = 0; i < n; ++i)
        {
            const auto t = end - n + i;
            out[(size_t) i] = outRing[(size_t) (t & (size - 1))];
            in[(size_t) i] = inRing[(size_t) ((t - lag) & (size - 1))];
        }

        // The audio thread keeps going: if it came near the oldest sample we used (it may be in the middle of its next
        // block, so keep half the ring free for that), try again later.
        return written.load (std::memory_order_acquire) - (end - n - lag) <= size / 2;
    }

private:
    std::vector<float> inRing = std::vector<float> ((size_t) size), outRing = std::vector<float> ((size_t) size);
    std::atomic<int64_t> written { 0 };
    std::atomic<int> latency { 0 };
};
