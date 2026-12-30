"""Static classification and source line checks without starting AviUtl2."""
from render_coverage import BRIDGE, MAYBE, HOST, ROOT, audit, report, scan


def check():
    assert list(scan("return host.effect(name,_unpack(args))")) == [
        (1, "共享效果回退", MAYBE, "host.effect")]
    assert list(scan("return host.effect(name, ...)")) == [
        (1, "共享效果回退", MAYBE, "host.effect")]
    assert list(scan('local o = B.bind(obj)\no.drawpoly(poly,4,1)\nobj.draw()')) == [
        (2, "多边形", MAYBE, "o.drawpoly"), (3, "绘制", HOST, "obj.draw")]
    assert [s[2] for s in scan("""function B.ga_motion(host)
local obj = B.bind(host)
local function helper(o) o.draw() end
obj.effect('方向ブラー')
function B.other(obj) obj.draw() end""")] == [HOST, HOST, HOST]
    assert list(scan('local obj = B.bind(obj)\nobj.effect("領域拡張")\nlocal obj = B.bind(obj)')) == [
        (2, "效果", HOST, "領域拡張")]
    assert list(scan('_abfield(obj,"ノイズ")\nreturn render.effect(host,name,...)')) == [
        (1, "效果", BRIDGE, "ノイズ"), (2, "共享效果回退", MAYBE, "render.effect")]
    code = """-- obj.effect("ignored")
--[=[ obj.drawpoly() ]=]
local s = [[require("aul2box") obj.draw()]]
local quoted = "obj.effect('ignored')"
function render.effect(o, name) end
local _abfx = B.render.effect or function(o,...) return o.effect(...) end
pcall(require, "aul2box")
obj.effect()
pcall(_abfx, obj, "領域拡張", "左", pad, "右", pad)
pcall(obj.effect, "ぼかし", "範囲", 30)
obj.effect(name)
obj.draw()
pcall(o.drawpoly,verts)
obj.effect("GfxCore HDR Cinematic Post")
"""
    assert list(scan(code)) == [
        (7, "Lua", BRIDGE, "require"), (8, "继续效果链", MAYBE, "obj.effect"),
        (9, "效果", HOST, "領域拡張"), (10, "效果", HOST, "ぼかし"),
        (11, "效果", MAYBE, "动态名称"), (12, "绘制", HOST, "obj.draw"),
        (13, "多边形", HOST, "o.drawpoly"), (14, "自有滤镜", BRIDGE, "GfxCore HDR Cinematic Post"),
    ]
    assert list(scan("if B.render.quads(o) then return end; o.draw()", 99)) == [
        (99, "批量绘制", BRIDGE, "B.render.quads"), (99, "绘制", MAYBE, "o.draw")
    ]
    bound = """obj.draw()
local obj = _abgpu and _abgpu.bind and _abgpu.bind(obj) or obj
obj.effect("ぼかし","範囲",12)
obj.drawpoly(v,4,.5)
pcall(obj.effect,"unknown")
obj.draw()
"""
    assert list(scan(bound)) == [
        (1, "绘制", HOST, "obj.draw"), (3, "效果", HOST, "ぼかし"),
        (4, "多边形", MAYBE, "obj.drawpoly"), (5, "效果", HOST, "unknown"),
        (6, "绘制", HOST, "obj.draw")
    ]
    assert list(scan("o = B.bind(o)\no.draw()\nobj.draw()\nlocal function next_call(o) o.draw() end")) == [
        (2, "绘制", HOST, "o.draw"), (3, "绘制", HOST, "obj.draw"), (4, "绘制", HOST, "o.draw")
    ]
    raster = """o = B.bind(o)
o.effect("ラスター","横幅",f(1,2),"高さ",10,"周期",1)
pcall(o.effect,"ラスター","横幅",31,"高さ",8,
      "周期",1,"ランダム振幅",1)
o.effect("ラスター","横幅",amp,"高さ",10,"周期",1,"ランダム振幅",1)
"""
    assert list(scan(raster)) == [
        (2, "效果", HOST, "ラスター"), (3, "效果", HOST, "ラスター"),
        (5, "效果", HOST, "ラスター")
    ]
    noise = """o = B.bind(o)
o.effect("ノイズ","type",2,"周期X",50,"周期Y",0,"しきい値",60,"速度Y",speed)
o.effect("ノイズ","type",2,"周期X",50,"周期Y",0.5,"しきい値",60,"速度Y",speed)
o.effect("ノイズ","type",3,"周期X",50,"周期Y",0,"しきい値",60,"速度Y",speed)
"""
    assert [call[2] for call in scan(noise)] == [HOST, HOST, HOST]
    assert list(scan('_heavyfx(obj,"ぼかし","範囲",size)')) == [(1,"效果",MAYBE,"ぼかし")]
    rows = list(audit())
    files = {}
    for row in rows:
        path = ROOT / row["file"]
        if path not in files:
            files[path] = path.read_text(encoding="utf-8-sig").splitlines()
        for site in row["sites"]:
            assert 1 <= site["line"] <= len(files[path]), (path, site)
    assert report(rows)
    print(f"Coverage checks passed for {len(files)} source files and {len(rows)} sections")


if __name__ == "__main__":
    check()
