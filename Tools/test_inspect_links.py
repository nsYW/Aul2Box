"""Regression tests for the offline AUP2 dependency report."""
from inspect_links import curves, html, inspect


def obj(index, layer, effect, settings="", frames="10,40", scene=0):
    return (f"[{index}]\nlayer={layer-1}\nscene={scene}\nframe={frames}\n"
            f"[{index}.0]\neffect.name={effect}@Aul2Box_Projection\n{settings}\n")


def check():
    # A late publisher, a gap, overlapping publications and another scene.
    beam = obj(1, 4, "集光線束", "焦点目標槽=2")
    parent = obj(2, 2, "運動リンク", "追従目標槽=2", "12,28")
    late = obj(3, 5, "運動リンク", "追従目標槽=2", "27,40")
    other = obj(4, 1, "運動リンク", "追従目標槽=2", scene=1)
    rows = inspect(beam+parent+late+other)
    assert [(r["start"],r["end"],r["state"]) for r in rows] == [
        (10,11,"缺少来源"),(12,26,"已匹配"),(27,28,"重复写入"),(29,40,"检查顺序")]
    assert not inspect(obj(1, 4, "集光線束"))
    dynamic = inspect(obj(1, 4, "双極子場", "正極目標槽=1,3,直線移動,0"))
    assert len(dynamic)==1 and dynamic[0]["state"]=="需核对"
    child = obj(5, 3, "運動リンク", "運動ソース=画面目標の子\n親目標槽=2\n追従目標槽=3", "12,28")
    assert all(r["state"]=="已匹配" for r in inspect(child+parent))
    # Static reads via getvalue can refer to later layers. A consumer of a
    # fresh render slot has stricter ordering, even for the same source.
    drive = obj(6, 1, "レイヤ連動駆動", "駆動方式=1\n参照運動量=20\n相対レイヤー番号=1\n"
                "直接参照層（0は槽）=1\n参照エフェクト名=運動リンク@Aul2Box_Projection", "12,28")
    assert inspect(drive+parent)[0]["state"]=="已匹配"
    patch = obj(7, 6, "頂点パッチ", frames="10,19").replace("_Projection","_Contour")
    particle = obj(8, 7, "面粒子モーフ", "面の先頭レイヤー=6\n剥離進行%=0,200,200,直線移動,0",
                   "10,20,40")
    spans = inspect(patch+particle)
    assert len(spans)==1 and spans[0]["end"]==19 and spans[0]["state"]=="已匹配"
    orbit = obj(9, 4, "楕円弧", "運動出力槽=4")
    body = obj(10, 5, "運動リンク", "運動ソース=2\n運動入力槽=4")
    depth = obj(11, 6, "奥行きリンク", "投影深度槽=4")
    assert [x["state"] for x in inspect(orbit+body+depth)]==["已匹配","已匹配"]
    blur = obj(12, 4, "動感ブラー", "方式=自動速度追従\n軌跡の参照=カメラと描画軌跡\n露光視点槽=2")
    camera = obj(13, 3, "空間曲線カメラ", "視点出力スロット=2\n共通シャッタ角=0,90,0,直線移動,0","10,20,40")
    assert [(r["start"],r["end"],r["state"]) for r in inspect(blur+camera)] == [
        (10,10,"缺少来源"),(11,39,"已匹配"),(40,40,"缺少来源")]
    assert not inspect(blur.replace("カメラと描画軌跡", "描画軌跡"))
    mask = obj(14, 2, "奥行きリンク", "遮蔽出力槽=1")
    assert inspect(orbit+"遮蔽入力槽=1\n"+mask)[0]["state"]=="已匹配"
    save = obj(15, 2, "共有バッファ", "操作=背景を保存\nスロット=28", "12,40")
    for op in ("読込", "合成", "1", "2"):
        read = obj(16, 5, "共有バッファ", f"操作={op}\nスロット=28")
        assert [(r["start"], r["end"], r["state"]) for r in inspect(save+read)] == [
            (10,11,"缺少来源"), (12,40,"已匹配")]
    assert not inspect(save+obj(17, 5, "共有バッファ", "操作=遅延フレーム読込\nスロット=28"))
    text = beam+parent+"[2.1]\neffect.name=標準描画\nX=4\nY=3,6,直線移動,0\n"
    data = curves(text)
    assert data[2]["tracks"]["1 · 標準描画 · XY"]==[[4,4],[3,6]]
    assert not curves(text.replace("直線移動","未知"))
    data[2]["tracks"]["</script>"] = [1,2]
    page = html(inspect(text),"<b>demo</b>",data)
    assert "#obj-2" in page and "<b>demo</b>" not in page and page.count("</script>")==1

    # A07: 4 negative-case tests for particle emission path, external cloner path, and composite contours
    def pack_obj(index, layer, pack, effect, settings="", frames="10,40", scene=0):
        return (f"[{index}]\nlayer={layer-1}\nscene={scene}\nframe={frames}\n"
                f"[{index}.0]\neffect.name={effect}@Aul2Box_{pack}\n{settings}\n")

    # 1) Missing publisher for particle path emission (発生パス) & composite contour (複合輪郭)
    ep_cons = pack_obj(20, 4, "Particle", "発生パス", "パス形状=PathBus経路\nPathBus槽=7", "10,30")
    r_miss = inspect(ep_cons)
    assert len(r_miss) == 1 and r_miss[0]["state"] == "缺少来源" and "7" in str(r_miss[0]["slot"])
    comp_cons = pack_obj(21, 5, "Contour", "複合輪郭", "輪郭A=3\n輪郭B=4", "10,20")
    r_comp_miss = inspect(comp_cons)
    assert len(r_comp_miss) == 2 and all(r["state"] == "缺少来源" for r in r_comp_miss)

    # 2) Duplicate publisher on same path slot for external cloner (統一クローン配列)
    pub_a = pack_obj(22, 1, "Spline", "パスと曲線", "PathBus発行槽(0:無効)=5", "10,30")
    pub_b = pack_obj(23, 2, "Contour", "ベジェ輪郭", "出力スロット=5", "15,25")
    cl_cons = pack_obj(24, 4, "Layout3D", "統一クローン配列", "配置種別=PathBus経路\n経路ソース=外部パス槽 5", "10,30")
    r_dup = inspect(pub_a + pub_b + cl_cons)
    assert [(r["start"], r["end"], r["state"]) for r in r_dup] == [
        (10, 14, "已匹配"), (15, 25, "重复写入"), (26, 30, "已匹配")
    ]

    # 3) Single-frame dropout (publisher missing at frame 20)
    pub_1 = pack_obj(25, 1, "Spline", "パスと曲線", "PathBus発行槽(0:無効)=7", "10,19")
    pub_2 = pack_obj(26, 1, "Spline", "パスと曲線", "PathBus発行槽(0:無効)=7", "21,30")
    r_drop = inspect(pub_1 + pub_2 + ep_cons)
    assert [(r["start"], r["end"], r["state"]) for r in r_drop] == [
        (10, 19, "已匹配"), (20, 20, "缺少来源"), (21, 30, "已匹配")
    ]

    # 4) Cross-scene isolation (publisher in scene 1 must NOT match consumer in scene 0)
    pub_other_scene = pack_obj(27, 1, "Spline", "パスと曲線", "PathBus発行槽(0:無効)=7", "10,30", scene=1)
    r_xscene = inspect(pub_other_scene + ep_cons)
    assert len(r_xscene) == 1 and r_xscene[0]["state"] == "缺少来源" and r_xscene[0]["scene"] == 0

    # Positive composite contour + mask bus chain
    c_a = pack_obj(28, 1, "Contour", "ベジェ輪郭", "出力スロット=3", "10,20")
    c_b = pack_obj(29, 2, "Contour", "ベジェ輪郭", "出力スロット=4", "10,20")
    c_bool = pack_obj(30, 3, "Contour", "複合輪郭", "輪郭A=3\n輪郭B=4\nマスク発行槽=2", "10,20")
    c_use = pack_obj(31, 4, "Layout3D", "統一クローン配列", "マスク槽(0:無効)=2", "10,20")
    r_ok = inspect(c_a + c_b + c_bool + c_use)
    assert len(r_ok) == 3 and all(r["state"] == "已匹配" for r in r_ok)
    print("Dependency spans, matching order, A07 path/cloner/contour/mask negative cases and curve report OK")


if __name__ == "__main__":
    check()
