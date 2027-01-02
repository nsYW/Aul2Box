#pragma once
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string_view>

// A deliberately closed subset of Script Control. The group classifier
// only proves that the original script cannot draw or change resources.
// An offline render copy can also evaluate this program instead of Lua.
// Never evaluate arbitrary script text or look up user-defined functions.
namespace aul2box::motion {
using View=std::string_view;
inline constexpr View fields[]={"obj.ox","obj.oy","obj.oz","obj.rx","obj.ry","obj.rz",
    "obj.sx","obj.sy","obj.sz","obj.cx","obj.cy","obj.cz","obj.alpha"};
inline constexpr unsigned variables=sizeof(fields)/sizeof(*fields);
enum class Op : uint8_t { number,load,store,frame,time,index,neg,sine,cosine,abs,add,sub,mul,div };
struct Instruction { Op op; unsigned field; double value; };
struct Program {
    static constexpr unsigned limit=128;
    Instruction code[limit];
    unsigned count=0;

    // Only a successfully compiled program reaches this interpreter. Each
    // instruction pushes at most one value; statements consume their result.
    bool run(float* values,int frame,double time,int index=0) const noexcept {
        if (!values || !count || count>limit) return false;
        float local[variables];
        std::memcpy(local,values,sizeof(local));
        double stack[limit];
        int sp=0;
        for (unsigned i=0;i<count;++i) {
            const auto& ins=code[i];
            switch (ins.op) {
            case Op::number: if (sp>=int(limit)) return false; stack[sp++]=ins.value; break;
            case Op::load: if (sp>=int(limit) || ins.field>=variables) return false; stack[sp++]=local[ins.field]; break;
            case Op::frame: if (sp>=int(limit)) return false; stack[sp++]=frame; break;
            case Op::time: if (sp>=int(limit)) return false; stack[sp++]=time; break;
            case Op::index: if (sp>=int(limit)) return false; stack[sp++]=index; break;
            case Op::store:
                if (sp<1 || ins.field>=variables) return false;
                if (!std::isfinite(stack[--sp]) || std::abs(stack[sp])>1e30) return false;
                local[ins.field]=float(stack[sp]); break;
            case Op::neg: if (sp<1) return false; stack[sp-1]=-stack[sp-1]; break;
            case Op::sine: if (sp<1) return false; stack[sp-1]=std::sin(stack[sp-1]); break;
            case Op::cosine: if (sp<1) return false; stack[sp-1]=std::cos(stack[sp-1]); break;
            case Op::abs: if (sp<1) return false; stack[sp-1]=std::abs(stack[sp-1]); break;
            case Op::add: if (sp<2) return false; --sp; stack[sp-1]+=stack[sp]; break;
            case Op::sub: if (sp<2) return false; --sp; stack[sp-1]-=stack[sp]; break;
            case Op::mul: if (sp<2) return false; --sp; stack[sp-1]*=stack[sp]; break;
            case Op::div: if (sp<2 || stack[sp-1]==0.0) return false; --sp; stack[sp-1]/=stack[sp]; break;
            }
        }
        if (sp!=0) return false;
        std::memcpy(values,local,sizeof(local));
        return true;
    }
};

class Parser {
    View rest;
    Program& out;
    void spaces() noexcept {
        while (!rest.empty() && (rest.front()==' ' || rest.front()=='\t')) rest.remove_prefix(1);
    }
    bool take(View token) noexcept {
        spaces();
        if (!rest.starts_with(token)) return false;
        rest.remove_prefix(token.size());
        return true;
    }
    int field() noexcept {
        for (unsigned i=0;i<variables;++i) if (take(fields[i])) return int(i);
        return -1;
    }
    bool emit(Op op,unsigned key=0,double value=0) noexcept {
        if (out.count>=Program::limit) return false;
        out.code[out.count++]={op,key,value};
        return true;
    }
    bool atom(unsigned depth) noexcept {
        if (depth>=16) return false;
        if (take("-")) return atom(depth+1) && emit(Op::neg);
        if (take("(")) return expression(depth+1) && take(")");
        if (take("obj.frame")) return emit(Op::frame);
        if (take("obj.time")) return emit(Op::time);
        if (take("obj.index")) return emit(Op::index);
        if (take("math.pi")) return emit(Op::number,0,3.14159265358979323846);
        if (take("math.")) {
            Op op;
            if (take("sin")) op=Op::sine;
            else if (take("cos")) op=Op::cosine;
            else if (take("abs")) op=Op::abs;
            else return false;
            return take("(") && expression(depth+1) && take(")") && emit(op);
        }
        int key=field();
        if (key>=0) return emit(Op::load,unsigned(key));
        if (rest.empty() || (rest.front()!='.' && (rest.front()<'0'||rest.front()>'9'))) return false;
        double value;
        auto r=std::from_chars(rest.data(),rest.data()+rest.size(),value);
        if (r.ec!=std::errc{} || !std::isfinite(value) || std::abs(value)>1e12) return false;
        rest.remove_prefix(r.ptr-rest.data());
        return emit(Op::number,0,value);
    }
    bool term(unsigned depth) noexcept {
        if (!atom(depth)) return false;
        for (;;) {
            if (take("*")) {
                if (!atom(depth) || !emit(Op::mul)) return false;
            } else if (take("/")) {
                // Only divide by a known, nonzero constant.
                unsigned before=out.count;
                if (!atom(depth) || out.count!=before+1 || out.code[before].op!=Op::number ||
                    out.code[before].value<1e-9 || !emit(Op::div)) return false;
            } else return true;
        }
    }
    bool expression(unsigned depth) noexcept {
        if (!term(depth)) return false;
        for (;;) {
            Op op;
            if (take("+")) op=Op::add;
            else if (take("-")) op=Op::sub;
            else return true;
            if (!term(depth) || !emit(op)) return false;
        }
    }
    bool parse() noexcept {
        if (rest.size()>1024 || rest.find("--")!=View::npos) return false;
        for (;;) {
            int key=field();
            if (key<0 || !take("=") || !expression(0) || !emit(Op::store,unsigned(key))) return false;
            if (!take(";")) return rest.empty();
            spaces();
            if (rest.empty()) return true;
        }
    }
public:
    Parser(View input,Program& program) noexcept : rest(input),out(program) {}
    static bool compile(View input,Program& program) noexcept {
        program.count=0;
        if (Parser(input,program).parse()) return true;
        program.count=0;
        return false;
    }
};
} // namespace aul2box::motion
