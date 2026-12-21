#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <vector>

namespace apx::dsp
{

/** Fixed-length record of one loudness value per 100 ms step, kept by the
    audio thread so that the loudness radar still shows the whole run after
    the window was closed and opened again. From the Prism meter
    (prism::LoudnessHistory), unchanged apart from being header only.

    Threading: one writer (push, the audio thread) and any number of readers
    (the UI). Nothing allocates or locks after construction. A reader racing
    the writer can at worst see a value that was just overwritten, which a
    display does not notice. clear() only moves the run start (one atomic
    store), so the UI may call it too. */
class LoudnessHistory
{
public:
    /** 60 minutes at 10 points a second. */
    static constexpr int defaultCapacity = 60 * 60 * 10;

    explicit LoudnessHistory (int capacity = defaultCapacity)
        : values (static_cast<size_t> (std::max (1, capacity)))
    {
        for (auto& v : values)
            v.store (0.0f, std::memory_order_relaxed);
    }

    int capacity() const noexcept { return static_cast<int> (values.size()); }

    void push (float value) noexcept
    {
        const auto n = written.load (std::memory_order_relaxed);
        values[static_cast<size_t> (n % values.size())].store (value, std::memory_order_relaxed);
        written.store (n + 1, std::memory_order_release);
    }

    void clear() noexcept { runStart.store (written.load (std::memory_order_acquire), std::memory_order_release); }

    std::uint64_t size() const noexcept
    {
        const auto start = runStart.load (std::memory_order_acquire);
        const auto end = written.load (std::memory_order_acquire);
        return end > start ? end - start : 0;
    }

    /** Copies up to maxPoints of the newest points into dest, oldest first;
        returns how many. firstIndex gets the run index of dest[0]. */
    int readLatest (float* dest, int maxPoints, std::uint64_t& firstIndex) const noexcept
    {
        const auto start = runStart.load (std::memory_order_acquire);
        const auto end = written.load (std::memory_order_acquire);
        const auto cap = static_cast<std::uint64_t> (values.size());
        auto available = std::min (end > start ? end - start : 0, cap);
        const auto count = std::min (available, static_cast<std::uint64_t> (std::max (0, maxPoints)));
        const auto from = end - count;
        for (std::uint64_t i = 0; i < count; ++i)
            dest[i] = values[static_cast<size_t> ((from + i) % cap)].load (std::memory_order_relaxed);
        firstIndex = from - start;
        return static_cast<int> (count);
    }

private:
    std::vector<std::atomic<float>> values;
    std::atomic<std::uint64_t> written { 0 };
    std::atomic<std::uint64_t> runStart { 0 };
};

} // namespace apx::dsp
