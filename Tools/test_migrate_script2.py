"""Compile-only tests for legacy section extraction and route lookup."""
from pathlib import Path
import tempfile

from migrate_script2 import LANG, LuaJITVM, draft, find_luajit_dll, lookup


def main():
    vm = LuaJITVM(find_luajit_dll(None))
    try:
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "@Example.anm"
            path.write_bytes(("@移動\r\n--track0:速度,0,10,2\r\nobj.ox=obj.time*obj.track0\r\n"
                              "@色\r\nobj.effect('単色化','色',0)\r\n").encode("cp932"))
            text = draft(path, vm)
            assert text.count("--script:luaJIT") == 2 and "\r" not in text
            only = draft(path, vm, "移動")
            assert only.startswith("@移動\n--script:luaJIT\n--track0:速度") and "@色" not in only
            for source in ["require 'rikky_module'", "obj.getpixeldata()", "x = )",
                           "@a\nreturn 1\n@a\nreturn 2", "jit.off()", "--script:lua\nreturn 1"]:
                path.write_text(source, encoding="utf8")
                try:
                    draft(path, vm)
                except ValueError:
                    continue
                raise AssertionError(source)
            path.write_text("error('never execute this draft')", encoding="utf-8-sig")
            assert draft(path, vm).startswith("--script:luaJIT\nerror")
            for lang in LANG:
                assert any("PixelCloud.anm2" in s for s in lookup("getcolor", lang))
    finally:
        vm.close()
    print("Script2 draft encoding, section isolation, syntax checks, dependencies and four locales passed")


if __name__ == "__main__":
    main()
