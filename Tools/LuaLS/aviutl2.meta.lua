---@meta aviutl2
-- Complete AviUtl ExEdit2 (AviUtl2) Script2 Lua API Type Definitions
-- Verified against official AviUtl2 lua.txt specification through 2026/12/6.
-- Supports LuaJIT 2.1 (default) and Lua 5.1 (`--script:lua`).

-- ============================================================================
-- Shared Alias Types & Data Structures
-- ============================================================================

---AviUtl2 image buffer identifier.
---`"cache:xxxx"` uses any frame-scoped cache slot name `xxxx`.
---@alias AviUtl2BufferTarget
---| "object"
---| "tempbuffer"
---| "framebuffer"
---| string

---AviUtl2 shader resource buffer identifier (includes `"random"` 256x256 R32_FLOAT texture).
---@alias AviUtl2ShaderResource
---| "object"
---| "tempbuffer"
---| "framebuffer"
---| "random"
---| string

---AviUtl2 copybuffer source identifier (includes `"image:xxxx"` relative to Script folder).
---@alias AviUtl2CopySource
---| "object"
---| "tempbuffer"
---| "framebuffer"
---| string

---Direct3D BlendState mode for `obj.pixelshader`.
---@alias AviUtl2ShaderBlend
---| "copy" # Replace target pixels directly (default)
---| "mask" # Multiply target alpha only (RGB unused)
---| "draw" # Alpha-blend output onto target
---| "add"  # Additive blend onto target

---Direct3D SamplerState mode for `obj.pixelshader`, `obj.computeshader`, and `obj.setoption("sampler", ...)`.
---@alias AviUtl2Sampler
---| "clip"   # Out-of-bounds [0..1] samples transparent black (default for obj.draw)
---| "clamp"  # Clamp to edge color (default for obj.drawpoly)
---| "loop"   # Wrap / repeat tiling
---| "mirror" # Mirrored repeat tiling
---| "dot"    # Point/nearest sampling without interpolation (transparent outside)

---AviUtl2 layer/object compositing blend mode for `obj.setoption("blend", ...)`.
---@alias AviUtl2BlendMode
---| "none"       # Normal compositing
---| "add"        # Additive
---| "sub"        # Subtractive
---| "mul"        # Multiply
---| "screen"     # Screen
---| "overlay"    # Overlay
---| "light"      # Lighten
---| "dark"       # Darken
---| "brightness" # Luminance
---| "chroma"     # Chrominance
---| "shadow"     # Shadow
---| "light_dark" # Light/Dark
---| "diff"       # Difference
---| "alpha_add"  # Tempbuffer only: weighted RGB avg + additive alpha
---| "alpha_max"  # Tempbuffer only: weighted RGB avg + max alpha
---| "alpha_sub"  # Tempbuffer only: preserve RGB + subtract alpha
---| "alpha_add2" # Tempbuffer only: over RGB + additive alpha
---| "rgba_add"   # Tempbuffer only: fast hardware D3D BlendState RGBA addition
---| integer      # Legacy numeric blend index (compat)

---Pixel format for `obj.getpixeldata` / `obj.putpixeldata`.
---@alias AviUtl2PixelDataFormat
---| "rgba" # 32-bit RGBA8 (default)
---| "bgra" # 32-bit BGRA8

---Pixel type for `obj.getpixel` / `obj.putpixel` / `obj.pixeloption("type", ...)`.
---@alias AviUtl2PixelType
---| "col" # Packed 24-bit RGB hex (0x000000..0xffffff) + alpha (0.0..1.0)
---| "rgb" # Separate 8-bit r, g, b, a (0..255)
---| "yc"  # Legacy YCbCr + alpha

---Audio capture type for `obj.getaudio`.
---@alias AviUtl2AudioType
---| "pcm"        # Mono 16-bit-scaled PCM waveform
---| "spectrum"   # Per-band frequency magnitude
---| "fourier"    # 1024-bin DFT (1/2048 .. 1/2 sample rate)
---| "pcm.l"      # Left-channel PCM
---| "pcm.r"      # Right-channel PCM
---| "spectrum.l" # Left-channel spectrum
---| "spectrum.r" # Right-channel spectrum
---| "fourier.l"  # Left-channel DFT
---| "fourier.r"  # Right-channel DFT

---Text alignment index for `obj.load("text", ...)` and `obj.load("text.layout", ...)`.
---0..8 = horizontal (LT, CT, RT, LM, CM, RM, LB, CB, RB);
---9..17 = vertical (TR, MR, BR, TC, MC, BC, TL, ML, BL).
---@alias AviUtl2TextAlign integer

---Camera parameters table returned/accepted by `obj.getoption("camera_param")` / `obj.setoption("camera_param", cam)`.
---@class AviUtl2CameraParam
---@field x number Camera position X
---@field y number Camera position Y
---@field z number Camera position Z
---@field tx number Camera target X
---@field ty number Camera target Y
---@field tz number Camera target Z
---@field rz number Camera roll angle (degrees)
---@field ux number Camera up unit vector X
---@field uy number Camera up unit vector Y
---@field uz number Camera up unit vector Z
---@field d number Distance from camera to projection plane (focal length)

---Camera focus parameters table returned/accepted by `obj.getoption("camera_focus")` / `obj.setoption("camera_focus", focus)`.
---@class AviUtl2CameraFocus
---@field x number Focus point world X
---@field y number Focus point world Y
---@field z number Focus point world Z
---@field bokeh number Depth-of-field bokeh strength

---BPM grid entry returned in the array from `obj.getinfo("bpm_list")`.
---@class AviUtl2BpmInfo
---@field tempo number Beats per minute
---@field beat integer Beats per bar (time signature numerator)
---@field start number Start time in seconds
---@field offset number Beat phase offset in seconds

---Color list item generated by `--colorlist@var:...` directive (AviUtl2 2026/11/21+).
---@class AviUtl2ColorListItem
---@field col integer|nil Packed color (`0x000000..0xffffff`, or `0x00000000..0xffffffff` with `alpha`, or `nil` with `undefined`)
---@field pos number Normalized gradient stop position `[0.0, 1.0]`

---Anchor option token for `obj.setanchor`.
---@alias AviUtl2AnchorOption
---| "line"       # Connect anchors with open polyline
---| "loop"       # Connect anchors with closed polygon
---| "star"       # Connect each anchor to object center
---| "arm"        # Connect anchor to object center with arm
---| "mesh"       # Connect anchors as grid (followed by cols, rows)
---| "color"      # Set guide line RGB color (followed by 0x000000..0xffffff)
---| "rgba"       # Set guide line RGBA color (followed by 0x00000000..0xffffffff)
---| "inout"      # Display IN/OUT pair anchors (splits count in half)
---| "xyz"        # 3D XYZ coordinates (3 numbers per anchor)
---| "offset"     # 2D display offset (followed by dx, dy)
---| "offset.xyz" # 3D display offset (followed by dx, dy, dz)
---| "screen"     # Control in screen coordinates rather than object coordinates
---| "small"      # Render smaller anchor handles
---| "snap"       # Snap anchor while dragging onto "target" anchors (2026/12/6+)
---| "target"     # Mark anchor coordinates as snap targets (2026/12/6+)
---| number
---| number[]

---Quad table row accepted by `obj.drawpoly(quads[, alpha])`.
---May contain 20 floats (xyz*4 + uv*4), 32 floats (+ normals*4),
---28 floats (xyz*4 + premul rgba*4), or 40 floats (+ normals*4).
---@alias AviUtl2DrawPolyQuad number[]

---Vertex table row accepted by `obj.drawpoly(vertices, vertex_num[, alpha])`.
---Formats: `{x,y,z,u,v}`, `{x,y,z,u,v,vx,vy,vz}`, `{x,y,z,r,g,b,a}`, or `{x,y,z,r,g,b,a,vx,vy,vz}`.
---@alias AviUtl2DrawPolyVertex number[]

-- ============================================================================
-- AviUtl2 `obj` Global Object
-- ============================================================================

---@class AviUtl2Obj
---@field ox number Relative X offset from base position (writable)
---@field oy number Relative Y offset from base position (writable)
---@field oz number Relative Z offset from base position (writable)
---@field rx number X-axis rotation in degrees, 360 = full turn (writable)
---@field ry number Y-axis rotation in degrees, 360 = full turn (writable)
---@field rz number Z-axis rotation in degrees, 360 = full turn (writable)
---@field cx number Relative anchor/center X offset (writable)
---@field cy number Relative anchor/center Y offset (writable)
---@field cz number Relative anchor/center Z offset (writable)
---@field sx number X scale factor, 1.0 = 100% (writable, added 2025/11/16)
---@field sy number Y scale factor, 1.0 = 100% (writable, added 2025/11/16)
---@field sz number Z scale factor, 1.0 = 100% (writable, added 2025/11/16)
---@field zoom number Uniform scale factor, 1.0 = 100% (writable, compat)
---@field aspect number Aspect ratio in [-1.0, 1.0]; + shrinks width, - shrinks height (writable, compat)
---@field alpha number Opacity in [0.0, 1.0]; 0 = transparent, 1 = opaque (writable)
---@field x number Base X position (read-only)
---@field y number Base Y position (read-only)
---@field z number Base Z position (read-only)
---@field w integer Current object image width in pixels (read-only)
---@field h integer Current object image height in pixels (read-only)
---@field screen_w integer Scene/screen width in pixels (read-only)
---@field screen_h integer Scene/screen height in pixels (read-only)
---@field framerate number Scene frame rate in FPS (read-only)
---@field frame integer Current frame number relative to object start (read-only)
---@field time number Current time in seconds relative to object start (read-only)
---@field totalframe integer Total frame count of the object (read-only)
---@field totaltime number Total duration of the object in seconds (read-only)
---@field layer integer Timeline layer number of the target drawing object (read-only)
---@field index integer 0-based multi-object / per-character index (read-only; updated by `obj.multiobject`)
---@field num integer Total multi-object count; 1 = single object, 0 = indeterminate (read-only)
---@field id integer Per-session unique ID of the target drawing object (read-only)
---@field effect_id integer Per-session unique ID of the current effect/output item (read-only)
---@field frame_s integer Scene-global object start frame, 0-based (read-only, added 2026/8/2)
---@field frame_e integer Scene-global object end frame, 0-based (read-only, added 2026/8/2)
---@field effect_layer integer Layer number where this effect itself resides (read-only, added 2026/8/2)
---@field originframe integer Scene-global origin frame of current render pass, 0-based (read-only, added 2026/8/16)
---@field scene_id integer Current scene index (read-only, added 2026/9/27)
---@field track0 number Legacy `--track0` value (compat)
---@field track1 number Legacy `--track1` value (compat)
---@field track2 number Legacy `--track2` value (compat)
---@field track3 number Legacy `--track3` value (compat)
---@field check0 boolean Legacy `--check0` value (compat)
obj = {}

---Inserts text inside a Text object script control tag (`<? ... ?>`).
---@param text string|number
function obj.mes(text) end

---Executes a named filter effect on the current media object, or executes all
---subsequent effects in the stack when called with no arguments.
---@overload fun()
---@param name string Filter or script effect name (e.g. `"色調補正"`, `"GfxCore::Dispatch"`)
---@param ... string|number|boolean Alternating `param_name, param_value` pairs
function obj.effect(name, ...) end

---Draws the current object image to the active draw target (`framebuffer` or `tempbuffer`).
---Calling `obj.draw` suppresses automatic post-script effects unless `obj.effect()` was called beforehand.
---@param ox? number Relative X offset (default 0)
---@param oy? number Relative Y offset (default 0)
---@param oz? number Relative Z offset (default 0)
---@param zoom? number Scale multiplier, 1.0 = 100% (default 1.0)
---@param alpha? number Opacity multiplier, 0.0..1.0 (default 1.0)
---@param rx? number X-axis rotation in degrees (default 0)
---@param ry? number Y-axis rotation in degrees (default 0)
---@param rz? number Z-axis rotation in degrees (default 0)
function obj.draw(ox, oy, oz, zoom, alpha, rx, ry, rz) end

---Draws an arbitrary convex quad or a batched table of quads / triangles.
---Vertices 0..3 wound clockwise face front.
---@overload fun(quads: AviUtl2DrawPolyQuad[], alpha?: number)
---@overload fun(vertices: AviUtl2DrawPolyVertex[], vertex_num?: 3|4, alpha?: number)
---@param x0 number Vertex 0 X
---@param y0 number Vertex 0 Y
---@param z0 number Vertex 0 Z
---@param x1 number Vertex 1 X
---@param y1 number Vertex 1 Y
---@param z1 number Vertex 1 Z
---@param x2 number Vertex 2 X
---@param y2 number Vertex 2 Y
---@param z2 number Vertex 2 Z
---@param x3 number Vertex 3 X
---@param y3 number Vertex 3 Y
---@param z3 number Vertex 3 Z
---@param u0? number Vertex 0 pixel U
---@param v0? number Vertex 0 pixel V
---@param u1? number Vertex 1 pixel U
---@param v1? number Vertex 1 pixel V
---@param u2? number Vertex 2 pixel U
---@param v2? number Vertex 2 pixel V
---@param u3? number Vertex 3 pixel U
---@param v3? number Vertex 3 pixel V
---@param alpha? number Opacity 0.0..1.0
function obj.drawpoly(x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3, u0, v0, u1, v1, u2, v2, u3, v3, alpha) end

---Loads an image, video frame, text, shape, buffer, or layer into the current object.
---Previous object image is discarded (except for `"movie.info"` and `"text.layout"`).
---@overload fun(type: "movie", file: string, time?: number): number total_time
---@overload fun(type: "movie.frame", file: string, frame?: integer): integer total_frames
---@overload fun(type: "movie.info", file: string): integer frames, integer rate, integer scale
---@overload fun(type: "image", file: string): boolean ok
---@overload fun(type: "text", text: string, speed?: number, time?: number, align?: AviUtl2TextAlign): boolean ok
---@overload fun(type: "text.layout"|"textlayout", text: string, speed?: number, time?: number): integer w, integer h
---@overload fun(type: "text.layout"|"textlayout", text: string, speed: number, time: number, align: AviUtl2TextAlign): integer w, integer h, number cx, number cy
---@overload fun(type: "figure", name: string, color?: integer, size?: number, line?: number, round?: boolean, aspect?: number): boolean ok
---@overload fun(type: "framebuffer", alpha?: boolean): boolean ok
---@overload fun(type: "framebuffer", x: number, y: number, w: number, h: number, alpha?: boolean): boolean ok
---@overload fun(type: "tempbuffer", x?: number, y?: number, w?: number, h?: number): boolean ok
---@overload fun(type: "layer", no: integer, effect?: boolean): boolean ok
---@overload fun(type: "before"): boolean ok
---@param source string Auto-detected file path or type
---@param ... any
---@return boolean|number
function obj.load(source, ...) end

---Configures font settings for subsequent `obj.load("text", ...)` calls in this frame.
---@param name string Font family name
---@param size number Font size in pixels
---@param type? 0|1|2|3|4|5|6 Decoration: 0=plain, 1=shadow, 2=soft shadow, 3=outline, 4=thin outline, 5=thick outline, 6=bevel outline
---@param col1? integer Text RGB color (`0x000000..0xffffff`)
---@param col2? integer Shadow/outline RGB color (`0x000000..0xffffff`)
---@param bold? boolean Bold weight (default false)
---@param italic? boolean Italic style (default false)
---@param charspacing? number Extra character tracking
---@param linespacing? number Extra line spacing
function obj.setfont(name, size, type, col1, col2, bold, italic, charspacing, linespacing) end

---Returns the current font settings configured for `obj.load("text", ...)` (added 2026/7/4).
---@return string name
---@return number size
---@return integer type
---@return integer col1
---@return integer col2
---@return boolean bold
---@return boolean italic
---@return number charspacing
---@return number linespacing
function obj.getfont() end

---Generates a deterministic integer random number in `[st_num, ed_num]` stable across identical frames.
---@param st_num integer Minimum value (inclusive)
---@param ed_num integer Maximum value (inclusive)
---@param seed? integer Positive = per-object seed, negative = shared across all objects
---@param frame? integer Override frame index (default current frame)
---@return integer
function obj.rand(st_num, ed_num, seed, frame) end

---Generates a deterministic uniform float in `[0.0, 1.0)` stable across identical frames (added 2025/10/26).
---@param seed? integer Positive = per-object seed, negative = shared across all objects
---@param frame? integer Override frame index (default current frame)
---@return number
function obj.rand1(seed, frame) end

---Sets a per-frame rendering or camera option on the current object.
---@overload fun(name: "culling", value: 0|1)
---@overload fun(name: "billboard", value: 0|1|2|3)
---@overload fun(name: "blend", value?: AviUtl2BlendMode, option?: "force")
---@overload fun(name: "drawtarget", value: "tempbuffer", w?: integer, h?: integer)
---@overload fun(name: "drawtarget", value: "framebuffer")
---@overload fun(name: "draw_state", value: boolean)
---@overload fun(name: "focus_mode", value: "fixed_size"|"no_resize")
---@overload fun(name: "camera_param", value: AviUtl2CameraParam)
---@overload fun(name: "camera_focus", value: AviUtl2CameraFocus)
---@overload fun(name: "sampler", value?: AviUtl2Sampler)
---@param name string Option name
---@param value any Option value
---@param ... any Additional option parameters
function obj.setoption(name, value, ...) end

---Queries a rendering, script, timeline, group, clipping, or camera option.
---@overload fun(name: "track_mode", value: string|integer): 0|string
---@overload fun(name: "section_num"): integer
---@overload fun(name: "script_name", offset?: integer, skip?: boolean): string
---@overload fun(name: "gui"): boolean
---@overload fun(name: "group_info", index?: integer): integer
---@overload fun(name: "camera_mode"): 0|1|2
---@overload fun(name: "camera_param"): AviUtl2CameraParam
---@overload fun(name: "camera_focus"): AviUtl2CameraFocus
---@overload fun(name: "multi_object"): boolean
---@overload fun(name: "blend"): AviUtl2BlendMode
---@overload fun(name: "culling"): 0|1
---@overload fun(name: "billboard"): 0|1|2|3
---@overload fun(name: "drawtarget"): "tempbuffer"|"framebuffer"
---@overload fun(name: "draw_state"): boolean
---@overload fun(name: "enable_group"): boolean
---@overload fun(name: "enable_camera"): boolean
---@overload fun(name: "clipping_object"): boolean
---@overload fun(name: "clipping_upper_object"): boolean
---@param name string Option name
---@param ... any
---@return any
function obj.getoption(name, ...) end

---Reads an animated parameter value at an optional time and section, or queries an effect item
---on the current object or another timeline layer.
---@overload fun(target: 0|1|2|3, time?: number, section?: integer): number
---@overload fun(target: "pos"|"angle"|"center"|"scale", time?: number, section?: integer): number, number, number
---@overload fun(target: "x"|"y"|"z"|"rx"|"ry"|"rz"|"cx"|"cy"|"cz"|"sx"|"sy"|"sz"|"zoom"|"aspect"|"alpha"|"time"|"frame_s"|"frame_e"|"scenechange", time?: number, section?: integer): number
---@overload fun(target: string, time?: number, section?: integer): any
---@overload fun(effect: string, item: string, time?: number, section?: integer): any
---@overload fun(layer: integer, effect: string, item: string, time?: number, section?: integer): any
---@param target integer|string
---@param ... any
---@return any
function obj.getvalue(target, ...) end

---Displays interactive anchor handles in the preview viewport and synchronizes dragged coordinates.
---@param name string|number[] Variable name from `--value`/`--dialog`, `"track"`, comma-separated `--track@` names, or raw table for guide lines only
---@param num integer Number of anchor points (pass `0` when `name == "track"` or comma-separated tracks)
---@param ... AviUtl2AnchorOption Anchor display/snapping options (`"line"`, `"loop"`, `"xyz"`, `"screen"`, `"mesh"`, `"color"`, `"rgba"`, `"offset"`, `"offset.xyz"`, `"snap"`, `"target"`, etc.)
---@return integer count Number of anchor points
function obj.setanchor(name, num, ...) end

---Reads a pixel from the cached object/framebuffer image, or returns `(w, h)` when called with no arguments.
---@overload fun(): integer w, integer h
---@overload fun(x: integer, y: integer, type: "col"): integer col, number alpha
---@overload fun(x: integer, y: integer, type: "rgb"|"yc"): integer c1, integer c2, integer c3, integer a
---@param x? integer Pixel X
---@param y? integer Pixel Y
---@param type? AviUtl2PixelType Pixel format (defaults to `obj.pixeloption("type")`)
---@return number, number, number?, number?
function obj.getpixel(x, y, type) end

---Writes a pixel to the target buffer (note: slow per-pixel CS dispatch; prefer `obj.pixelshader` for bulk ops).
---@overload fun(): integer w, integer h
---@overload fun(x: integer, y: integer, col: integer, alpha: number)
---@overload fun(x: integer, y: integer, c1: integer, c2: integer, c3: integer, a: integer)
---@param x? integer Pixel X
---@param y? integer Pixel Y
---@param ... number
function obj.putpixel(x, y, ...) end

---Copies a single pixel from `(src_x, src_y)` to `(dst_x, dst_y)`.
---@param dst_x integer
---@param dst_y integer
---@param src_x integer
---@param src_y integer
function obj.copypixel(dst_x, dst_y, src_x, src_y) end

---Configures target, source, pixel format, and blend mode for `getpixel`/`putpixel`/`copypixel`.
---@overload fun(name: "type", value: AviUtl2PixelType)
---@overload fun(name: "get"|"put", value: "object"|"framebuffer")
---@overload fun(name: "blend", value?: 0|1|2|3)
---@param name string
---@param value? any
function obj.pixeloption(name, value) end

---Reads an image buffer from VRAM into a CPU 32-bit RGBA/BGRA pointer (userdata) for `.mod2` / DLL processing.
---@param target AviUtl2BufferTarget Buffer to read (`"object"`, `"tempbuffer"`, `"framebuffer"`, `"cache:xxxx"`)
---@param format? AviUtl2PixelDataFormat `"rgba"` (default) or `"bgra"`
---@return userdata data Pointer to tightly packed `w * h * 4` pixel buffer
---@return integer w Width in pixels
---@return integer h Height in pixels
function obj.getpixeldata(target, format) end

---Uploads a CPU 32-bit RGBA/BGRA pixel pointer back into a VRAM image buffer.
---@param target AviUtl2BufferTarget Buffer to write (`"object"`, `"tempbuffer"`, `"framebuffer"`, `"cache:xxxx"`)
---@param data userdata Pixel buffer pointer returned by `obj.getpixeldata` or a `.mod2` module
---@param w integer Width in pixels
---@param h integer Height in pixels
---@param format? AviUtl2PixelDataFormat `"rgba"` (default) or `"bgra"`
function obj.putpixeldata(target, data, w, h, format) end

---Captures PCM waveform, frequency spectrum, or 1024-bin DFT samples at the object's current time.
---@overload fun(buf: nil, file: "audiobuffer"|string, type: AviUtl2AudioType, size?: integer): integer count, integer sample_rate, number[] samples
---@param buf number[]|nil Destination table (or `nil` to receive a newly created table as 3rd return value)
---@param file "audiobuffer"|string `"audiobuffer"` for timeline mix, or audio file path
---@param type AviUtl2AudioType Data mode (`"pcm"`, `"spectrum"`, `"fourier"`, plus `.l`/`.r` suffixes)
---@param size? integer Requested sample count (ignored for `"fourier"`)
---@return integer count Number of samples written
---@return integer sample_rate Audio sampling rate in Hz
---@return number[]? samples Returned when `buf` is `nil`
function obj.getaudio(buf, file, type, size) end

---Copies one image buffer to another, resizing `dst` to match `src` (framebuffer requires matching size).
---@param dst AviUtl2BufferTarget Destination buffer
---@param src AviUtl2CopySource Source buffer (or `"image:relpath"`)
---@return boolean ok
function obj.copybuffer(dst, src) end

---Clears an image buffer to transparent black or a solid RGB color, optionally resizing it first.
---@overload fun(target: AviUtl2BufferTarget, color?: integer)
---@overload fun(target: AviUtl2BufferTarget, w: integer, h: integer, color?: integer)
---@param target AviUtl2BufferTarget
---@param w_or_color? integer
---@param h? integer
---@param color? integer
function obj.clearbuffer(target, w_or_color, h, color) end

---Executes a registered HLSL 5.0 pixel shader (`--[[pixelshader@name: ... ]]`).
---Cross-script shaders can be invoked via `"entry@ScriptName"` (added 2026/3/14).
---@param name string Registered shader entry name or `"entry@ScriptName"`
---@param target AviUtl2BufferTarget Render target buffer
---@param resource? AviUtl2ShaderResource|AviUtl2ShaderResource[]|nil Shader resource buffer(s) bound to `t0..`
---@param constants? number[]|nil Constant buffer float array bound to `b0`
---@param blend? AviUtl2ShaderBlend Output blend mode (`"copy"`, `"mask"`, `"draw"`, `"add"`)
---@param sampler? AviUtl2Sampler Sampler state bound to `s0`
function obj.pixelshader(name, target, resource, constants, blend, sampler) end

---Executes a registered HLSL 5.0 compute shader (`--[[computeshader@name: ... ]]`).
---Cross-script shaders can be invoked via `"entry@ScriptName"` (added 2026/3/14).
---@param name string Registered shader entry name or `"entry@ScriptName"`
---@param target AviUtl2BufferTarget|AviUtl2BufferTarget[] UAV buffer(s) bound to `u0..`
---@param resource? AviUtl2ShaderResource|AviUtl2ShaderResource[]|nil SRV buffer(s) bound to `t0..`
---@param constants? number[]|nil Constant buffer float array bound to `b0`
---@param countX? integer Thread group dispatch count X (default 1)
---@param countY? integer Thread group dispatch count Y (default 1)
---@param countZ? integer Thread group dispatch count Z (default 1)
---@param sampler? AviUtl2Sampler Sampler state bound to `s0`
function obj.computeshader(name, target, resource, constants, countX, countY, countZ, sampler) end

---Queries trackbar keyframe/timing state inside a `.tra2` trackbar movement script.
---@overload fun(target: integer, rel_track?: integer): number
---@overload fun(target: "index"|"framerate"): number
---@overload fun(target: "num"|"frame_s"|"frame_e"): integer
---@overload fun(target: "time", section?: integer): number
---@overload fun(target: "accelerate"|"decelerate"): boolean
---@overload fun(target: "param"): number, ...
---@overload fun(target: "link"): integer index, integer num
---@overload fun(target: "timecontrol", kind: "index"|"time"|"value", time?: number): number
---@overload fun(target: "multi_object", kind: "index"|"num"): integer
---@overload fun(target: "default", move_mode?: string): number
---@param target integer|string
---@param option? any
---@param option2? any
---@return any
function obj.getpoint(target, option, option2) end

---Queries AviUtl2 host environment, rendering, timeline, BPM, and timing telemetry.
---@overload fun(name: "script_path"): string
---@overload fun(name: "filter"|"reference_frame"|"saving"): boolean
---@overload fun(name: "origin_scene_id"|"rendering_id"|"frame_max"|"layer_max"|"version"): integer
---@overload fun(name: "image_max"): integer max_w, integer max_h
---@overload fun(name: "bpm"): number tempo, integer beat, number offset
---@overload fun(name: "bpm_list"): AviUtl2BpmInfo[]
---@overload fun(name: "clock"|"script_time"): number
---@param name string
---@return any
function obj.getinfo(name) end

---Returns the persistent userdata buffer declared by `--data@name:size` (up to 16 KB).
---@param name string Registered data block name
---@return userdata ptr Raw pointer to persistent byte buffer
---@return integer size Size in bytes (added 2026/8/2)
function obj.data(name) end

---Renders `num` individual sub-objects, invoking `func` for each `obj.index = 0 .. num-1`.
---Returning a number from `func` offsets that sub-object's reference time in seconds.
---@param num integer Number of sub-objects to render
---@param func fun(): number? Per-element draw callback
function obj.multiobject(num, func) end

---Loads a native 64-bit AviUtl2 Script Module (`.mod2` or `.aux2`-registered module) by name.
---@overload fun(name: "aul2box_core"): Aul2BoxCore?
---@overload fun(name: "GfxCore_GPU"): GfxCoreGPUModule?
---@overload fun(name: "PerfOpt"): PerfOptModule?
---@overload fun(name: "AudioKit_Bridge"|"AudioKit"): AudioKitModule?
---@overload fun(name: "Mesh3D"): Mesh3DModule?
---@overload fun(name: "SmartFX"): SmartFXModule?
---@overload fun(name: "ParticleFX"): ParticleFXModule?
---@overload fun(name: "CompKit"): CompKitModule?
---@overload fun(name: "ColorIO"): ColorIOModule?
---@overload fun(name: "TextVec"): TextVecModule?
---@param name string Module basename without `.mod2`
---@return table? module Function table, or `nil` if unavailable
function obj.module(name) end

---Evaluates smooth cubic Catmull-Rom / spline interpolation between `p1` and `p2` given 4 points.
---@overload fun(time: number, x0: number, x1: number, x2: number, x3: number): number
---@overload fun(time: number, x0: number, y0: number, x1: number, y1: number, x2: number, y2: number, x3: number, y3: number): number, number
---@param time number Normalized parameter in [0.0, 1.0]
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
---@return number x
---@return number y
---@return number z
function obj.interpolation(time, x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3) end

-- ============================================================================
-- AviUtl2 Built-in Globals
-- ============================================================================

---Binary-safe cross-script shared key-value table (values stored as strings; added 2026/6/7).
---@type table<string, string>
global = {}

---Shorthand alias for `obj.mes` inside Text object scripts.
---@param text string|number
function mes(text) end

---Shorthand alias for `obj.rand`.
---@param st_num integer
---@param ed_num integer
---@param seed? integer
---@param frame? integer
---@return integer
function rand(st_num, ed_num, seed, frame) end

---Shorthand alias for `obj.rand1`.
---@param seed? integer
---@param frame? integer
---@return number
function rand1(seed, frame) end

---Converts between packed 24-bit RGB (`0x000000..0xffffff`) and `(r, g, b)` channels (`0..255`),
---or interpolates between two RGB colors over the object duration when 6 arguments are given.
---@overload fun(col: integer): integer r, integer g, integer b
---@overload fun(r1: number, g1: number, b1: number, r2: number, g2: number, b2: number): integer col
---@param r number Red 0..255
---@param g number Green 0..255
---@param b number Blue 0..255
---@return integer col
function RGB(r, g, b) end

---Converts between packed 24-bit RGB (`0x000000..0xffffff`) and HSV (`h: 0..360, s: 0..100, v: 0..100`),
---or interpolates between two HSV colors over the object duration when 6 arguments are given.
---@overload fun(col: integer): number h, number s, number v
---@overload fun(h1: number, s1: number, v1: number, h2: number, s2: number, v2: number): integer col
---@param h number Hue 0..360
---@param s number Saturation 0..100
---@param v number Value 0..100
---@return integer col
function HSV(h, s, v) end

---Bitwise OR on integers.
---@param a integer
---@param b integer
---@return integer
function OR(a, b) end

---Bitwise AND on integers.
---@param a integer
---@param b integer
---@return integer
function AND(a, b) end

---Bitwise XOR on integers.
---@param a integer
---@param b integer
---@return integer
function XOR(a, b) end

---Arithmetic bit shift (positive = left shift, negative = right shift).
---@param a integer
---@param shift integer
---@return integer
function SHIFT(a, shift) end

---Scales and rotates 4 2D quad vertices around the origin `(0, 0)`.
---@param x0 number
---@param y0 number
---@param x1 number
---@param y1 number
---@param x2 number
---@param y2 number
---@param x3 number
---@param y3 number
---@param zoom number Scale multiplier (1.0 = 100%)
---@param r number Rotation angle in degrees (360 = full turn)
---@return number x0, number y0, number x1, number y1, number x2, number y2, number x3, number y3
function rotation(x0, y0, x1, y1, x2, y2, x3, y3, zoom, r) end

---Writes log output to the AviUtl2 log panel (first argument may be `"@info"`, `"@warn"`, `"@error"`, `"@verbose"`).
---@param ... any
function debug_print(...) end
