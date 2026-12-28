#pragma once
#include <atomic>
#include <cstdint>

// One small, bounded per-DLL receipt table. A synchronous host callback may
// run on a different thread from the Lua caller. Include the entire token so
// reusing a slot cannot return another command's result.
namespace aul2_dispatch {
enum Status : uint32_t { unknown = 0, submitted = 1, unavailable = 2, failed = 3 };
inline std::atomic<uint64_t> receipts[1024]{};
inline std::atomic<uint64_t> failures{0};
// Only a matching receipt produced inside this exact callback permits an
// early presentation. The shared ring can contain a previous generation.
struct LocalSubmission {
    inline static thread_local LocalSubmission* top=nullptr;
    LocalSubmission* previous=top;
    uint32_t token;
    Status status=unknown;
    explicit LocalSubmission(uint32_t t) noexcept : token(t) { top=this; }
    ~LocalSubmission() { top=previous; }
    LocalSubmission(const LocalSubmission&)=delete;
    LocalSubmission& operator=(const LocalSubmission&)=delete;
};
struct Receipt {
    uint32_t id;
    Status status = unavailable;
    explicit Receipt(int token) noexcept : id(uint32_t(token)) {}
    void complete(bool ok) noexcept { status = ok ? submitted : failed; }
    ~Receipt() {
        if (auto* slot=LocalSubmission::top; slot && slot->token==id) slot->status=status;
        if (status != submitted) failures.fetch_add(1, std::memory_order_relaxed);
        receipts[id % 1024].store((uint64_t(id) << 32) | status, std::memory_order_release);
    }
};
inline void query(SCRIPT_MODULE_PARAM* p) {
    if (!p || !p->push_result_int) return;
    uint32_t id = (p->get_param_num && p->get_param_num() && p->get_param_int)
                ? uint32_t(p->get_param_int(0)) : 0;
    const auto r = receipts[id % 1024].load(std::memory_order_acquire);
    p->push_result_int(id && (r >> 32) == id ? int(uint32_t(r)) : 0);
}
}
