#pragma once
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace appbridge::ratcast {
enum class PushResult {ok,full,closed,busy};

// Serialized producer (OBS A/V interleaver), single consumer. Slots are
// published with release/acquire; no allocation or mutex on either hot path.
// close() can race an in-flight copy; drained() waits for its publication.
template<class T,std::size_t N> class PacketQueue {
    static_assert(N>0);
    static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
    static_assert(std::atomic<unsigned>::is_always_lock_free);
    static constexpr unsigned writing=1,closed=2;
    std::array<T,N> slots;
    alignas(64) std::atomic<std::uint64_t> head{0};
    alignas(64) std::atomic<std::uint64_t> tail{0};
    alignas(64) std::atomic<unsigned> gate{0};
public:
    // Callbacks must not throw or retain slot references.
    template<class Fill> PushResult push(Fill&& fill) noexcept {
        unsigned expected=0;
        if(!gate.compare_exchange_strong(expected,writing,std::memory_order_acq_rel))
            return expected&closed?PushResult::closed:PushResult::busy;
        const auto h=head.load(std::memory_order_relaxed);
        const auto t=tail.load(std::memory_order_acquire);
        if(h-t>=N){
            gate.fetch_and(~writing,std::memory_order_release);
            return PushResult::full;
        }
        fill(slots[h%N]);
        head.store(h+1,std::memory_order_release);
        gate.fetch_and(~writing,std::memory_order_release);
        return PushResult::ok;
    }
    template<class Read> bool pop(Read&& read) noexcept {
        const auto t=tail.load(std::memory_order_relaxed);
        if(t==head.load(std::memory_order_acquire))return false;
        read(slots[t%N]);
        tail.store(t+1,std::memory_order_release);
        return true;
    }
    void close() noexcept {gate.fetch_or(closed,std::memory_order_acq_rel);}
    bool drained() const noexcept {
        return gate.load(std::memory_order_acquire)==closed &&
               tail.load(std::memory_order_relaxed)==head.load(std::memory_order_acquire);
    }
};
}
