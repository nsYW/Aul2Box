#pragma once
#include <atomic>
#include <cmath>
#include <cstring>
#include <limits>

// The host maps both absent numeric keys and explicit zero to 0. A companion
// presence bit preserves sparse legacy requests without inventing defaults.
namespace aul2_params {
inline float number(SCRIPT_MODULE_PARAM* p, int index, const char* key, float fallback) noexcept {
    if (!p || !key || !p->get_param_table_double) return fallback;
    const double x = p->get_param_table_double(index, key);
    if (!std::isfinite(x) || std::abs(x) > (std::numeric_limits<float>::max)()) return fallback;
    if (x != 0 || fallback == 0) return static_cast<float>(x);
    char flag[96] = "has_";
    const size_t n = std::strlen(key);
    if (n >= sizeof(flag)-4) return fallback;
    std::memcpy(flag+4, key, n+1);
    return p->get_param_table_double(index, flag) == 1.0 ? 0.0f : fallback;
}

// Do not read appended SDK callbacks until the host version permits them.
// Different bridges historically accept different Lua coercions, especially
// numeric strings and unknown table types on hosts predating get_param_type.
template<auto& Version, auto TypedSince, bool RejectStrings=false>
struct Arguments {
    static bool present(SCRIPT_MODULE_PARAM* p,int i) noexcept {
        return p && p->get_param_num && i>=0 && i<p->get_param_num();
    }
    static bool typed(SCRIPT_MODULE_PARAM* p) noexcept {
        return p && Version.load(std::memory_order_relaxed)>=TypedSince && p->get_param_type;
    }
    static bool table(SCRIPT_MODULE_PARAM* p, int i, bool legacy=false) noexcept {
        if (!present(p,i)) return false;
        return typed(p) ? p->get_param_type(i)==PARAM_TYPE::TABLE : legacy;
    }
    static bool numeric(SCRIPT_MODULE_PARAM* p,int i) noexcept {
        if (!present(p,i)) return false;
        if (!typed(p)) return true;
        const auto t=p->get_param_type(i);
        return t!=PARAM_TYPE::NIL && t!=PARAM_TYPE::NONE && !(RejectStrings && t==PARAM_TYPE::STRING);
    }
    static int integer(SCRIPT_MODULE_PARAM* p,int i,int fallback) noexcept {
        return numeric(p,i) && p->get_param_int ? p->get_param_int(i) : fallback;
    }
    static bool boolean(SCRIPT_MODULE_PARAM* p,int i,bool fallback) noexcept {
        if (!present(p,i)) return fallback;
        if (typed(p)) {
            const auto t=p->get_param_type(i);
            if (t==PARAM_TYPE::NIL || t==PARAM_TYPE::NONE) return fallback;
            if (t==PARAM_TYPE::BOOLEAN && p->get_param_boolean) return p->get_param_boolean(i);
        }
        return p->get_param_int ? p->get_param_int(i)!=0 : fallback;
    }
};

inline float table_float(SCRIPT_MODULE_PARAM* p, int idx, const char* key, float fallback) noexcept {
    if (!p || !key || !p->get_param_table_double) return fallback;
    const double x=p->get_param_table_double(idx,key);
    return std::isfinite(x) && std::abs(x)<=(std::numeric_limits<float>::max)() ? static_cast<float>(x) : fallback;
}

inline int table_int(SCRIPT_MODULE_PARAM* p, int idx, const char* key, int fallback) noexcept {
    return p && key && p->get_param_table_int ? p->get_param_table_int(idx,key) : fallback;
}

inline bool table_bool(SCRIPT_MODULE_PARAM* p, int idx, const char* key, bool fallback) noexcept {
    if (!p || !key) return fallback;
    if (p->get_param_table_boolean) return p->get_param_table_boolean(idx,key);
    return table_int(p,idx,key,fallback?1:0)!=0;
}
}
