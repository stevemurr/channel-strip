#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace strip {
inline constexpr double pi = 3.14159265358979323846;

struct Stereo { float l = 0, r = 0; };
inline float clean(float x) noexcept { return std::isfinite(x) ? x : 0.f; }
inline float tiny(float x) noexcept { return std::abs(x) < 1.e-20f ? 0.f : x; }
inline double dbToGain(double db) noexcept { return std::pow(10., db/20.); }
// A one-pole coefficient for a time constant, so that `x += k*(goal-x)` closes 63% of the gap in `seconds`.
inline double timeCoefficient(double seconds, double rate) noexcept { return 1-std::exp(-1/(seconds*rate)); }
inline double lowpassCoefficient(double hz, double rate) noexcept { return 1-std::exp(-2*pi*std::min(hz, .45*rate)/rate); }

// Moves `current` toward `goal` and lands on it exactly, so a settled value never keeps a block busy.
inline void follow(double& current, double goal, double coefficient) noexcept {
    if (std::abs(goal-current) < 1e-6) current = goal;
    else current += coefficient*(goal-current);
}

struct Rng {
    uint32_t state = 0x6d2b79f5;
    float next() noexcept { // [0, 1)
        state ^= state << 13; state ^= state >> 17; state ^= state << 5;
        return static_cast<float>(state >> 8) * (1.f / 16777216.f);
    }
    float bipolar() noexcept { return next() * 2.f - 1.f; }
};

// Single-producer, single-consumer triple buffer: the producer always writes a private slot and
// publishes it; the consumer always reads the newest published slot. Neither side ever waits.
template <class T>
class TripleBuffer {
public:
    T& writeSlot() noexcept { return slots_[back_]; }
    void publish() noexcept {
        back_ = static_cast<uint8_t>(middle_.exchange(static_cast<uint8_t>(back_ | dirty), std::memory_order_acq_rel) & 3);
    }
    // Returns true when a newer value than the last call was available.
    bool acquire() noexcept {
        if (!(middle_.load(std::memory_order_acquire) & dirty)) return false;
        front_ = static_cast<uint8_t>(middle_.exchange(front_, std::memory_order_acq_rel) & 3);
        return true;
    }
    const T& readSlot() const noexcept { return slots_[front_]; }
private:
    static constexpr uint8_t dirty = 4;
    std::array<T, 3> slots_ {};
    uint8_t back_ = 0, front_ = 1;
    std::atomic<uint8_t> middle_ {2};
};
} // namespace strip
