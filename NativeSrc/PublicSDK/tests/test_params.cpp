#include <windows.h>
#include "module2.h"
#include "aul2_params.hpp"
#include "aul2_queue_ttl.hpp"
#include "inline_motion.hpp"
#include <cstdio>
#include <vector>

static std::atomic<int> version{1};
static PARAM_TYPE kind=PARAM_TYPE::NIL;
static int type_queries=0;
static volatile double value=0, flag=0;
using Standard=aul2_params::Arguments<version,2>;
using Strict=aul2_params::Arguments<version,2,true>;

#define REQUIRE(x) do { if (!(x)) { std::printf("Failure at line %d\n",__LINE__); return 1; } } while(0)

int main() {
    SCRIPT_MODULE_PARAM p{};
    REQUIRE(Standard::integer(&p,0,42)==42);
    p.get_param_num=[] {return 1;};
    p.get_param_int=[](int) {return 7;};
    p.get_param_type=[](int) {++type_queries; return kind;};
    p.get_param_boolean=[](int) {return false;};
    p.get_param_table_double=[](int,const char* key) {return std::strcmp(key,"has_x")==0?flag:value;};
    REQUIRE(Standard::integer(&p,-1,9)==9 && Standard::integer(&p,1,9)==9);
    REQUIRE(Standard::integer(&p,0,9)==7 && Standard::boolean(&p,0,false));
    REQUIRE(!Standard::table(&p,0) && Standard::table(&p,0,true));
    REQUIRE(type_queries==0);
    version.store(2);
    REQUIRE(Standard::integer(&p,0,9)==9 && Standard::boolean(&p,0,true));
    kind=PARAM_TYPE::BOOLEAN;
    REQUIRE(!Standard::boolean(&p,0,true));
    kind=PARAM_TYPE::TABLE;
    REQUIRE(Standard::table(&p,0));
    kind=PARAM_TYPE::STRING;
    REQUIRE(Standard::integer(&p,0,9)==7 && Strict::integer(&p,0,9)==9);
    REQUIRE(aul2_params::number(&p,0,"x",9)==9);
    flag=1;
    REQUIRE(aul2_params::number(&p,0,"x",9)==0);
    value=1e210;
    REQUIRE(aul2_params::table_float(&p,0,"x",9)==9);
    value=std::numeric_limits<double>::quiet_NaN();
    REQUIRE(aul2_params::number(&p,0,"x",9)==9);
    REQUIRE(aul2_params::table_bool(&p,0,"x",true));

    // Null key & null SCRIPT_MODULE_PARAM guards
    REQUIRE(!Standard::typed(nullptr));
    REQUIRE(aul2_params::number(&p,0,nullptr,9.5f)==9.5f);
    REQUIRE(aul2_params::table_float(&p,0,nullptr,4.5f)==4.5f);
    REQUIRE(aul2_params::table_int(&p,0,nullptr,12)==12);
    REQUIRE(aul2_params::table_bool(&p,0,nullptr,true)==true);
    REQUIRE(aul2_params::table_bool(&p,0,nullptr,false)==false);

    // inline_motion Program::run atomic commit & bounds safety
    {
        aul2box::motion::Program prog{};
        float vals[aul2box::motion::variables]{};
        REQUIRE(!prog.run(vals, 0, 0.0));
        REQUIRE(aul2box::motion::Parser::compile("obj.ox = 10; obj.oy = obj.time * 2", prog));
        REQUIRE(!prog.run(nullptr, 0, 1.0));
        vals[0] = 3.0f;
        vals[1] = 4.0f;
        // NaN in statement 2 must fail AND leave statement 1's target (vals[0]) untouched
        REQUIRE(!prog.run(vals, 0, std::numeric_limits<double>::quiet_NaN()));
        REQUIRE(vals[0] == 3.0f && vals[1] == 4.0f);
        // Valid execution commits all outputs
        REQUIRE(prog.run(vals, 0, 5.0));
        REQUIRE(vals[0] == 10.0f && vals[1] == 10.0f);
    }

    // aul2_queue::BoundedCommandQueue template invariants, TTL expiry, eviction hook & generation bump
    {
        using DefaultQ = aul2_queue::BoundedCommandQueue<int>;
        static_assert(DefaultQ::kCapacityBits == 9u);
        static_assert(DefaultQ::kCapacity == 512u);
        static_assert(DefaultQ::kSlotMask == 511u);
        static_assert(DefaultQ::kGenMask == 0x3FFFFFu);
        static_assert(DefaultQ::kSlotTtlEnqueues == 256ULL);
        static_assert(DefaultQ::kMaxPending == 256u);

        using SmallQ = aul2_queue::BoundedCommandQueue<int, 8u, 128ULL>;
        static_assert(SmallQ::kCapacity == 256u);
        static_assert(SmallQ::kGenMask == 0x7FFFFFu);

        static std::vector<int32_t> evicted_tokens;
        evicted_tokens.clear();
        struct TrackEvict {
            void operator()(int32_t tok) const noexcept { evicted_tokens.push_back(tok); }
        };

        aul2_queue::BoundedCommandQueue<int, 2u, 2ULL, TrackEvict> q;
        int v = 10;
        const int32_t t0 = q.enqueue(v);      // const lvalue overload
        const int32_t t1 = q.enqueue(20);     // rvalue overload
        const int32_t t2 = q.enqueue(30);     // +2 enqueues -> t0 still alive at exact TTL=2
        REQUIRE(t0 > 0 && t1 > 0 && t2 > 0);
        REQUIRE(q.pending_count() == 3);

        int out = 0;
        REQUIRE(!q.consume(0, out) && !q.consume(-1, out));
        REQUIRE(q.consume(t0, out) && out == 10);
        REQUIRE(!q.consume(t0, out)); // double-consume rejected
        REQUIRE(q.pending_count() == 2);

        // Expire t1 via +3 subsequent enqueues (t2 was +1, so +2 more puts t1 at +3 > TTL=2)
        const int32_t t3 = q.enqueue(40);
        const int32_t t4 = q.enqueue(50);
        REQUIRE(t3 > 0 && t4 > 0);
        REQUIRE(!q.consume(t1, out)); // expired at TTL+1

        // Force slot recycling + eviction callback on an active expired token
        q.clear();
        REQUIRE(q.pending_count() == 0);
        REQUIRE(!q.consume(t4, out));
        evicted_tokens.clear();
        const int32_t a0 = q.enqueue(100);
        const int32_t a1 = q.enqueue(101);
        const int32_t a2 = q.enqueue(102);
        const int32_t a3 = q.enqueue(103); // fills all 4 slots (a0 is now expired: seq 4 - 1 = 3 > 2)
        const int32_t a4 = q.enqueue(104); // recycles a0's expired slot -> invokes TrackEvict(a0)
        REQUIRE(a0 > 0 && a1 > 0 && a2 > 0 && a3 > 0 && a4 > 0);
        REQUIRE((a4 & 3) == (a0 & 3) && a4 != a0); // same slot, bumped generation
        REQUIRE(evicted_tokens.size() == 1 && evicted_tokens[0] == a0);
        REQUIRE(!q.consume(a0, out));
        REQUIRE(q.consume(a4, out) && out == 104);
    }

    std::puts("Parameter versions, coercion, presence, numeric range, motion safety, and BoundedCommandQueue passed");
}
