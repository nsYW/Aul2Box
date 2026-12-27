@Mesh3DView
--hidemenu
local root=__ROOT__
local f=assert(io.open(root.."/mode.txt","rb"))
local use_api=f:read("*a")=="1"
f:close()
if obj.getoption("camera_mode")~=0 then
    local camera=obj.getoption("camera_param")
    if use_api then
        require("aul2box").api.mesh("view",camera)
    else
        obj.module("Mesh3D").capture_view(camera)
    end
    local out=assert(io.open(root.."/views.tsv","ab"))
    out:write(obj.frame,"\t",use_api and 1 or 0,"\t",camera.d,"\n")
    out:close()
end
