#pragma once
#include <charconv>
#include <string_view>

namespace aul2box::inline_effect {

// A literal, single image operation. Do not run Lua, expand strings,
// accept trailing calls or infer parameter values from a script name.
struct Call {
    std::string_view prefix{};
    int amount=0, angle=0;
    bool angled=false;

    static bool parse(std::string_view s, Call& out) noexcept {
        if (s.empty() || s.size()>256) return false;
        auto space=[&] {
            while (!s.empty() && (s.front()==' ' || s.front()=='\t')) s.remove_prefix(1);
        };
        auto take=[&](std::string_view token) {
            space();
            if (!s.starts_with(token)) return false;
            s.remove_prefix(token.size());
            return true;
        };
        auto quoted=[&]() -> std::string_view {
            space();
            if (s.empty() || (s.front()!='\'' && s.front()!='"')) return {};
            const char q=s.front();
            s.remove_prefix(1);
            auto end=s.find(q);
            if (end==s.npos) return {};
            auto value=s.substr(0,end);
            s.remove_prefix(end+1);
            return value;
        };
        if (!take("obj.effect") || !take("(")) return false;
        const auto name=quoted();
        struct Op {
            std::string_view name, key, prefix;
            int max;
            bool angled=false;
        };
        // A script mirror and a standalone mirror have different pivot
        // semantics, so only the standalone filter is lowered for now.
        static constexpr Op ops[]={
            {"モザイク","サイズ","mosaic:",1000},
            {"ぼかし","範囲","blur:",2000},
            {"レンズブラー","範囲","lens:",1000},
            {"放射ブラー","範囲","radial:",80},
            {"方向ブラー","範囲","direction:",2000,true},
            {"色ずれ","ずれ幅","shift:",1000,true},
            {"極座標変換","中心幅","polar:",2000}
        };
        for (const auto& op:ops) {
            if (name!=op.name) continue;
            Call call{op.prefix,0,0,op.angled};
            bool have_amount=false,have_angle=false;
            for (int arg=0;arg<(op.angled ? 2 : 1);++arg) {
                if (!take(",")) return false;
                const auto key=quoted();
                if (!take(",")) return false;
                space();
                int value=0;
                const auto n=std::from_chars(s.data(),s.data()+s.size(),value);
                if (n.ec!=std::errc{}) return false;
                s.remove_prefix(n.ptr-s.data());
                if (key==op.key && !have_amount && value>=1 && value<=op.max) {
                    call.amount=value;
                    have_amount=true;
                } else if (op.angled && key=="角度" && !have_angle && value>=-360 && value<=360) {
                    call.angle=value;
                    have_angle=true;
                } else return false;
            }
            if (!take(")")) return false;
            take(";");
            space();
            if (!s.empty()) return false;
            out=call;
            return true;
        }
        return false;
    }
};

} // namespace aul2box::inline_effect
