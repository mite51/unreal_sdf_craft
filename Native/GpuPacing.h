#pragma once

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>

// One game-thread publisher and up to two CUDA submitters per world.
// Workers only read the packed timestamp and delay, never the frame history.
class GpuPacing {
    static constexpr unsigned FixedUs = 1000;
    static constexpr uint64_t MaxAgeMs = 100;
    static constexpr uint64_t Round = 1ull << 32;
    std::atomic<uint64_t> sample{0};
    std::atomic<uint64_t> totals{0};
    // Only the tile producer opens/closes a batch. Unreal can take over
    // pacing for that batch while it is issuing a temporary frame limit.
    enum class Batch : uint8_t { Idle, Active, Limited };
    std::atomic<Batch> batch{Batch::Idle};
    std::atomic<uint64_t> headroom{0};
    float previous = 0;
    uint64_t last = 0;
    const bool adaptive;
public:
    explicit GpuPacing(bool enabled=true) : adaptive(enabled) {}

    static uint64_t nowMs() {
        using namespace std::chrono;
        return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
    }

    class AdaptiveBatch {
        GpuPacing& owner;
    public:
        explicit AdaptiveBatch(GpuPacing& p) : owner(p) {
            owner.batch.store(Batch::Active,std::memory_order_relaxed);
        }
        AdaptiveBatch(const AdaptiveBatch&) = delete;
        AdaptiveBatch& operator=(const AdaptiveBatch&) = delete;
        ~AdaptiveBatch() { owner.batch.store(Batch::Idle,std::memory_order_relaxed); }
    };

    bool tryLimitFrame() {
        Batch expected=Batch::Active;
        return batch.compare_exchange_strong(expected,Batch::Limited,std::memory_order_relaxed)
            || expected==Batch::Limited;
    }

    bool framePaced(uint64_t now) const {
        if (batch.load(std::memory_order_relaxed)!=Batch::Limited) return false;
        const auto stamp=headroom.load(std::memory_order_relaxed);
        return stamp && now-stamp<=MaxAgeMs;
    }

    unsigned publish(float ms, uint64_t now) {
        // Keep the old worker waits when graphics already exceeds the
        // 120 Hz budget. Two healthy samples are required to relax them.
        const bool healthy=adaptive && ms>0 && ms<1000.f/120 && previous>0 &&
                           previous<1000.f/120 && now-last<=MaxAgeMs;
        headroom.store(healthy ? now : 0,std::memory_order_relaxed);
        unsigned us = FixedUs;
        if (!(ms > 0) || !std::isfinite(ms)) {
            previous = 0;
        } else {
            if (adaptive && previous > 0 && now - last <= MaxAgeMs) {
                // React to a heavy frame immediately. Require two lighter
                // samples before reducing the pause. Leave headroom below
                // the 8.33 ms frame budget for delayed GPU timing feedback.
                constexpr float low = 5.5f, high = 7.f;
                const float load = ms > previous ? ms : previous;
                if (load < high)
                    us = load <= low ? 0 : unsigned((load-low)*FixedUs/(high-low));
            }
            previous = ms;
        }
        last = now;
        sample.store((now << 16) | us, std::memory_order_relaxed);
        return us;
    }

    unsigned request(uint64_t now) {
        const uint64_t value = sample.load(std::memory_order_relaxed);
        const unsigned us = !value || now - (value >> 16) > MaxAgeMs
                          ? FixedUs : unsigned(value & 0xffff);
        // Keep counts and microseconds in one exchange so a concurrent tick
        // cannot charge the pause to a different frame than its round.
        totals.fetch_add(Round + us, std::memory_order_relaxed);
        return us;
    }

    void collect(uint32_t& rounds, uint32_t& requested) {
        const uint64_t value = totals.exchange(0, std::memory_order_relaxed);
        rounds = uint32_t(value >> 32);
        requested = uint32_t(value);
    }
};
