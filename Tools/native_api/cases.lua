-- One host, module and call path per process. Retain all values, including nil holes.
local ffi = require("ffi")
local B = require("aul2box")
local edge=profile=="edge"
local variant=profile=="variant"
local report = assert(io.open("calls.tsv","wb"))
local function pack(...) return {n=select("#",...),...} end
-- Include GPU and CPU cases here
local hex = {}
for i=0,255 do hex[string.char(i)]=string.format("%02x",i) end
local function bytes(v) return (v:gsub(".",hex)) end
local function encode(v)
    if type(v)=="number" then
        assert(math.abs(v)<math.huge,"non-finite output")
        return string.format("%.17g",v)
    elseif type(v)=="string" then return '"'..bytes(v)..'"'
    elseif type(v)=="userdata" then error("unread native data")
    elseif type(v)~="table" then return tostring(v) end
    local keys,items={},{}
    for k in pairs(v) do keys[#keys+1]=k end
    table.sort(keys,function(a,b) return tostring(a)<tostring(b) end)
    for i,k in ipairs(keys) do items[i]=k.."="..encode(v[k]) end
    return "{"..table.concat(items,",").."}"
end
local sizes, observed = {}, {}
local function buffer(n)
    local p=allocate(n+32)
    sizes[p]=n
    ffi.fill(ffi.cast("uint8_t*",p)+n,32,167)
    return p
end
local contours="count contour_sizes flat_points"
local fields={
    analyze_wav_beats="ok bpm phase_sec duration_sec sample_rate beat_frames onset_frames beat_times onset_times kick_times snare_times hat_times kick_frames snare_frames hat_frames",
    ccl_label="num_labels labels areas bboxes centroids",
    extrude_3d="quad_count verts uvs normals vnormals order",
    detect_features_2d="count flat xy",
    skeleton_2d="mask num_branches pixel_count w h branch_sizes flat_branches",
    ransac_homography_2d="H inliers ok rmse inlier_mask",
    glyph_extract="num_contours contour_sizes flat_points width height x y boxw boxh vertices indices num_triangles",
    svg_path_parse="count flat_points contour_sizes",
    stroke_expand_2d=contours,poly2d_offset=contours,poly2d_boolean=contours,
    poly2d_clipped_voronoi=contours.." sites",poly2d_straight_skeleton_inset=contours,
    shape_morph_match_2d="a b shift sample_n cost",
    helmholtz_decompose_2d="div_free_x div_free_y curl_free_x curl_free_y",
    phys2d_raycast="hit t hx hy nx ny body_id",
}
local function snapshot(name,args,result)
    local data=result[1]
    if name=="wrap_handle" then
        assert(tonumber(tostring(data):match("<0x(%x+)>"),16)==args[1])
        return pack("wrapped input handle")
    elseif name=="split_text_strokes" then
        local t={}
        for _,field in ipairs({"count","w","h","min_x","min_y","max_x","max_y","flat"}) do
            t[field]=data[field]
        end
        if t.count and t.count>0 then t.first=data[1] end
        local out=pack(t)
        for i=2,result.n do out[i]=result[i]; out.n=i end
        return out
    elseif fields[name] then
        local t={}
        for field in fields[name]:gmatch("%S+") do t[field]=data[field] end
        if name=="svg_path_parse" then
            t.paths={}
            for i=1,t.count do
                local path=data[i]
                t.paths[i]={closed=path.closed,pts=path.pts}
            end
        end
        assert(next(t) and result.n==1,name.." missing fields")
        return pack(t)
    end
    return result
end
local expected_error
local render_frame
local objects={
    vmd_load=true,lut3d_create_identity=true,lut3d_load_cube=true,color_transfer_wasserstein=true,
    edt_exact=true,flow_dis_compute=true,bvh_build=true
}
local live={}

local function call(name,...)
    local before=receipt()
    local fn=assert(native[name],name)
    local args=pack(...)
    local route=assert(routes[name],name)
    local result
    function verify_args(...)
        assert(select("#",...)==args.n,name.." argument count")
        for i=1,args.n do
            assert(rawequal(args[i],(select(i,...))),name.." argument "..i)
        end
    end
    local function invoke()
        if unified then
            local dispatch=assert(B.api[route[1]])
            if route[1]=="module" then result=pack(dispatch(route[2],key,unpack(args,1,args.n)))
            else result=pack(dispatch(route[2],unpack(args,1,args.n))) end
        else
            result=pack(fn(unpack(args,1,args.n)))
        end
    end
    local binary={}
    if name=="capture_view" then
        capture=invoke
        binary[1]=bytes(render(0,0))
        capture=nil
        assert(result~=nil, name.." callback was not invoked during render(0,0)")
    else invoke() end
    verify_args=nil
    local values=expected_error and result or snapshot(name,args,result)
    local count,actual,err=receipt()
    assert(count==before+1 and actual==name,"missing or wrong native call: "..name)
    for i=1,args.n do
        local p=args[i]
        local n=sizes[p]
        if n then
            assert(ffi.string(ffi.cast("uint8_t*",p)+n,32)==string.rep(string.char(167),32),name.." overrun")
            binary[#binary+1]=bytes(ffi.string(p,n))
        end
    end
    local token,changed
    if name:match("^prepare_") then
        token=result[1]
        assert(token and token>0,name.." did not return token")
        local image
        image,changed=render(token,render_frame)
        binary[#binary+1]=bytes(image)
    end
    observed[name]=true
    if expected_error then
        assert(err:find(expected_error,1,true) and result.n==0,name.." unexpected rejection "..err)
        report:write(name,"\t",bytes(err),"\t",encode(result),"\t",table.concat(binary,":"),"\tnil\t",args.n,"\n")
        return
    end
    assert(err=="",name.." SDK error "..err)
    if name~="capture_view" and name~="get_depth_camera" and name~="get_scene_light" then
        assert(result.n>0,name.." missing result")
    end
    if name~="is_valid" and name~="set_force_sse2"
       and name~="open_grade_window" and name~="toggle_grade_window" and name~="is_grade_window_visible" then
        assert(result[1]~=false,name.." returned false")
    end
    report:write(name,"\t",bytes(err),"\t",encode(values),"\t",table.concat(binary,":"),"\t",tostring(changed),"\t",args.n,"\n")
    report:flush()
    if token then
        local status=call("dispatch_status",token)
        if key=="gfx" and (name=="prepare_quads" or name=="prepare_spectrum") then
            -- The standalone SDK worker loads just GfxCore and supplies no host draw callbacks.
            -- Only the portable project can consume live AudioKit data and draw host sprites.
            assert(status==2 and changed==false,name.." unexpected fallback: "..status)
        else
            assert(status==1,name.." dispatch failed")
        end
    end
    if key=="core" and (name:match("_create$") or objects[name]) then
        local id=result[1]
        assert(id>0 and id<2^53 and id==math.floor(id) and not live[id],name.." invalid handle")
        live[id]=true
        assert(call("is_valid",id),name.." unregistered handle")
    end
    return unpack(result,1,result.n)
end
local in_editor=false
-- Include shared core fixtures

local function plugin()
    local C=call
    C("get_capabilities")
    if profile~="base" and native.dispatch_status then
        assert(C("dispatch_status",edge and 0 or 2147483647)==0)
    end
    if key=="audio" then
        local beat=C("analyze_wav_beats","input.wav",variant and 23.976 or edge and 1 or 60)
        assert(beat.ok and beat.sample_rate==48000 and #beat.beat_frames>0)
        local sample=C("media_audio_at","input.wav",.5,0,edge and -1 or 1)
        assert(sample.ok==1 and sample.rms>0 and sample.duration_sec==3)
        assert(sample.kick>=0 and sample.hat>=0 and sample.snare>=0)
        local pitch=variant and 220 or 440
        local raw=vector(2048,function(i) return math.sin(i*2*math.pi*pitch/48000)*16384 end)
        local rms,peak,normalized,hz=C("frame_band_rms",raw,48000,1,2048,2)
        assert(rms>.3 and peak>.49 and #normalized==2048 and math.abs(hz-pitch)<2)
        if edge then assert(C("media_audio_at","missing.wav",0,0,1).ok==0) end
        local pcm=vector(24000,function(i) return math.sin(i*.075)*.6 end)
        assert(C("measure_lufs",pcm,48000)>-70)
        assert(C("measure_lufs",pcm,48000,pcm)>-70)
        if edge then
            assert(C("measure_lufs",{0},8000)==-70)
            assert(not C("analyze_wav_beats","missing.wav",240).ok)
        elseif variant then
            assert(C("measure_lufs",pcm,44100,vector(21000,function()return .1 end))>-70)
        end
        C("live_bus")
        local layer,frame,length=2,4,60
        if variant then layer,frame,length=9,32,75 elseif edge then layer,frame,length=0,0,1 end
        assert(C("soundregister","input.wav",layer,frame,length))
        assert(pump(layer,frame,length)==1,"audio registration")
        if profile~="base" then C("get_capabilities") C("live_bus") end
        return
    elseif key=="gfx" then
        local function animation(file)
            return C("particle_animation",particle_root..file)
        end
        local program=animation("粒子アニメ이션.txt")
        assert(program:find("obj.oy =",1,true) and not program:find("--",1,true))
        if profile~="base" then
            assert(animation("motion.anm2")=="@\n!\n@\n--track@shift:,0,50,20\n--check0:,1\nobj.ox=shift\n")
        end
        if edge then
            assert(animation("max.anm")=="obj.ox=8\n")
            for _,file in ipairs({"oversize.txt","unsupported.txt","input.wav","missing.txt","../missing.txt"}) do
                assert(animation(file)=="",file)
            end
            assert(C("particle_animation","relative.txt")=="")
        end
        local lut={}
        for i=0,7 do
            lut[#lut+1]=1-i%2
            lut[#lut+1]=math.floor(i/2)%2
            lut[#lut+1]=math.floor(i/4)
        end
        if profile~="base" then
            local identity={}
            local size=edge and 2 or 4
            for i=0,size^3-1 do
                for k=0,2 do identity[#identity+1]=(math.floor(i/(size^k))%size)/(size-1) end
            end
            assert(C("set_lut3d",edge and 0 or 1,size,identity))
            assert(C("fluid_frame",7,edge and 1 or 48,N,true,true)==-1)
        end
        assert(C("set_lut3d",0,2,lut))
        C("lens_preset",edge and "" or "missing_lens.json")
        C("fluid_frame",1,N,N,false,false)
    elseif key=="mesh3d" then
        if profile~="base" then
            assert(C("preload_mesh","quad.obj"))
            assert(C("get_mesh_info","quad.obj").triangles==2)
        end
        C("preload_mesh","triangle.obj")
        assert(C("get_mesh_info","triangle.obj").triangles==1)
        C("capture_view",{d=120,x=0,y=0,z=-600,tx=0,ty=0,tz=0,rz=0})
        C("capture_view",{d=120,x=400,y=200,z=-400,tx=0,ty=0,tz=0,rz=20})
        if profile~="base" then
            C("capture_view",{d=180,x=30,y=-500,z=edge and 30 or 50,tx=30,ty=0,tz=30,rz=edge and 180 or -32})
        end
        assert(C("publish_scene_light",1,{kind=0,lx=100,ly=-80,lz=-200,tx=0,ty=0,tz=0,r=1,g=.9,b=.8,intensity=1.5,range=1000,scene_id=0,timeline=0,layer=1}))
        C("get_scene_light",1,0,0,0,0)
        C("get_depth_camera",0,0,0,0)
        local lbuf=buffer(16*16*4)
        assert(C("render_light_3d",lbuf,16,16,{kind=0,lx=0,ly=0,lz=-200,intensity=1.2}))
        assert(C("publish_scene_light",0))
    elseif key=="colorio" then
        C("get_project_prefs")
        assert(C("get_grade_version",edge and 16 or 1)>=0)
        local slot=edge and 16 or 1
        assert(type(C("get_grade_slot",slot))=="table")
        assert(C("set_grade_wheels",slot,.05,0,0,0,0,0,.1,.1,.1,.05,.1,0,0))
        local gbuf=buffer(256*4)
        assert(C("get_grade_lut_rgba",slot,gbuf,256,1))
        assert(C("export_grade_cube",slot,"grade_test.cube",edge and 2 or 9))
        assert(C("reset_grade_slot",slot))
        C("is_grade_window_visible")
        C("open_grade_window",slot,false)
        C("toggle_grade_window",slot)
        assert(C("close_grade_window"))
        assert(C("list_exr_layers","layers.exr")=="beauty")
        if profile~="base" then
            C("list_exr_layers",variant and "other.exr" or "missing.exr")
            C("set_exr_aov_layer",edge and "" or "diffuse")
        end
        C("set_exr_aov_layer","beauty")
        C("get_project_prefs")
    elseif key=="textvec" then
        assert(C("get_file_info","path.svg").valid==1)
        C("split_text_strokes",edge and "" or "A","Arial",48,400,false,0)
        local tbuf=buffer(32*32*4)
        assert(C("render_stroke_units",tbuf,32,32,edge and "I" or "A","Arial",24,400,false,0))
        if variant then assert(C("get_file_info","curve.svg").valid==1) end
        if edge then assert(C("get_file_info","missing.svg").valid==0) end
    elseif key=="smartfx" then
        assert(C("inspect_model","test.onnx").valid==1)
        if variant then assert(C("inspect_model","tiny.onnx").in_width==8) end
        if edge then assert(C("inspect_model","missing.onnx").valid==0) end
    elseif key=="perfopt" then
        local begin=C("qpc_us")
        assert(C("record_metric","fixture",325,1,2,3))
        assert(C("record_alert",1,"fixture"))
        local metrics=C("get_metrics")
        assert(metrics.total_draws==2 and metrics.total_readbacks==3 and metrics.last_us==325)
        if profile~="base" then
            C("record_metric","追加",edge and 0 or 890,.2,0,1)
            C("record_alert",edge and 0 or 2,edge and "" or "second")
            assert(C("get_metrics").total_readbacks==4)
        end
        assert(C("qpc_us")>=begin)
    end
    local args={
        prepare_fluid_step={1,.016,.01,8,.99,12,.4,.6,20,40,.1,1,.3,.2,1,false,false},
        prepare_geometry={{albedo_hex=0xdd6622},{-1,-1,0,1,-1,0,0,1,0},{0,1,2},{1}},
        prepare_render={{model_path="triangle.obj",key_intensity=3}},
        prepare_mtsdf_text={{text="A",font="Arial",font_size=20}},
        prepare_svg_lottie={{file_path="path.svg"}},
        prepare_shape={{width=32,height=32}},
        prepare_particles={{count=256,sim_id=7}},
        prepare_mpm_2d={{count=256,sim_id=8}},
        prepare_fast_blur={3}, prepare_kawase_bloom={.5,.6,2},
        prepare_aces_grade={.5},prepare_jfa_sdf={1},
        prepare_history_push={"hist_base",0,8},
        prepare_history_fetch={"hist_base",0},
        prepare_param_cache_store={"pc_base","pc_in",{1,2,3,4}},
        prepare_param_cache_fetch={"pc_base","pc_in",{1,2,3,4}}
    }
    if profile~="base" then args=gpu_cases(key,edge) end
    if key=="gfx" then
        local gfx=gpu_cases(key,edge)
        args.prepare_builtin=gfx.prepare_builtin
        args.prepare_shader=gfx.prepare_shader
        args.prepare_spectrum,args.prepare_quads=gfx.prepare_spectrum,gfx.prepare_quads
        args.prepare_chain={}
    end
    local methods={}
    for name in pairs(native) do
        if name:match("^prepare_") then methods[#methods+1]=name end
    end
    local function method_rank(n)
        if n=="prepare_history_push" or n=="prepare_param_cache_store" then return 0 end
        if n=="prepare_history_fetch" or n=="prepare_param_cache_fetch" then return 2 end
        return 1
    end
    table.sort(methods,function(a,b)
        local ra,rb=method_rank(a),method_rank(b)
        if ra~=rb then return ra<rb end
        return a<b
    end)
    for _,name in ipairs(methods) do
        assert(profile=="base" or args[name],name.." missing extended request")
        for frame=0,(name=="prepare_stabilizer" and 5 or 1) do
            render_frame=frame
            if name=="prepare_chain" then
                -- Combine two pending commands before either is dispatched.
                local function stage(method,...)
                    local route=routes[method]
                    local expected=pack(...)
                    verify_args=function(...)
                        assert(select("#",...)==expected.n)
                        for i=1,expected.n do assert(select(i,...)==expected[i]) end
                    end
                    local token
                    if unified then token=B.api[route[1]](route[2],...)
                    else token=native[method](...) end
                    verify_args=nil
                    assert(token and token>0)
                    return token
                end
                C(name,{stage("prepare_kuwahara",3,1,.5,.9),stage("prepare_kawase_bloom",.3,.8,2)})
            else
                C(name,unpack(args[name] or {}))
            end
        end
    end
    if key=="colorio" then assert(C("get_last_scope_stats").cie_nonzero>0)
    elseif key=="gfx" then
        assert(C("history_has",profile=="base" and "hist_base" or (edge and "hist_edge" or "hist_fixture"),0,64,64))
        assert(C("fluid_frame",1,N,N,false,false)==1)
        C("clear_vram_cache")
    elseif key=="perfopt" then
        assert(C("get_last_stats").alpha_pixels>0)
        C("get_last_histogram")
        C("purge_caches")
    end
    if native.clear_cache then C("clear_cache") end
    if profile~="base" then
        if edge then
            if native.clear_cache then C("clear_cache") end
            if key=="gfx" then C("clear_vram_cache") end
            if key=="perfopt" then C("purge_caches") end
        end
        C("get_capabilities")
    end
end

if key=="core" then core() else plugin() end
for name in pairs(native) do assert(observed[name],"no fixture for "..name) end
report:close()
