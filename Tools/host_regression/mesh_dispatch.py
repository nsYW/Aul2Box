"""Verify that Script Control submits a camera-synced sphere rather than an image plane."""
import argparse
from pathlib import Path

import numpy as np

from standard_output import capture, DOCS


def verify(folder):
    scene = (DOCS/'GfxCore-Layer-Depth.aup2').read_text('utf-8-sig').split('[0]\n')[0]
    script = ("local m=obj.module('Mesh3D'); obj.clearbuffer('object',640,360); "
              "local c=obj.getoption('camera_param'); local t=m.prepare_render({width=640,height=360,model_type=0,has_model_type=1,"
              "camera_in_pixels=true,cam_x=c.x,cam_y=c.y,cam_z=c.z,target_x=c.tx,target_y=c.ty,target_z=c.tz,"
              "cam_roll=c.rz or 0,focal_px=c.d or 0,script_camera=true,use_explicit_cam=true,sync_camera=true,host_mesh=true,cam_scale=180,ground_plane=false,override_material=true,"
              "albedo_hex=0x1698ff,roughness=.4,metallic=.1}); "
              "obj.effect('Mesh3D::Dispatch','token',t,'token_str',string.format('%.0f@%.0f',t,obj.effect_id))")
    cams = [(0,0,-1024),(-766.5,-298.03,-610.13),(1024,0,-1),(0,0,1024)]
    for i,(x,y,z) in enumerate(cams):
        a,b = 2*i,2*i+1
        scene += f"""[{a}]
layer=0
frame={i},{i}
[{a}.0]
effect.name=カメラ制御
X={x}
Y={y}
Z={z}
目標X=0.00
目標Y=0.00
目標Z=0.00
傾き=0.00
視野角=45.00
対象レイヤー数=1
[{b}]
layer=1
frame={i},{i}
[{b}.0]
effect.name=図形
図形の種類=四角形
サイズ=640
[{b}.1]
effect.name=スクリプト制御
スクリプト={script}
[{b}.2]
effect.name=標準描画
X=0.00
Y=0.00
Z=0.00
拡大率=100.00
グループ制御=1
"""
    dims = []
    def measure(index,block):
        bgr=np.frombuffer(block,dtype=np.uint8).reshape(360,640,3)
        y,x=np.where(bgr.max(axis=2)>4)
        dims.append((int(np.ptp(x)+1),int(np.ptp(y)+1),len(x)))
        print(index,dims[-1])
    print(capture(folder, scene, len(cams), 0, inspect_frame=measure)[1])
    assert all(60<=w<=300 and abs(w-h)<=2 and .73*w*h<=area<=.82*w*h for w,h,area in dims),dims
    assert max(d[0] for d in dims)-min(d[0] for d in dims)<=3,dims
if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--profile", type=Path, required=True)
    verify(parser.parse_args().profile)
