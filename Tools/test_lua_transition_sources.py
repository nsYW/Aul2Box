"""Validate scene-change input lifetimes and Script2 fallback without starting AviUtl2."""
from pathlib import Path

import verify_all as v


SCRIPT = Path(__file__).resolve().parents[1] / "Script"
# Use all seven original sections and the same variants in their merged section.
VARIANTS = [
    ("lp_shape", [0, 1, 2]), ("sub_mode", [0, 1]), ("sub_mode", [0, 1, 2, 3]),
    ("cub_type", range(8)), ("sub_mode", [0, 1, 2, 5, 6]), ("sub_mode", range(5)),
    ("ls_style", [0, 4, 8]),
]

RUNNER = """
local function run(fn, init, args, path)
    local o = __aul2_make_obj(19, 60, 19/30, 2, false)
    local env = setmetatable({obj=o}, {__index=_G})
    _G.obj = o
    local data, trace = {object="A",framebuffer="B"}, {}
    local draws, writes, pending, copies = 0, 0, nil, 0
    o.copybuffer = function(dst, src)
        assert(dst~="framebuffer" and dst~="object")
        data[dst] = assert(data[src],src)
        copies=copies+1
        return true
    end
    o.draw = function()
        assert(data.framebuffer=="B" and writes==1 and data.object~="A")
        draws=draws+1
        data.framebuffer=data.object
    end
    -- Symbolic pass trace: read the old source values before committing a write.
    local function record(name,dst,src,values)
        assert(draws==0 and writes==0 and data.framebuffer=="B" and data.object=="A")
        assert(dst~="framebuffer")
        if type(src)=="string" then src={src} end
        local inputs={}
        for i,s in ipairs(src) do inputs[i]=assert(data[s],s) end
        trace[#trace+1]=name..":"..table.concat(inputs,",")..":"..table.concat(values,",")
        if dst=="object" then writes=writes+1 end
        data[dst]=tostring(#trace)
    end
    local gpu={
        prepare_shader=function(name,dst,src,values,mode,x,y,z,owner)
            assert(owner==nil and not pending)
            pending={name,dst,src,values}
            return 57
        end,
        dispatch_status=function() return path=="reject" and 2 or 1 end,
    }
    o.module=function(name)
        if path~="host" and name=="GfxCore_GPU" then return gpu end
    end
    o.effect=function(name)
        assert(name=="GfxCore::Dispatch" and pending)
        if path=="native" then record(unpack(pending)) end
        pending=nil
    end
    o.pixelshader=function(...)
        assert(path~="native")
        record(...)
        return true
    end
    setfenv(init,env)()
    for k,v in pairs(args) do env[k]=v end
    setfenv(fn,env)()
    assert(draws==1 and not pending)
    return table.concat(trace,"|"),copies
end
function compare(code,ref,prelude,cases)
    local current,old,init=assert(loadstring(code)),assert(loadstring(ref)),assert(loadstring(prelude))
    for _,args in ipairs(cases) do
        local expected,copies=run(old,init,args,"host")
        for _,path in ipairs({"native","host","reject"}) do
            local actual,n=run(current,init,args,path)
            assert(expected==actual and n+2==copies,path..": "..actual)
        end
    end
end
"""


def main():
    dll = v.find_luajit_dll(None)
    if not dll:
        raise FileNotFoundError("AviUtl2 LuaJIT DLL required")
    vm = v.LuaJITVM(dll)
    try:
        script = next(SCRIPT.rglob("@Aul2Box_Transition.scn2"))
        lib = (SCRIPT / "aul2box.lua").read_text(encoding="utf8")
        init = v._build_mock_host_lua(SCRIPT)
        init += f"\npackage.preload.aul2box=assert(loadstring([====[{lib}]====]))\n"
        ok, message = vm.run(init + RUNNER, "transition setup")
        assert ok, message
        count = 0
        for idx, (name, body) in enumerate(v.split_bundle(script.read_text(encoding="utf-8-sig"), script.stem)):
            prelude, _ = v._parse_header_bindings(body, 0)
            src = v._bind_host_controls(body)
            ref = src
            for a,b in [("buf_a","buf_b"), ("a","b")]:
                ref = ref.replace(f'local {a}, {b} = "object", "framebuffer"',
                                  f'local {a}, {b} = "cache:A", "cache:B"\n'
                                  f'obj.copybuffer({a}, "object")\nobj.copybuffer({b}, "framebuffer")')
            cases = []
            for family, (key, values) in enumerate(VARIANTS):
                if idx < len(VARIANTS) and family != idx:
                    continue
                if idx == len(VARIANTS) and family in (2, 4, 5):
                    key = f"p{family}_{key}"
                for value in values:
                    cases.append(f"{{family_mode={family},{key}={value}}}")
                if family == 1:
                    cases.append("{family_mode=1,sub_mode=0,htw_type=4,htw_size=4}")
            call = (f"compare([====[{src}]====],[====[{ref}]====],[====[{prelude}]====],"
                    f"{{{','.join(cases)}}})")
            ok, message = vm.run(call, name)
            assert ok, (name, message)
            count += len(cases)
        assert count == 2 * (sum(len(values) for _, values in VARIANTS) + 1)
        print(f"Transition source/order checks: {count} variants, native, host and declined dispatch")
    finally:
        vm.close()


if __name__ == "__main__":
    main()
