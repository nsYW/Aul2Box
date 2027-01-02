"""Verify saved entry points, routing, and current-frame material sources using LuaJIT."""
import re

from audit_controls import Header
from group_families import MODEL_COMMON, FAMILIES, PACK, fields, generate
import verify_all as v


def check_material_switches():
    switches = 0
    for path in PACK.glob("@Aul2Box_*"):
        for name, body in fields(path.read_text(encoding="utf8")).items():
            if "--select@family_mode" in body:
                continue
            head = Header(body)
            for key, kind in head.kinds.items():
                switch = key + "_use"
                if kind != "file" or switch not in head.kinds:
                    continue
                file_rules = head.constraints(key)
                layer_rules = head.constraints(key + "_layer")
                if key == "cb_tw_file":
                    # The old checkbox is hidden. Its replacement is a five-way selector.
                    assert head.constraints(switch) is None
                    assert file_rules.pop("cb_tw_source") == [3] and layer_rules.pop("cb_tw_source") == [4]
                    assert file_rules == layer_rules == head.constraints("cb_tw_source")
                else:
                    assert file_rules.pop(switch) == [0] and layer_rules.pop(switch) == [1], (name, key)
                    assert file_rules == layer_rules == head.constraints(switch), (name, key)
                switches += 1
    assert switches == 22, switches


def program():
    check_material_switches()
    # Family panels have evolved in-place (e.g. Transition modes 7-9, Spectrum bar_mode=10,
    # Fracture effect field & mode 4) and must not be blindly overwritten by group_families.py.
    # Verify schema integrity, visibility, control uniqueness, and live LuaJIT parity directly.
    yield v._build_mock_host_lua(PACK.parent)
    lib = (PACK.parent / "aul2box.lua").read_text(encoding="utf8")
    yield f'package.preload.aul2box=assert(loadstring([====[{lib}]====]))'
    for sub in sorted((PACK.parent / "aul2_lib").glob("*.lua")):
        yield f'package.preload["aul2_lib.{sub.stem}"]=assert(loadstring([====[{sub.read_text(encoding="utf8")}]====]))'
    yield "local panels, cases = {}, {}"
    for filename, groups in FAMILIES.items():
        path = PACK / ("@Aul2Box_" + filename)
        entries = fields(path.read_text(encoding="utf8"))
        for names, members, default in groups:
            title = names[0]
            head = Header(entries[title])
            assert not list(head.findings()), title
            assert head.domains["family_mode"][0] == default
            for name in [title] + members.split():
                body = entries[name]
                assert ("--hidemenu" in body.splitlines()) == (name != title), name
                init, _ = v._parse_header_bindings(body, 0)
                keys = re.findall(r"(?m)^--(?:track|select|check|value|string|file|folder|color|data|font|figure|text)@(\w+):", body)
                assert len(keys) == len(set(keys)), name
                host_body = v._bind_host_controls(body)
                yield f'panels["{name}"]={{assert(loadstring([====[{init}]====])),assert(loadstring([====[{host_body}]====],"{name}"))}}'
            for i, member in enumerate(members.split()):
                original = Header(entries[member])
                aliases = {}
                for key in original.parents:
                    alias = f"p{i}_{key}"
                    if alias in head.parents:
                        aliases[key] = alias
                    target = aliases.get(key, key)
                    if title == "アートスタイル" and key.startswith("ease_"):
                        continue
                    assert target in head.parents, (member, key)
                    allowed = head.constraints(target)
                    if title == "立体モデル" and key in MODEL_COMMON:
                        assert alias not in head.parents and "family_mode" not in allowed, key
                    elif allowed is not None and not key.startswith("ease_"):
                        assert allowed.get("family_mode") == [i], (title, member, target)
                options = ["{}"]
                for key, values in original.domains.items():
                    if original.kinds.get(key) == "select" and len(values) > 1:
                        options.append("{" + key + "=" + str(values[-1]) + "}")
                bindings = ",".join(f'{k}="{alias}"' for k, alias in aliases.items())
                yield f'cases[#cases+1]={{"{title}","{member}",{i},{{{bindings}}},{{{",".join(options)}}},"{path.stem}"}}'
    yield r"""
local B=require("aul2box")
local function render(name, mode, aliases, opts, owner)
    local o=__aul2_make_obj(15,60,.5,2,false)
    _G.obj=o
    _G._AUL2_BUS={}
    local panel=assert(panels[name])
    local env=setmetatable({obj=o}, {__index=_G})
    setfenv(panel[1],env)()
    env.family_mode=mode
    for k,val in pairs(opts) do env[aliases[k] or k]=val end
    local get=o.getvalue
    o.getvalue=function(k,...) if k=="scenechange" then return .4 end return get(k,...) end
    local trace, tone={},nil
    local function record(val)
        local t=type(val)
        if t=="table" then
            trace[#trace+1]="{"
            for _,v in ipairs(val) do record(v) end
            trace[#trace+1]="}"
        elseif t=="number" or t=="string" or t=="boolean" then
            trace[#trace+1]=tostring(val)
        else
            trace[#trace+1]=t
        end
    end
    for _,key in ipairs({"load","copybuffer","effect","draw","drawpoly","pixelshader","computeshader","setanchor"}) do
        local fn=o[key]
        if fn then
            o[key]=function(...)
                record(key)
                local args={...}
                if key=="pixelshader" or key=="computeshader" then
                    local shader=args[1]
                    if owner and shader:find(owner,1,true) then
                        assert(shader:sub(-#owner)==owner)
                        args[1]=shader:sub(1,-#owner-1)
                    end
                    if args[1]=="ps_screentone_toon" then tone=args end
                end
                record(args)
                return fn(...)
            end
        end
    end
    setfenv(panel[2],env)()
    return table.concat(trace,"|"),tone
end
local count=0
for _,case in ipairs(cases) do
    local main,old,mode,aliases,options,stem=unpack(case)
    for _,opt in ipairs(options) do
        local left=render(old,nil,{},opt)
        local right=render(main,mode,aliases,opt,"@"..old..stem)
        assert(left==right,old.." differs: "..tostring(next(opt)).." "..left:sub(1,118).." vs "..right:sub(1,118))
        count=count+1
    end
end
assert(#cases==34)
local base={tt_pat=6,tt_count=4,tt_img1="ink.png",tt_src2=1,tt_layer2=3,
            tt_img3="gray.png",tt_src4=1,tt_layer4=7,tt_fit=1,tt_blend=1,tt_ink=0x0000ff}
for _,name in ipairs({"質感トゥーン","アートスタイル"}) do
    local trace,tone=render(name,4,{},base,"@質感トゥーン@Aul2Box_Stylize")
    assert(trace:find("load|{|layer|3|false",1,true) and trace:find("load|{|layer|7|false",1,true))
    assert(trace:find("ink.png",1,true) and trace:find("gray.png",1,true))
    local c=tone[4]
    assert(c[4]==6 and c[13]==1 and c[15]==0 and c[17]==1 and c[21]==4 and c[22]==1 and c[23]==1)
    for i=1,4 do assert(tone[3][i+1]=="cache:aul2_tone_"..i) end
    local _,empty=render(name,4,{},{tt_pat=6},"@質感トゥーン@Aul2Box_Stylize")
    assert(empty[4][4]==0 and empty[4][13]==0,"empty material reused a previous frame")
    local _,gap=render(name,4,{},{tt_pat=6,tt_count=4,tt_img2="tone.png"},"@質感トゥーン@Aul2Box_Stylize")
    for i=2,5 do assert(gap[3][i]=="cache:aul2_tone_2") end
end

local o={layer=1,effect_layer=2,w=128,h=64}
local calls=0
o.load=function(kind,src,fx)
    calls=calls+1
    assert(kind=="layer" and fx==false)
    assert(not B.load_material(o,5),"recursive layer load")
    o.w,o.h=48,24
    if src==3 then error("missing") end
    return src~=4
end
o.copybuffer=function(dst,src)
    if dst=="object" then o.w,o.h=128,64 end
    return dst~="cache:failed"
end
for _,layer in ipairs({0,1,2,10001}) do assert(not B.external_map(o,layer)) end
assert(calls==0)
for _,layer in ipairs({3,4}) do assert(not B.external_map(o,layer) and o.w==128 and o.h==64) end
assert(not B.external_map(o,5,"cache:failed") and o.w==128 and o.h==64)
local key,w,h=B.external_map(o,5,"cache:current")
assert(calls==4 and key=="cache:current" and w==48 and h==24 and o.w==128 and o.h==64)
return #cases.." members, "..count.." render comparisons, four mixed tones and material recovery passed"
"""


if __name__ == "__main__":
    vm = v.LuaJITVM(v.find_luajit_dll(None))
    try:
        ok, result = vm.run("\n".join(program()), "group_families")
        if not ok:
            raise RuntimeError(result)
        print(result)
    finally:
        vm.close()
