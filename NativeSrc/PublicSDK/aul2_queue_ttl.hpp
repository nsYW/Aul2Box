#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <mutex>
#include <utility>

namespace aul2_queue {

// Unified liveness predicate for all bounded generational command queues across
// Aul2Box native plugins (GfxCore, ColorIO, CompKit, ParticleFX, PerfOpt,
// SmartFX, Mesh3D, TextVec).
//
// Semantics:
//   When a command is enqueued at sequence `enqueue_seq`, it remains alive while
//   `(current_seq - enqueue_seq) <= ttl_enqueues`. On the (ttl_enqueues + 1)-th
//   subsequent enqueue, `current_seq - enqueue_seq == ttl_enqueues + 1 > ttl_enqueues`,
//   so enqueue (slot recycling), consume, combine, and pending_count all agree
//   that the command has expired.
inline constexpr bool is_alive(bool active,
                               uint64_t current_seq,
                               uint64_t enqueue_seq,
                               uint64_t ttl_enqueues) noexcept {
    return active && current_seq >= enqueue_seq && (current_seq - enqueue_seq) <= ttl_enqueues;
}

inline constexpr bool is_token_alive(bool active,
                                     int32_t slot_token,
                                     int32_t token,
                                     uint64_t current_seq,
                                     uint64_t enqueue_seq,
                                     uint64_t ttl_enqueues) noexcept {
    return token > 0 && slot_token == token && is_alive(active, current_seq, enqueue_seq, ttl_enqueues);
}

struct NoopEvict {
    void operator()(int32_t) const noexcept {}
};

// Canonical bounded, thread-safe generational command queue (ZERO D3D11 calls!).
// Unconsumed tokens auto-expire after kSlotTtlEnqueues so Lua errors never leak slots.
template <typename Cmd,
          uint32_t CapacityBits = 9u,
          uint64_t TtlEnqueues = 256ULL,
          typename EvictPolicy = NoopEvict>
class BoundedCommandQueue {
public:
    static_assert(CapacityBits >= 1u && CapacityBits <= 20u, "CapacityBits must be in [1, 20]");

    static constexpr uint32_t kCapacityBits    = CapacityBits;
    static constexpr uint32_t kCapacity        = 1u << kCapacityBits;
    static constexpr uint32_t kSlotMask        = kCapacity - 1u;
    static constexpr uint32_t kGenMask         = (0x7FFFFFFFu >> kCapacityBits);
    static constexpr uint64_t kSlotTtlEnqueues = TtlEnqueues;
    static constexpr size_t   kMaxPending      = static_cast<size_t>(kSlotTtlEnqueues);

    int32_t enqueue(const Cmd& cmd) { return enqueue_impl(cmd); }
    int32_t enqueue(Cmd&& cmd)      { return enqueue_impl(std::move(cmd)); }

    bool consume(int32_t token, Cmd& out) {
        if (token <= 0) return false;
        std::lock_guard<std::mutex> lk(m_mtx);
        const uint32_t idx = static_cast<uint32_t>(token) & kSlotMask;
        Slot& slot = m_slots[idx];
        if (!is_token_alive(slot.active, slot.token, token, m_seq, slot.enqueue_seq, kSlotTtlEnqueues)) {
            if (slot.active && !is_alive(slot.active, m_seq, slot.enqueue_seq, kSlotTtlEnqueues)) {
                if (slot.token != token && slot.token > 0) {
                    EvictPolicy{}(slot.token);
                }
                slot.cmd    = {};
                slot.active = false;
                slot.token  = 0;
            }
            return false;
        }
        out = std::move(slot.cmd);
        slot.cmd    = {};
        slot.active = false;
        slot.token  = 0;
        return true;
    }

    void clear() {
        std::lock_guard<std::mutex> lk(m_mtx);
        for (auto& s : m_slots) {
            s.cmd    = {};
            s.active = false;
            s.token  = 0;
        }
    }

    int pending_count() const {
        std::lock_guard<std::mutex> lk(m_mtx);
        int cnt = 0;
        for (const auto& s : m_slots) {
            if (is_alive(s.active, m_seq, s.enqueue_seq, kSlotTtlEnqueues)) {
                ++cnt;
            }
        }
        return cnt;
    }

protected:
    struct Slot {
        uint32_t generation  = 0;
        int32_t  token       = 0;
        uint64_t enqueue_seq = 0;
        bool     active      = false;
        Cmd      cmd{};
    };

    mutable std::mutex          m_mtx;
    std::array<Slot, kCapacity> m_slots{};
    uint32_t                    m_cursor = 0;
    uint64_t                    m_seq    = 0;

private:
    template <typename T>
    int32_t enqueue_impl(T&& cmd) {
        std::lock_guard<std::mutex> lk(m_mtx);
        ++m_seq;

        uint32_t chosen = m_cursor & kSlotMask;
        bool found = false;
        for (uint32_t probe = 0; probe < kCapacity; ++probe) {
            const uint32_t idx = (m_cursor + probe) & kSlotMask;
            const Slot& s = m_slots[idx];
            if (!is_alive(s.active, m_seq, s.enqueue_seq, kSlotTtlEnqueues)) {
                chosen = idx;
                found = true;
                break;
            }
        }
        if (!found) {
            uint64_t oldest_seq = (std::numeric_limits<uint64_t>::max)();
            for (uint32_t i = 0; i < kCapacity; ++i) {
                if (m_slots[i].enqueue_seq < oldest_seq) {
                    oldest_seq = m_slots[i].enqueue_seq;
                    chosen = i;
                }
            }
        }

        m_cursor = (chosen + 1u) & kSlotMask;

        Slot& slot = m_slots[chosen];
        if (slot.active && slot.token > 0) {
            EvictPolicy{}(slot.token);
        }
        slot.generation = (slot.generation + 1u) & kGenMask;
        if (slot.generation == 0u) slot.generation = 1u;

        const int32_t token = static_cast<int32_t>((slot.generation << kCapacityBits) | chosen);
        slot.token       = token;
        slot.enqueue_seq = m_seq;
        slot.active      = true;
        slot.cmd         = std::forward<T>(cmd);
        return token;
    }
};

} // namespace aul2_queue
