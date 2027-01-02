"""Editable scene studies. Timings, layer maps and the gallery share the same cuts."""
from html import escape
from math import cos, sin, tau
import re

INK, BLUE, MINT, SUN, HOT, MILK = "090e1e", "5586ff", "5bf5da", "ffcb63", "ff6853", "fff4d5"


def localize(s):
    labels = s.split("|")
    if len(labels) != 4 or not all(labels):
        raise ValueError(s)
    return "".join(f'<span lang="{code}">{escape(label)}</span>'
                   for code, label in zip(("zh", "en", "ja", "ko"), labels))


class Reel:
    def __init__(self, g, files, name, title, first=""):
        self.g, self.name, self.title = g, name, title
        self.path = g.OUT / (name + ".aup2")
        self.prefix = first or files.get(self.path, "") or g.project(name)
        self.rate = int(re.search(r"^video.rate=(\d+)", self.prefix, re.M)[1])
        self.end = max((int(x.split(",")[-1])+1 for x in re.findall(
            r"^frame=([\d,]+)", self.prefix, re.M)), default=0)
        self.entries = []
        self.cues = []

    def put(self, layer, *parts, delay=0, length=None):
        duration = self.n-delay if length is None else length
        if delay < 0 or duration <= 0 or duration+delay > self.n or not parts:
            raise ValueError((self.name, layer, delay, duration))
        self.entries.append((layer, self.start+delay, duration, parts))

    def shot(self, label, detail, seconds=4, bg=INK):
        self.start = self.end
        self.n = seconds*self.rate
        self.end += self.n
        self.cues.append((self.start, label, detail))
        g = self.g
        self.put(0, g.shape("背景", color=bg), g.draw())
        scale = self.rate == 60
        y, size = (458, 29) if scale else (306, 20)
        self.put(16, g.text(f"{self.name[:2]}    /    {len(self.cues):02}        {label}",
                            size, MILK), g.draw(0, y))
        self.put(17, g.shape("四角形", 10 if scale else 7, MINT),
                 g.draw(g.line(-y, y), y+size+4, angle=45))

    def finish(self, files):
        count = len(re.findall(r"^\[\d+\]$", self.prefix, re.M))
        content = self.prefix.rstrip("\n") + "\n"
        last = {}
        for i, (layer, t, n, parts) in enumerate(sorted(self.entries, key=lambda a: a[:2]), count):
            if t < last.get(layer, self.cues[0][0]):
                raise ValueError((self.name, layer, t))
            last[layer] = t+n
            content += self.g.serialize(i, parts, n, t, layer)
        files[self.path] = content
        return self.index()

    def index(self):
        lines = [f'<details><summary>{self.name[:2]}　{localize(self.title)}</summary>',
                 f'<a href="{self.path.name}">{self.path.name}</a><ol>']
        for frame, label, detail in self.cues:
            minutes, seconds = divmod(frame // self.rate, 60)
            fraction = f"{frame % self.rate / self.rate:.3f}"[1:].rstrip("0").rstrip(".")
            lines.append(f'<li><time>{minutes:02}:{seconds:02}{fraction} · F{frame}</time>'
                         f'<b>{escape(label)}</b>{localize(detail)}</li>')
        return "\n".join(lines + ["</ol></details>"])


def openers(g, files):
    # Keep the hand-authored 1080p project settings and ColorIO plugin section.
    def scene(name, title, cues):
        reel = Reel(g, files, name, title, (g.OUT / (name + ".aup2")).read_text("utf-8"))
        reel.cues = cues
        return reel.index()

    motion = scene("01_2D_MotionGraphics_Showcase", "二维运动设计|Motion design|モーションデザイン|모션 디자인", [
        (0, "CURVE   /   PATH", "第 2 层手柄控制标题，第 4 层中间点控制星形轨迹|L2 handles drive the title. Move L4 points to change the star path|L2のハンドルで文字を調整。L4の中間点で星の軌道を変更|L2 핸들로 제목 조정. L4 중간점으로 별 궤적 변경"),
        (180, "STRIPS   /   JIGSAW", "条带转场接拼图。修改第 7 层逐字延迟|Strip wipe to jigsaw. Change letter delay on L7|帯切替からジグソーへ。L7で文字の遅延を変更|띠 전환과 퍼즐. L7에서 글자별 지연 조절"),
        (390, "GRID   /   RASTER", "替换第 8 层的 GRID，观察网格重排|Replace GRID on L8 to reflow the tiles|L8のGRIDを変更して再配置|L8의 GRID를 바꿔 격자 재배치"),
    ])
    light = scene("02_HDR_Cinema_Color_Lighting", "电影灯光与调色|Lighting and color|照明とカラー|조명과 색상", [
        (0, "KEY   /   FLARE", "移动第 2 层主光源，第 7 层耀斑跟随|Move the key on L2. The L7 flare follows|L2の主光源にL7のフレアが追従|L2 주광원을 따라 L7 플레어가 이동"),
        (180, "GLASS   /   GGX", "第 4 层粗糙度随时间增大。切换第 8 层调色观察变化|L4 roughness rises over time. Toggle L8 grading|L4の粗さが増加。L8のカラー処理を比較|L4 거칠기가 증가. L8 색보정 전후 비교"),
    ])
    return motion + "\n" + light


def particles(g, files):
    name = "03_3D_Particles_Voxel_Audio"
    # Keep the camera, model and spectrum intro ahead of the editable emitter studies.
    prefix = (g.OUT / (name+".aup2")).read_text("utf-8").split("[8]\nlayer=0\nframe=600,", 1)[0]
    if re.findall(r"^\[(\d+)\]$", prefix, re.M) != list("01234567"):
        raise ValueError("Unrecognized original 03 objects")
    r = Reel(g, files, name, "粒子实验室|Particle lab|パーティクル実験室|입자 실험실", prefix)
    if r.end != 600 or r.rate != 60:
        raise ValueError("Unexpected 03 intro length")
    put, shot = r.put, r.shot

    def field(layer, **opts):
        # The native emitter uses the input's dimensions as its output surface.
        settings = dict(p_pattern=0, p_life=3, p_prewarm=2, g_sprite=1,
                        g_size=8, g_a=MINT, g_b=BLUE, g_over=0, p_seed=187+layer)
        put(layer, g.shape("背景", color=MINT), g.draw(), g.fx("粒子本体", **(settings | opts)))

    def child(layer, source, **opts):
        settings = dict(p_pattern=0, g_rate=18, g_sprite=3, g_size=44, g_source=4,
                        p_prewarm=1.5, p_life=3, g_over=0, po_pad=800, p_seed=27+layer)
        put(layer, source, g.draw(), g.fx("粒子本体", **(settings | opts)))

    shot("EMISSION   /   FORGE", "风和重力拉弯火花。看第 3 层的三段颜色与尺寸|Wind and gravity bend the sparks. Inspect the three life stops on L3|風と重力で火花を曲げる。L3で寿命の3点を調整|바람과 중력으로 불꽃 궤적 조절. L3에서 세 단계 색과 크기 확인")
    field(2, g_source=1, g_x=-465, g_y=195, p_dir=-47, p_spread=38, p_speed=810,
          g_drag=.37, g_wind=94, g_grav=475, g_turb_on=1, g_turb=29, g_freq=2.1,
          g_rate=1250, g_sprite=2, g_size=7, g_life_curve=3, g_a=MILK, g_mid=SUN,
          g_b=HOT, g_mid_size=79, g_end=12, g_blend=0, pj_sc=48, g_out=48)
    field(3, g_source=1, g_x=-465, g_y=195, p_dir=-49, p_spread=53, p_speed=615,
          g_grav=317, g_rate=175, g_size=15, g_gain=1.6, g_alpha=47, g_end=11,
          g_a=SUN, g_b=HOT, g_blend=0, pj_sc=66)

    shot("EMISSION   /   TIDAL LOCK", "环形发射。移动汇聚点，观察涡旋和景深|Ring emitter with a moving attractor, vortex and focus falloff|リング放出。移動する収束点と渦、被写界深度|고리 방출, 움직이는 인력점과 소용돌이, 심도")
    field(2, g_source=4, g_radius=344, g_depth=370, p_speed=120, p_spread=360,
          g_vortex=132, g_turb_on=1, g_turb=21, g_freq=1.6, g_attract_on=1,
          g_attract=.86, g_tx="-315>315", g_ty="90>-90", g_rate=3300,
          g_dof=1, g_blur=10, g_mid=MINT, g_life_curve=3, g_mid_size=88, g_end=21,
          g_a=BLUE, g_b=MILK, g_alpha=76, g_blend=0)

    shot("EMISSION   /   CONTACT", "同一发射面内的粒子互撞。切换碰撞比较|Toggle collisions to compare the same box emitter|同じ矩形放出で衝突のオンとオフを比較|같은 사각 방출면에서 충돌 켜기와 끄기 비교")
    field(2, g_source=2, g_radius=145, g_rate=109, p_life=2.6, p_speed=165, p_spread=360,
          g_size=27, g_sprite=0, g_a=SUN, g_b=HOT, g_collide=1, g_rad=12.5,
          g_steps=3, g_bounce=88, g_friction=8, g_drag=.33, g_end=85, g_alpha=97)

    web = dict(g_source=3, g_radius=283, g_depth=230, g_rate=145, p_prewarm=3,
               p_speed=212, p_spread=360, g_turb_on=1, g_turb=71, g_freq=.69,
               g_vortex=31, g_drag=.31, g_cells=21, g_net_y=12, g_reach=172,
               g_line_on=1, g_width=1.8, g_line=76, g_size=10, g_alpha=95)
    shot("NETWORK   /   FILAMENTS", "自由飞行与近邻连线。缩短距离可断开网络|Free flight. Shorten reach to break links|自由飛行。距離を下げて接続を切る|자유 비행. 연결 거리를 줄여 선 끊기")
    field(2, **web)
    shot("NETWORK   /   FACETS", "沿用上一镜种子。加入三角面并逐渐增大连接距离|Same seed. Add facets and grow the connection radius|同じシードで三角面を加え、接続距離を伸ばす|같은 시드로 삼각면을 추가하고 연결 거리 늘리기")
    field(2, **(web | dict(g_face_on=1, g_face=34, g_shine=.58, g_reach="80>245")))

    shot("NETWORK   /   PIXEL RELEASE", "替换第 3 层的 FLOW。像素取色从字形散开|Replace FLOW on L3. Sampled pixels drift away from the letters|L3のFLOWを変更。画素の色を保ったまま文字を分散|L3 FLOW 교체. 글자에서 샘플링한 색으로 입자 분산")
    put(2, g.text("FLOW", 295, MINT), g.draw(),
        g.effect("領域拡張", 上=250, 下=250, 左=300, 右=300),
        g.fx("粒子本体", p_pattern=0, g_source=0, g_sample=0,
             g_grid_x=194, g_motion="0>95", g_rate=7300, g_sprite=0, g_size=7,
             g_over=0, g_tint_on=0, p_life=3, p_prewarm=3, p_speed=97, p_spread=360,
             g_wind=58, g_vortex=24, g_line_on=1, g_line=47, g_cells=60, g_reach=45))

    shot("PER PARTICLE   /   TYPE ORBIT", "按字符选材，每粒独立弹入并公转|Emit letters with per-particle bounce and orbit|文字ごとに弾み登場と公転を重ねる|글자별로 튀어 오르기와 공전 결합")
    child(2, g.text("ORBIT", 98, SUN), join_pm=1, pm_type=0, pm_text="ORBIT",
          g_radius=230, p_speed=94, p_spread=360,
          g_size=54, po_sub=9, po_extra=1, join_ls=1, ls_curve=1, ls_sc1=40)

    shot("PER PARTICLE   /   AFTERIMAGE", "替换第 3 层的圆环。逐粒缩放、残像和风力|Replace the ring on L3. Scale, afterimage and wind per sprite|L3の輪を差し替え。粒ごとの拡縮と残像、風|L3 고리 교체. 입자별 크기와 잔상, 바람 조절")
    child(2, g.shape(size=144, width=17, color=HOT), g_source=5, g_radius=375,
          p_speed=143, p_spread=59, p_dir=-85, g_size=55, pj_sc=38, join_wf=1,
          wf_gy=48, wf_wx=54, wf_curl=39, po_sub=7, po_extra=28)

    shot("PER PARTICLE   /   CUSTOM STACK", "展开输出，修改逐粒表达式中的公转速度。目标点从左移到右|Edit orbit speed in the inline stack. The attractor crosses the frame|出力の式で公転速度を変更。引力点は左右に移動|출력 수식에서 공전 속도 변경. 인력점은 좌우 이동")
    child(2, g.text("+", 100, MILK), g_radius=320, g_rate=25,
          g_line_on=1, g_reach=134, g_width=1.6, g_line=67, g_a=MINT,
          p_speed=52, p_spread=360, join_at=1, at_x="-260>260", at_y=0, at_rad=980,
          at_str=485, at_funnel=68, po_sub=4, po_extra=2,
          po_stack="orbit 0 0 0 115 0 320 25 0 45 0")
    shot("FUSION   /   SIGNAL", "只用第 3 层万象粒子。弹入、上升螺旋与三角网共享位置|Wanxiang Particles on L3. Bounce, rising spiral and facets share one emitter|L3の万象粒子だけで弾み登場・上昇らせん・三角面を連動|L3 만상 입자에서 튀기, 상승 나선, 삼각망이 같은 좌표 공유", 6)
    r.prefix = re.sub(r"(?m)^cursor.frame=\d+$", f"cursor.frame={r.start+60}", r.prefix)
    r.prefix = re.sub(r"(?m)^cursor.layer=\d+$", "cursor.layer=2", r.prefix)
    field(2, **(web | dict(g_face_on=1, g_face=23, g_shine=.24, g_line=63, g_alpha=89,
               g_sprite=2, g_size=9, g_life_curve=3, g_a=SUN, g_mid=MINT, g_b=BLUE,
               g_end=24, g_vortex=77, g_rate=186, po_sub=9, po_extra=4)))
    put(6, g.text("S I G N A L", 69, MILK), g.draw())
    r.cues[:0] = [
        (0, "CAMERA   /   METAL", "第 2 层相机只控制第 3 层模型|L2 camera affects only the L3 model|L2のカメラはL3のモデルだけを制御|L2 카메라로 L3 모델만 제어"),
        (360, "FLOW   /   SPECTRUM", "第 9 层放入音频，驱动第 6 层频谱|Add audio to L9 to drive the spectrum on L6|L9に音声を置いてL6の波形を駆動|L9에 오디오를 넣어 L6 스펙트럼 구동"),
    ]
    return r.finish(files)


def physics(g, files):
    r = Reel(g, files, "17_Dynamics_Lab", "动力学实验室|Dynamics lab|動力学実験室|동역학 실험실")
    put = r.put

    def world(label, note, mode=0, **kwargs):
        r.shot(label, note)
        put(1, g.fx("2D物理場", world_id=len(r.cues), grav_mode=mode, substeps=8,
                    floor_y=236, ceil_on=1, ceil_y=-236, left_x=-562, right_x=562,
                    pw_debug=0, guide_on=0, **kwargs), g.draw())

    def body(i, source, x, y, **params):
        put(i, source, g.draw(x, y), g.fx("2D剛体", p2_world_id=len(r.cues), **params))

    def disk(i, x, y, size, color, **kwargs):
        body(i, g.shape(size=size, color=color), x, y, p2_shape=1, **kwargs)

    world("DROP   /   LETTERS", "一个字母一个刚体。调初速与弹性|One body per letter. Change velocity and bounce|1文字ずつ初速と反発を変更|글자별 초기 속도와 탄성 변경")
    for i, letter in enumerate("IMPACT"):
        body(2+i, g.text(letter, 130, (MINT, MILK, SUN)[i%3]), (i-2.5)*143, -155+i*28,
             p2_auto=0, p2_cw=42 if i==0 else 98, p2_ch=107, p2_vx=145-51*i,
             p2_rest=.68, p2_angvel=29*(-1)**i, p2_mass=1+i*.18)
    world("CHAIN   /   DOMINO", "圆球触发休眠骨牌。改变间距试试|A rolling ball wakes the tiles. Vary their spacing|球が休眠中のドミノを起動。間隔を調整|공이 정지한 도미노를 깨움. 간격 변경")
    disk(2, -502, 93, 108, HOT, p2_mass=5, p2_vx=613, p2_rest=.28)
    for i in range(10):
        tile = g.shape("四角形", 160, (MINT, BLUE, MILK)[i%3]) | {"縦横比": 80}
        body(3+i, tile, -336+i*82, 156, p2_auto=0, p2_cw=32, p2_ch=160,
             p2_fric=.76, p2_rest=.16, p2_dormant=1)

    world("GRAVITY   /   ORBIT", "中心引力加切向初速。把初速调零试试|Central attraction with tangential launch. Try zero speed|中心引力に接線初速を追加。初速ゼロと比較|중심 인력과 접선 속도. 초기 속도 0과 비교", 1, grav_rad_str=7)
    put(2, g.shape(size=61, width=5, color=SUN), g.draw())
    for i in range(8):
        a = i*tau/8
        radius = 131 if i%2 else 198
        speed = (700*radius / (1+.002*radius))**.5
        disk(3+i, round(radius*cos(a)), round(radius*sin(a)), 26+i*2, (MINT, SUN)[i%2],
             p2_vx=round(-sin(a)*speed), p2_vy=round(cos(a)*speed))
    world("GRAVITY   /   REPULSE", "中心斥力推开静止的球。与上一镜对照|Radial repulsion from rest. Compare with the orbit|静止した球を中心斥力で押し出す|정지한 공이 중심 척력으로 퍼짐", 2, grav_rad_str=5)
    put(2, g.shape(size=35, width=5, color=HOT), g.draw())
    for i in range(10):
        a = (i+.25)*tau/10
        disk(3+i, round(71*cos(a)), round(71*sin(a)), 35, (HOT, MILK)[i%2], p2_rest=.82)
    world("MAGNETS   /   +450      -450", "零重力。左侧正磁力吸引，右侧负磁力排斥，半径均为 240 像素|Zero gravity. Left attracts, right repels within 240 px|無重力。左が吸引、右が反発。半径は240 px|무중력. 왼쪽은 인력, 오른쪽은 척력. 반경 240 px", 3)
    for j, x in enumerate((-280, 280)):
        color = (MINT, HOT)[j]
        put(2+j, g.shape(size=480, width=2, color="23324a"), g.draw(x))
        disk(4+j, x, 0, 86, color, p2_btype=1, p2_magnet=450*(-1)**j, p2_mag_rad=240)
        put(14+j, g.text(("＋", "−")[j], 50, INK), g.draw(x, -4))
        for i in range(4):
            a = (i+.5)*tau/4
            disk(6+j*4+i, x+round(140*cos(a)), round(140*sin(a)), 32, MILK, p2_rest=.75)

    world("LINKS   /   ROD     SPRING     MOTOR", "三枚固定支点。左为摆杆，中为弹簧，右为铰链电机|World anchors. Rod, spring and motor from left to right|固定支点。左からロッド、バネ、モーター|고정 지점. 왼쪽부터 막대, 스프링, 모터", 0, grav_y=4.2)
    for i, x in enumerate((-370, 0, 370)):
        put(2+i, g.shape(size=16, color=MILK), g.draw(x,-35))
        settings = (dict(p2_vx=96),dict(p2_jstiff=36,p2_jdamp=.7,p2_vy=184),dict(p2_jmotor=130))[i]
        disk(5+i, x+105, 24, 85, (MINT,SUN,HOT)[i], p2_jtype=i+1,
             p2_jtarget=0, p2_janchor_x=x, p2_janchor_y=-35, **settings)

    def deform(source, engine, y, **params):
        put(2, source, g.draw(0, y), g.fx("2D剛体", p2d_engine=engine, xp_floor_y=217,
                                          xp_sub=7, **params))
    r.shot("XPBD   /   FABRIC", "比较风力和弯曲柔度|Compare wind and bending compliance|風力と曲げ柔度を比較|바람과 굽힘 유연성 비교")
    deform(g.text("SILK", 238, MINT), 2, -80, xp_wind=287, xp_comp=.001, xp_bcomp=.004,
           xp_grav=210, xp_nx=23, xp_ny=12)
    r.shot("XPBD   /   SQUASH", "软体落地，观察轮廓的挤压与恢复|Observe compression and recovery at impact|着地時のつぶれと復元を観察|연체 착지 시 압축과 복원 관찰")
    deform(g.shape(size=241, color=SUN, width=65), 3, -126, xp_wind=25, xp_grav=596,
           xp_nx=15, xp_ny=15, xp_comp=.002)
    r.shot("XPBD   /   FRACTURE", "0.65 秒后偏心破碎。改随机种子与冲击中心|Off-centre fracture at 0.65 s. Vary seed and impact point|0.65秒後に破砕。シードと衝撃位置を変更|0.65초 후 파쇄. 시드와 충격 중심 변경")
    deform(g.text("BREAK", 175, HOT), 1, -24, xp_trig=.65, xp_grav=415,
           xp_shards=68, xp_imp_f=315, xp_imp_x=-95, xp_imp_y=24, xp_seed=341)
    return r.finish(files)  # physics


def models(g, files):
    r = Reel(g, files, "18_3D_Studio", "三维摄影棚|3D studio|3Dスタジオ|3D 스튜디오")
    put, shot = r.put, r.shot

    def model(kind, **opts):
        return g.fx("Mesh3D_HardwarePBR", **(dict(model_type=kind, sync_camera=0,
                    ground_mode=0, auto_spin=24, albedo_col=MILK,
                    rim_col=MINT, key_int=4.5, ibl_int=1.15) | opts))

    shot("MATERIAL   /   POLISH", "球体由粗糙金属过渡至镜面。观察环境反射|Rough metal to polished. Watch the environment reflection|粗い金属から鏡面へ。環境反射を観察|거친 금속에서 거울 표면으로. 환경 반사 확인")
    put(2, model(0, metallic=.98, roughness="0.82>0.055", iridescence=0,
                 ibl_rot="-150>150", albedo_col="ffbe83", cam_dist=4.6), g.draw())
    shot("LIGHT   /   PENUMBRA", "转动主光，比较软阴影与接触阴影|Rotate the key light and soften the cast shadow|キーライトを回し影の柔らかさを変更|주 조명 회전과 그림자 부드러움 변경")
    put(2, model(1, ground_mode=1, cast_shadows=1, shadow_soft="0.006>0.046",
                 key_azim="-69>75", key_elev=36, ao_strength=.88, metallic=.24,
                 roughness=.29, cam_pitch=23, cam_dist=5.4, albedo_col=BLUE), g.draw())
    shot("COATING   /   THIN FILM", "旋转圆环并改变薄膜厚度|Spin the torus and vary film thickness|トーラスを回転し薄膜の厚さを変更|토러스 회전과 박막 두께 변화")
    put(2, model(2, iridescence=1, film_nm="160>930", clearcoat=.9, rx=23,
                 metallic=.72, roughness=.14, cam_dist=5.1, auto_spin=51), g.draw())
    shot("TYPE   /   ALLOY", "修改文字、挤出厚度和倒角|Edit the title, extrusion and bevel|文字と押出厚み、面取りを変更|문자, 돌출 두께, 경사면 변경")
    put(2, g.fx("立体文字", content="ALLOY", font_size=171, rot_y="-34>34", extrude_depth=55,
                bevel_size=7, pbr_metal=.89, pbr_rough=.21, front_col=MILK, side_col=BLUE), g.draw())
    shot("ARRAY   /   5 x 3 x 3", "45 个立方体由密排到展开|45 cubes expand from a tight lattice|45個の立方体の間隔を拡大|45개 큐브 간격 확장")
    put(2, g.fx("立体モデル", family_mode=1, prim_kind=10, prim_cam3d=2,
                cg_nx=5, cg_ny=3, cg_nz=3, cg_size=.28, cg_spread="0.3>0.61",
                p1_res_w=1280, p1_res_h=720, p1_mat_metallic=.73, p1_mat_rough=.19,
                p1_rot_x=18, mat_albedo="7ab6ff", auto_spin=26), g.draw())
    shot("CAMERA   /   PARALLAX", "第 2 层相机同时环绕两个深度不同的模型|L2 camera orbits two models at different depths|L2のカメラで奥行きの違う2体を周回|L2 카메라로 깊이가 다른 두 모델 주위 이동")
    put(1, g.camera(X=g.line(-610,510), Y=g.line(-140,130), Z=-1240, 対象レイヤー数=2))
    for i, (kind, pos, color) in enumerate(((3,(-210,0,145),MINT),(1,(202,0,-143),HOT))):
        put(2+i, model(kind, sync_camera=1, host_mesh=1, cam_scale=175,
                       albedo_col=color, roughness=.29, metallic=.48), g.draw(*pos))
    shot("PARTICLES   /   DISPERSION", "模型先渲染为带透明度的图像，再由粒子拆散|Render to alpha then disperse the model into particles|透明背景のモデルを粒子に分解|투명 배경으로 렌더링한 모델을 입자로 분해")
    put(2, model(3, albedo_col=SUN, roughness=.23, metallic=.72, rx=14),
        g.draw(), g.fx("粒子化崩解", px_prog="0>95", px_cell=6, px_blast=280))
    return r.finish(files)  # models


def lights(g, files):
    r = Reel(g, files, "04_Shadow_and_Light", "光刃与镜头光晕|Saber and lens flares|光刃とレンズフレア|광선과 렌즈 플레어")
    put, shot = r.put, r.shot
    shot("SABER   /   TRACE", "替换文字，沿透明轮廓扫过|Replace the text and trace its alpha edge|文字を変えて透明輪郭を走査|글자를 바꾸고 알파 윤곽 따라 그리기")
    put(2, g.text("PULSE", 195, "224164"), g.draw(),
        g.fx("光刃", en_shape=1, en_style=1, en_sweep=0, en_mix=1, en_end="1>100",
             en_width=3.2, en_radius=69, en_custom=1, en_color=MILK, en_tint=MINT))
    shot("SABER   /   CORONA", "等离子圆弧与光晕分层|Plasma arc and flare on separate layers|プラズマ円弧とフレアを別レイヤーで調整|플라스마 원호와 플레어 레이어 개별 조정")
    put(2, g.shape(size=405, width=4, color=MINT), g.draw(),
        g.fx("光刃", en_shape=3, en_style=7, en_bolts=4, en_rad=200, en_angle="-90>270",
             en_mix=0, en_width=5, en_glow=1.5, en_end=88))
    put(3, g.fx("レンズフレア光源", lf_style=2, lf_src=0, lf_x="-210>210", lf_y=-78,
                lf_size=54, lf_gain=.73, lf_handles=0), g.draw())
    shot("FLARE   /   ECLIPSE", "第 2 层点光源移动，耀斑沿第 3 层圆形轮廓被遮住|The moving light on L2 passes behind the silhouette of the disk on L3|L2の点光源が移動し、L3の円の輪郭でフレアを遮ります|2번 레이어의 점광원이 이동하며 3번 레이어 원의 윤곽을 따라 플레어가 가려집니다")
    put(1, g.fx("3D空間光源", l3o_slot=3, l3o_kind=0, l3o_col=SUN, l3o_int=175, l3o_vis=0),
        g.draw(g.line(-441,441), -26))
    put(2, g.shape(size=291, color="293554"), g.draw())
    put(3, g.fx("レンズフレア光源", lf_src=1, lf_slot=3, lf_style=1, lf_occ=1, lf_mask=3,
                lf_clip=1, lf_dim=100, lf_radius=24, lf_gain=1.24, lf_size=92), g.draw())
    return r.finish(files)  # lights


def camera_and_wipes(g, files):
    camera = Reel(g, files, "10_Cameras", "空间曲线运镜|Camera choreography|空間曲線カメラ|공간 곡선 카메라")
    camera.cues = [
        (0, "ORBIT", "九个机位和独立注视点沿张力曲线运动。分轴设置缓动，再用虚拟空对象叠加公转、翻滚、推拉和视角变化。"
         "|A nine-key TCB path with an independent target and per-axis easing. The virtual null adds orbit, roll, dolly and field of view."
         "|9点のTCB曲線でカメラと注視点を別々に動かし、軸別の緩急に空リグの公転、ロール、距離、画角を重ねます。"
         "|9개 키로 카메라와 주시점을 별도로 움직입니다. 축별 이징에 가상 널의 공전, 롤, 거리, 화각 변화를 더합니다."),
    ]
    wipes = Reel(g, files, "11_Transitions", "形状转场|Shape wipes|図形ワイプ|도형 전환")
    for offset, (after, (label, _, detail)) in enumerate(sorted(g.SHAPE_INSERTS.items())):
        # The first screen is the outgoing scene for preset 01.
        wipes.cues.append(((after + 1 + offset) * g.SPAN, label.replace("-", " ").upper(), detail))
    return camera.index() + "\n" + wipes.index()


def rhythm(g, files):
    r = Reel(g, files, "13_BPM", "节拍编排|Rhythm arrangements|ビート構成|리듬 구성")
    # Pickup to the next downbeat (120 BPM, 4/4).
    if r.end % 60:
        r.shot("120 BPM   /   COUNT IN", "两拍预备|Two-beat pickup|2拍の予備|두 박자 준비", 1)
        for i in range(2):
            r.put(2, g.text(str(2-i), 210, MINT), g.draw(), delay=i*15, length=15)

    def pulse(layer, source, x, div, style, strength=94, **opts):
        if style:
            opts["bm_pstr"] = strength
        r.put(layer, source, g.draw(x), g.fx("BPM同期MAD", bm_src=3, bm_div=div,
                                            bm_preset=style, **opts))

    r.shot("GROOVE   /   1     2     4", "半音符、四分与八分同步。修改工程 BPM|Half, quarter and eighth notes. Change project BPM|2分・4分・8分音符。プロジェクトのBPMを変更|2분, 4분, 8분음표. 프로젝트 BPM 변경")
    for i, (div, color) in enumerate(((1, BLUE),(2, MINT),(3, SUN))):
        x = (i-1)*345
        pulse(2+i, g.shape(size=186, width=26, color=color), x, div, 3, 110)
        r.put(6+i, g.text(("1/2", "1/4", "1/8")[i], 28, MILK), g.draw(x, 173))
    r.shot("SYNC   /   ECHO", "标题按四分音符弹动，底图按八分音符产生分身|Quarter-note title over eighth-note echoes|4分音符の文字と8分音符の分身|4분음표 제목과 8분음표 잔상")
    pulse(2, g.shape(size=380, width=29, color=BLUE), 0, 3, 0,
          bm_pattern=8, bm_curve=1, bm_zoom=17, bm_rgb=4)
    pulse(3, g.text("ECHO", 166, MILK), 0, 2, 3, 86)
    r.shot("SYNC   /   3 AGAINST 2", "三连切片和八分摆动共用网格|Triplet slices and eighth-note swings on one grid|共通グリッドで3連スライスと8分の揺れ|같은 격자에서 셋잇단음표 슬라이스와 8분음표 흔들기")
    pulse(2, g.text("TRI", 180, HOT), -252, 5, 0, bm_pattern=5, bm_curve=2, bm_rot=9)
    pulse(3, g.text("TWO", 160, MINT), 228, 3, 4)
    return r.finish(files)  # rhythm


def lines(g, files):
    r = Reel(g, files, "08_Objects", "集中线对照|Speed lines|集中線の比較|집중선 비교")
    r.shot("SMOOTH     /     FLASH", "左侧平滑，右侧逐帧闪烁。调整第 4 层刷新间隔|Smooth left, flashing right. Adjust the hold on L4|左は連続、右は点滅。L4で更新間隔を調整|왼쪽 연속, 오른쪽 깜빡임. L4에서 갱신 간격 조절")
    for i,x in enumerate((-305,305)):
        r.put(2+i, g.fx("集中線", sl_w=580, sl_h=414, sl_rx=134, sl_ry=101,
                        sl_rand_flash=i, sl_seed=2026, sl_col=MINT, sl_th=1.5,
                        **({"sl_flash_step":1, "sl_flash_power":80} if i else {})), g.draw(x,-23))
        r.put(4+i, g.text(("SMOOTH","FLASH")[i], 31, MILK), g.draw(x,-23))
    return r.finish(files)


def extend(g, files):
    return "\n".join(fn(g, files) for fn in (openers, particles, lights, lines, camera_and_wipes, rhythm, physics, models))
