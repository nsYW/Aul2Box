-- Run after the GPU sections to keep resource purges out of active temporal sequences.
local function run_matrix()
    local in_editor=true
    local variant=not edge
    local profile=edge and "edge" or "variant"
    local ffi=require("ffi")
    local function pack(...) return {n=select("#",...),...} end
    local function encode(t) return table.concat(t,",") end
    local seen={}
    local function buffer(size)
        local ptr,w,h=obj.getpixeldata("object","rgba")
        assert(w*h*4>=size and not seen[ptr],"pixel buffer not unique")
        seen[ptr]=true
        ffi.fill(ptr,size,0)
        return ptr
    end
    local function path(file) return root.."\\"..file end
    local function call(name,...)
        local a=pack(...)
        if name=="save_png" then a[4]=path(a[4])
        elseif name=="dir_list" then a[1]=root
        elseif name=="load_image_wic" or name=="vmd_load" then a[1]=path(a[1])
        elseif name=="lut3d_load_cube" and not a[2] then a[1]=path(a[1])
        elseif name=="pbr_load_obj" and not a[3] then a[2]=path(a[2]) end
        return native_call("core",name,unpack(a,1,a.n))
    end
    -- Insert core cases
    core()
    for _,k in ipairs({"gfx","mesh3d","compkit","smartfx","textvec","perfopt","colorio","audio","particlefx"}) do
        assert(native_call(k,"get_capabilities"))
        if routes[k].clear_cache then native_call(k,"clear_cache") end
    end
    native_call("gfx","fluid_frame",1,640,360,false,false)
    local transform=native_call("gfx","particle_animation",path("粒子アニメ이션.txt"))
    assert(transform:find("obj.oy =",1,true))
    if edge then assert(native_call("gfx","particle_animation",path("oversize.txt"))=="") end
    native_call("gfx","clear_vram_cache")
    local function dispatch(name,...)
        local id=native_call("gfx",name,...)
        assert(id and id>0)
        obj.effect(dispatchers.gfx.."::Dispatch","token",id)
        assert(native_call("gfx","dispatch_status",id)==1)
    end
    local gfx=gpu_cases("gfx",edge)
    dispatch("prepare_builtin",unpack(gfx.prepare_builtin))
    dispatch("prepare_shader","jfa_seed","object",{"object"},{640,360,.5,0},5,0,0,0)
    dispatch("prepare_spectrum",unpack(gfx.prepare_spectrum))
    gfx.prepare_quads[3],gfx.prepare_quads[4]=640,360
    dispatch("prepare_quads",unpack(gfx.prepare_quads))
    dispatch("prepare_chain",{native_call("gfx","prepare_kuwahara",3,1,.5,.9),
                              native_call("gfx","prepare_kawase_bloom",.3,.8,2)})
    assert(native_call("mesh3d","preload_mesh",path("triangle.obj")))
    assert(native_call("mesh3d","get_mesh_info",path("triangle.obj")).triangles==1)
    assert(native_call("smartfx","inspect_model",path("tiny.onnx")).in_width==8)
    assert(native_call("textvec","get_file_info",path("path.svg")).valid==1)
    native_call("colorio","get_project_prefs")
    native_call("colorio","get_last_scope_stats")
    native_call("colorio","list_exr_layers",path("layers.exr"))
    native_call("colorio","set_exr_aov_layer",edge and "" or "beauty")
    local clock=native_call("perfopt","qpc_us")
    native_call("perfopt","get_last_stats")
    native_call("perfopt","get_last_histogram")
    native_call("perfopt","record_metric","matrix",250,1,2,3)
    native_call("perfopt","record_alert",0,"matrix")
    native_call("perfopt","get_metrics")
    native_call("perfopt","purge_caches")
    assert(native_call("perfopt","qpc_us")>=clock)
    -- Never access a user's interactive clipboard, including when the project is reopened.
    if private_test() then
        local msg=edge and "Q" or "Aul2Box・剪贴板"
        assert(native_call("core","clipboard_get")=="")
        assert(native_call("core","clipboard_set",msg))
        assert(native_call("core","clipboard_get")==msg)
        assert(native_call("core","clipboard_set",""))
    end
    assert(native_call("audio","soundregister","",0,0,0)==false)
    native_call("audio","live_bus")
    local beat=native_call("audio","analyze_wav_beats",path("input.wav"),edge and 1 or 24)
    assert(beat.ok)
    local signal=native_call("audio","media_audio_at",path("input.wav"),.5,0,1)
    assert(signal.ok==1 and signal.rms>0)
    local tone=vector(2048,function(i) return math.sin(i*math.pi*880/48000)*16384 end)
    local _,_,_,hz=native_call("audio","frame_band_rms",tone,48000,1,2048,2)
    assert(math.abs(hz-440)<2)
    local lufs=native_call("audio","measure_lufs",vector(24000,function(i)return .5*math.sin(.02*i) end),48000)
    assert(lufs>-70)
    obj.oy=lufs
    for ptr in pairs(seen) do assert(ptr) end
end
