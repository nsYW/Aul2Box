---@meta aul2_sdk
--- Public Third-Party Lua SDK for Aul2Box on AviUtl2.
--- Zero lock-in: every entry gracefully degrades to vanilla `obj.*` or pure Lua
--- when Aul2Box native plugins are not installed.

---@class Aul2Camera
---@field x number Camera eye X (AviUtl2 pixels)
---@field y number Camera eye Y (AviUtl2 pixels)
---@field z number Camera eye Z (AviUtl2 pixels)
---@field tx number Camera target X (AviUtl2 pixels)
---@field ty number Camera target Y (AviUtl2 pixels)
---@field tz number Camera target Z (AviUtl2 pixels)
---@field ux number Camera up X (screen up; default 0)
---@field uy number Camera up Y (screen up; default -1)
---@field uz number Camera up Z (screen up; default 0)
---@field rz number Roll angle in degrees (0 when already baked into `ux,uy,uz`)
---@field d number Focal distance in pixels
---@field editing number 1 when synced from Mesh3D right-click edit view, else 0
---@field mode number Host camera_mode (0=off, 1=render, 2=edit)

---@class Aul2SceneLight
---@field kind number 0=point, 1=directional, 2=spot, 3=beam, 4=rect
---@field x number
---@field y number
---@field z number
---@field dx number
---@field dy number
---@field dz number
---@field r number
---@field g number
---@field b number
---@field power number
---@field outer number
---@field inner number
---@field rays number
---@field rainbow boolean

---@class Aul2QuadBatch
local Aul2QuadBatch = {}

---@return Aul2QuadBatch
function Aul2QuadBatch:clear() end

---@return integer
function Aul2QuadBatch:count() end

---@param x0 number
---@param y0 number
---@param z0 number
---@param x1 number
---@param y1 number
---@param z1 number
---@param x2 number
---@param y2 number
---@param z2 number
---@param x3 number
---@param y3 number
---@param z3 number
---@param u0? number
---@param v0? number
---@param u1? number
---@param v1? number
---@param u2? number
---@param v2? number
---@param u3? number
---@param v3? number
---@return Aul2QuadBatch
function Aul2QuadBatch:add(x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3, u0, v0, u1, v1, u2, v2, u3, v3) end

---@param cx number
---@param cy number
---@param cz? number
---@param rw number
---@param rh number
---@param rot_deg? number
---@param u0? number
---@param v0? number
---@param u1? number
---@param v1? number
---@return Aul2QuadBatch
function Aul2QuadBatch:add_rect(cx, cy, cz, rw, rh, rot_deg, u0, v0, u1, v1) end

---@param alpha? number
---@return boolean used_native
function Aul2QuadBatch:flush(alpha) end

---@class Aul2SdkFx
local Aul2SdkFx = {}

---@param o? table AviUtl2 `obj` table (defaults to global `obj`)
---@param radius number Blur radius in pixels
---@param opts? { radius_x?: number, radius_y?: number, aspect?: number, fix_size?: boolean, force?: boolean }
---@return boolean used_native
function Aul2SdkFx.blur(o, radius, opts) end

---@param o? table
---@param opts? { threshold?: number, soft_knee?: number, intensity?: number, radius?: number, color?: integer, anamorphic?: number, blend_mode?: integer }
---@return boolean used_native
function Aul2SdkFx.glow(o, opts) end

---@param o? table
---@param opts? { width?: number, color?: integer, alpha?: number, shadow_off_x?: number, shadow_off_y?: number, shadow_blur?: number, shadow_color?: integer, shadow_alpha?: number }
---@return boolean used_native
function Aul2SdkFx.outline(o, opts) end

---@param o? table
---@param opts? { key_color?: integer, tolerance?: number, softness?: number, despill?: number, feather?: number, choke?: number, view_matte?: boolean }
---@return boolean used_native
function Aul2SdkFx.chromakey(o, opts) end

---@param o? table
---@param opts? { mode?: integer, strength?: number, scale?: number, octaves?: integer, speed?: number, seed?: integer, chroma?: number }
---@return boolean used_native
function Aul2SdkFx.noise(o, opts) end

---@param o? table
---@param opts? { scale?: number, filter?: integer, sharpen?: number, line_thin?: number, anti_ring?: number }
---@return boolean used_native
function Aul2SdkFx.resize(o, opts) end

---@param o? table
---@param alpha_threshold? number
---@return table|nil stats
function Aul2SdkFx.stats(o, alpha_threshold) end

---@class Aul2SdkBatch
local Aul2SdkBatch = {}

---@param o? table
---@param capacity? integer
---@return Aul2QuadBatch
function Aul2SdkBatch.quads(o, capacity) end

---@class Aul2SdkScene
local Aul2SdkScene = {}

---@param o? table
---@return Aul2Camera|nil
function Aul2SdkScene.camera(o) end

---@param o? table
---@param slot? integer Light slot 1..8
---@return Aul2SceneLight|nil
function Aul2SdkScene.light(o, slot) end

---@param o? table
---@param wx number
---@param wy number
---@param wz number
---@param cam? Aul2Camera
---@return number|nil sx, number|nil sy, number|nil depth_m
function Aul2SdkScene.project(o, wx, wy, wz, cam) end

---@class Aul2SdkAudio
local Aul2SdkAudio = {}

---@param o? table
---@param band? integer 1=overall, 2=bass, 3=mid, 4=high, 5=beat
---@param source? integer
---@param layer? integer
---@return number
function Aul2SdkAudio.level(o, band, source, layer) end

---@param o? table
---@param source? integer
---@param layer? integer
---@return number|nil bpm
function Aul2SdkAudio.bpm(o, source, layer) end

---@class Aul2SdkMath
local Aul2SdkMath = {}

---@param x number
---@param lo number
---@param hi number
---@return number
function Aul2SdkMath.clamp(x, lo, hi) end

---@param a number
---@param b number
---@param t number
---@return number
function Aul2SdkMath.lerp(a, b, t) end

---@param e0 number
---@param e1 number
---@param x number
---@return number
function Aul2SdkMath.smoothstep(e0, e1, x) end

---@param seed? number
---@param id? number
---@param frame? number
---@return number
function Aul2SdkMath.rand01(seed, id, frame) end

---@param id? integer
---@param t number
---@return number
function Aul2SdkMath.ease(id, t) end

---@param x1 number
---@param y1 number
---@param x2 number
---@param y2 number
---@param n integer
---@return number[]
function Aul2SdkMath.bezier_lut(x1, y1, x2, y2, n) end

---@param x number
---@param y number
---@param z number
---@param octaves? integer
---@param lacunarity? number
---@param gain? number
---@return number
function Aul2SdkMath.fbm3(x, y, z, octaves, lacunarity, gain) end

---@param w? number
---@param x? number
---@param y? number
---@param z? number
---@return table
function Aul2SdkMath.quat(w, x, y, z) end

---@class Aul2SdkMem
local Aul2SdkMem = {}

---@param slot string|integer
---@return string cache_name
function Aul2SdkMem.slot(slot) end

---@param o? table
---@param slot string|integer
---@param src? string
---@return boolean
function Aul2SdkMem.publish(o, slot, src) end

---@param o? table
---@param slot string|integer
---@param dst? string
---@return boolean
function Aul2SdkMem.read(o, slot, dst) end

---@param buf_a? string
---@param buf_b? string
---@return table pingpong
function Aul2SdkMem.pingpong(buf_a, buf_b) end

---@class Aul2SdkPathBus
---@field build function # build(ctrl_pts, opts)
---@field publish function # publish(obj, slot, ctrl_pts, opts)
---@field get function # get(slot)
---@field sample function # sample(path_or_slot, u)
---@field publish_from_alpha function # publish_from_alpha(obj, slot, max_pts, opts)

---@class Aul2SdkField93
---@field eval function # eval(obj, x, y, z, idx, total, cfg, prepared_mask)
---@field combine function # combine(w_base, w_field, mode)

---@class Aul2SdkCloner
---@field compute_transforms function # compute_transforms(obj, cfg)
---@field draw function # draw(obj, items, opts)

---@class Aul2SdkMaskBus
---@field buf_name function # buf_name(slot)
---@field combine_value function # combine_value(prev, cur, bool_op)
---@field get function # get(slot, obj)
---@field clear function # clear(slot)
---@field publish function # publish(obj, slot, opts)
---@field apply_effect_mask function # apply_effect_mask(obj, pre_buf, slot, opts)

---@class Aul2SdkVectorShape
---@field build_points function # build_points(shape_type, cfg)
---@field offset_polygon function # offset_polygon(pts, delta, closed, miter_limit)
---@field trim_path function # trim_path(pts, trim0, trim1, offset, closed)
---@field publish_to_pathbus function # publish_to_pathbus(obj, slot, pts, closed)
---@field render_gpu function # render_gpu(obj, pts, cfg)

---@class Aul2SdkWarpCore
---@field buffer_name function # buffer_name(slot)
---@field get function # get(slot, obj)
---@field clear function # clear(obj, slot, w, h, max_range, opts)
---@field accumulate_stage function # accumulate_stage(obj, slot, stage_kind, params)
---@field resolve function # resolve(obj, slot, opts)

---@class Aul2SdkFieldFluidBus
---@field buffer_name function # buffer_name(slot)
---@field get function # get(slot, obj)
---@field publish function # publish(obj, slot, cfg)
---@field sample_vel function # sample_vel(slot, x, y, z, t, obj)

---@class Aul2SdkTrackBus
---@field get function # get(slot, obj)
---@field publish function # publish(obj, slot, cfg)
---@field eval_offset function # eval_offset(slot, ref_x, ref_y)

---@class Aul2SdkTimeDelayCore
---@field has_gpu_ring function # has_gpu_ring(obj)
---@field push_frame function # push_frame(obj, key, frame_idx, max_frames, src_buf)
---@field has_frame function # has_frame(obj, key, target_frame)
---@field fetch_frame function # fetch_frame(obj, key, target_frame, out_cache_name, opts)
---@field eval_stagger function # eval_stagger(obj, idx, total, cfg)

---@class Aul2SdkModulatorBus
---@field publish function # publish(obj, slot, cfg)
---@field get function # get(slot)
---@field eval function # eval(slot, default_val, opts)

---@class Aul2SdkScene3DBus
---@field get_camera function # get_camera(obj)
---@field publish_light function # publish_light(slot, light_cfg)
---@field get_lights function # get_lights()
---@field query_mesh3d_scene function # query_mesh3d_scene(obj)
---@field project_point function # project_point(cam, px, py, pz)

---@class Aul2SdkEngines
---@field path? Aul2SdkPathBus
---@field field93? Aul2SdkField93
---@field cloner? Aul2SdkCloner
---@field mask? Aul2SdkMaskBus
---@field vector? Aul2SdkVectorShape
---@field warp_core? Aul2SdkWarpCore
---@field fluid_field? Aul2SdkFieldFluidBus
---@field track? Aul2SdkTrackBus
---@field time_delay? Aul2SdkTimeDelayCore
---@field mod? Aul2SdkModulatorBus
---@field scene3d? Aul2SdkScene3DBus

---@class Aul2Sdk
---@field engine Aul2SdkEngines
---@field api_version integer Major API version
---@field version string SemVer string ("1.0.0")
---@field fx Aul2SdkFx
---@field batch Aul2SdkBatch
---@field scene Aul2SdkScene
---@field audio Aul2SdkAudio
---@field math Aul2SdkMath
---@field mem Aul2SdkMem
local aul2_sdk = {}

---@return boolean
function aul2_sdk.available() end

---@param capability '"fx"'|'"batch"'|'"scene"'|'"audio"'|'"math"'|'"mem"'|'"core"'|'"perfopt"'|'"gfxcore"'|'"mesh3d"'
---@param o? table
---@return boolean
function aul2_sdk.has(capability, o) end

---@class Aul2WrapOptions
---@field accelerate? boolean Transparently accelerate compatible vanilla `obj.effect` filters (`ぼかし`, `発光`, `縁取り`, `クロマキー`, `ノイズ`) and enrich `obj.getoption("camera_param")` in `camera_mode == 2`

---@class Aul2WrappedObj : AviUtl2Obj
local Aul2WrappedObj = {}

---@param radius number Blur radius in pixels
---@param opts? { radius_x?: number, radius_y?: number, aspect?: number, fix_size?: boolean, force?: boolean }
---@return boolean used_native
function Aul2WrappedObj:blur(radius, opts) end

---@param opts? { threshold?: number, soft_knee?: number, intensity?: number, radius?: number, color?: integer, anamorphic?: number, blend_mode?: integer }
---@return boolean used_native
function Aul2WrappedObj:glow(opts) end

---@param opts? { width?: number, color?: integer, alpha?: number, shadow_off_x?: number, shadow_off_y?: number, shadow_blur?: number, shadow_color?: integer, shadow_alpha?: number }
---@return boolean used_native
function Aul2WrappedObj:outline(opts) end

---@param opts? { key_color?: integer, tolerance?: number, softness?: number, despill?: number, feather?: number, choke?: number, view_matte?: boolean }
---@return boolean used_native
function Aul2WrappedObj:chromakey(opts) end

---@param opts? { mode?: integer, strength?: number, scale?: number, octaves?: integer, speed?: number, seed?: integer, chroma?: number }
---@return boolean used_native
function Aul2WrappedObj:noise(opts) end

---@param opts? { scale?: number, filter?: integer, sharpen?: number, line_thin?: number, anti_ring?: number }
---@return boolean used_native
function Aul2WrappedObj:resize(opts) end

---@param alpha_threshold? number
---@return table|nil stats
function Aul2WrappedObj:stats(alpha_threshold) end

---@param capacity? integer
---@return Aul2QuadBatch
function Aul2WrappedObj:quads(capacity) end

---@return Aul2Camera|nil
function Aul2WrappedObj:camera() end

---@param slot? integer Light slot 1..8
---@return Aul2SceneLight|nil
function Aul2WrappedObj:light(slot) end

---@param wx number
---@param wy number
---@param wz number
---@param cam? Aul2Camera
---@return number|nil sx, number|nil sy, number|nil depth_m
function Aul2WrappedObj:project(wx, wy, wz, cam) end

---@param band? integer 1=overall, 2=bass, 3=mid, 4=high, 5=beat
---@param source? integer
---@param layer? integer
---@return number
function Aul2WrappedObj:audio_level(band, source, layer) end

---@param source? integer
---@param layer? integer
---@return number|nil bpm
function Aul2WrappedObj:bpm(source, layer) end

---@param slot string|integer
---@param src? string
---@return boolean
function Aul2WrappedObj:publish(slot, src) end

---@param slot string|integer
---@param dst? string
---@return boolean
function Aul2WrappedObj:read(slot, dst) end

---@param buf_a? string
---@param buf_b? string
---@return table pingpong
function Aul2WrappedObj:pingpong(buf_a, buf_b) end

---@return table|nil
function aul2_sdk.runtime() end

---@param o? table AviUtl2 `obj` table (defaults to global `obj`)
---@param opts? Aul2WrapOptions
---@return Aul2WrappedObj
function aul2_sdk.wrap(o, opts) end

---@param o? table Wrapped or raw AviUtl2 `obj` table
---@return table|nil
function aul2_sdk.unwrap(o) end

return aul2_sdk
