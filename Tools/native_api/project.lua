@NativeCheck
--require:2012300
--check@is_new:Unified,0
local B=require("aul2box")
-- Insert requests
local root=__ROOT__
local routes=__ROUTES__
local jobs=__JOBS__
local modules=__MODULES__
local dispatchers=__DISPATCHERS__
local frame=obj.frame
local job=jobs[1+math.floor(frame/12)]
local key,name=job[1],job[2]
local edge=frame%12>=6
local unified=is_new==1 or is_new==true
local covered={}
local function native_call(k,n,...)
    covered[k.."."..n]=true
    if unified then
        local route=routes[k][n]
        if route[1]=="module" then return B.api.module(route[2],k,...) end
        return B.api[route[1]](route[2],...)
    end
    local ok,m=pcall(obj.module,modules[k])
    if (not ok or not m) and k=="audio" then m=obj.module("AudioKit_Bridge") end
    return m[n](...)
end
local function private_test()
    local ffi=require("ffi")
    ffi.cdef[[unsigned long GetEnvironmentVariableA(const char*,char*,unsigned long);]]
    local marker=ffi.new("char[2]")
    if ffi.load("kernel32").GetEnvironmentVariableA("AUL2_PRIVATE_CLIPBOARD",marker,2)==1 and marker[0]==49 then
        local user32=ffi.load("user32")
        ffi.cdef[[
            void *GetProcessWindowStation(void);
            int GetUserObjectInformationW(void*,int,void*,unsigned long,unsigned long*);
        ]]
        local flags=ffi.new("unsigned int[3]")
        assert(user32.GetUserObjectInformationW(user32.GetProcessWindowStation(),1,flags,12,nil)~=0 and
               flags[2]%2==0,"interactive clipboard")
        return true
    end
    return false
end
local function register_audio()
    if frame~=0 or not private_test() then return end
    local request=io.open(root.."/register.request","rb")
    if not request then return end
    local pending=request:read("*a")=="pending"
    request:close()
    if not pending then return end
    local ack=assert(io.open(root.."/register.request","wb"))
    ack:write("queued")
    ack:close()
    local wav=root.."\\input.wav"
    assert(native_call("audio","soundregister",wav,9,240,75))
    assert(native_call("audio","soundregister",wav,8,359,1))
end
-- Insert matrix
local function run()
    obj.load("image",root.."\\input.bmp")
    register_audio()
    if frame==576 or frame==582 then run_matrix() end
    local call=native_call
    local a=call("core","cubic_bezier",frame%12/11,.17,.81,.79,.05)
    obj.ox=(a-.5)*90
    if key=="core" then
        local pixels,w,h=obj.getpixeldata("object","rgba")
        assert(w==640 and h==360)
        if name=="dither_ostromoukhov" then call(key,name,pixels,w,h,edge and 2 or 7)
        elseif name=="tonemap_rgba_batch" then call(key,name,pixels,w,h,edge and -5 or .6,true)
        elseif name=="pixel_sort" then call(key,name,pixels,w,h,edge and 0 or 1,45,.12,.63)
        elseif name=="kmeans_oklab" then call(key,name,pixels,w,h,edge and 2 or 6,5,true)
        elseif name=="canny_edges_2d" then call(key,name,pixels,w,h,edge and 0 or .03,.11)
        elseif name=="morph_2d" then call(key,name,pixels,w,h,edge and 0 or 1,3,1,0)
        elseif name=="classic_filter" then call(key,name,pixels,w,h,10,edge and 1 or 7,65,3)
        else error(name) end
        obj.putpixeldata("object",pixels,w,h,"rgba")
    else
        local args=gpu_cases(key,edge)[name]
        if type(args[1])=="table" then
            local req=args[1]
            if req.model_path then req.model_path=root.."/"..req.model_path end
            if req.file_path then req.file_path=root.."/"..req.file_path end
            if key=="textvec" or key=="mesh3d" then req.width=640 req.height=360 end
        end
        if key=="gfx" and (name=="prepare_lut3d" or name=="prepare_agx_spectral") then
            assert(call(key,"set_lut3d",0,2,{1,0,0,0,0,0,1,1,0,0,1,0,1,0,1,0,0,1,1,1,1,0,1,1}))
        end
        local token=call(key,name,unpack(args))
        assert(token and token>0,"prepare")
        obj.effect(dispatchers[key].."::Dispatch","token",token)
        assert(call(key,"dispatch_status",token)==1,"dispatch")
    end
end
local ok,msg=pcall(run)
local out=assert(io.open(root.."/trace.tsv","ab"))
out:write(frame,"\t",unified and 1 or 0,"\t",key,"\t",name,"\t",ok and "ok" or tostring(msg),"\n")
out:close()
local coverage=assert(io.open(root.."/calls.log","ab"))
for id in pairs(covered) do coverage:write(frame,"\t",id,"\n") end
coverage:close()
-- The driver rejects failed trace rows after closing the SDK output.
