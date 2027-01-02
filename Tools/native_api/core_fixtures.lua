local N=64
local function picture(offset)
    local p=buffer(N*N*4)
    local a=ffi.cast("uint8_t*",p)
    for y=0,N-1 do for x=0,N-1 do
        local k=(y*N+x)*4
        local u=(x+offset)%N
        a[k],a[k+1],a[k+2]=u*4,y*4,(u*19+y*7)%256
        if variant then a[k],a[k+1]=255-a[k+1],a[k] end
        a[k+3]=(u>6 and u<57 and y>5 and y<58) and 255 or 0
        if edge and a[k+3]~=0 then a[k+3]=(u%5==0) and 1 or 255 end
    end end
    return p
end
local function out() return buffer(N*N*4) end
local function vector(n,gen)
    local a={}
    for i=1,n do a[i]=gen(i) end
    return a
end
local function core()
    local C,check_patches=alternate(call)
    local src,ref=picture(0),picture(3)
    local xy={0,0, 25,0, 25,25, 0,25}
    local uv={2,1, 27,2, 26,26, 1,26}
    local tri={0,0,0, 1,0,0, 0,1,0}
    local ids={0,1,2}
    local tetra={0,0,0, 1,0,0, 0,1,0, 0,0,1}
    local m={1,.02,.1, .02,1,.03, .1,.03,1}
    local unit={0,0,0,1,0,0,0,0}
    local moved={0,0,0,1,.5,.25,0,0}
    local xs,ys,zs={.25,.75,1.25},{.7,.4,.2},{.3,1.3,2.3}
    if variant then
        xy={1,3,30,4,27,28,3,21}
        uv={3,6,32,7,29,31,5,24}
        m={3,.7,.1,.7,1,.2,.1,.2,-.1}
        tri={0,0,0,2,0,0,0,2,0}
        tetra={0,0,0,2,0,0,0,2,0,0,0,2}
        xs,ys,zs={-4,.2,.3,1},{.3,-.2,.5,1},{-1,2,3,-4}
    elseif edge then
        xy={0,0,1,0,1,1,0,1}
        uv={0,0,1,0,1,1,0,1}
        m={1,0,0,0,1,0,0,0,1}
        tri={0,0,0,.5,0,0,0,.5,0}
        tetra={0,0,0,.5,0,0,0,.5,0,0,0,.5}
        xs,ys,zs={0},{0},{0}
    end
    C("info")
    C("stats")
    C("set_ram_budget",256)
    C("set_force_sse2",true)
    C("set_force_sse2",false)
    if profile~="base" then
        C("set_force_sse2",true)
        C("stats")
        if variant then C("set_force_sse2",false) end
    end
    C("purge_cache",0)
    C("handle_count")
    if not in_editor then
        assert(C("clipboard_get")=="")
        local phrase="Aul2Box\n私有剪贴板・검증"
        if variant then phrase=phrase..string.rep("•日本語",300) elseif edge then phrase="x" end
        assert(C("clipboard_set",phrase))
        assert(C("clipboard_get")==phrase)
        C("clipboard_set","")
    end
    C("save_png",src,N,N,"frame.png")
    local decoded=out()
    local ok,w,h=C("load_image_wic","frame.png",decoded,N,N)
    assert(ok and w==N and h==N and ffi.string(decoded,N*N*4)==ffi.string(src,N*N*4))
    assert(#C("dir_list",".","png")==1)
    assert(#C("dir_list",".",".png")==1)
    if variant then assert(#C("dir_list",".","PNG")==1) end
    if edge then assert(#C("dir_list",".","nothing_here")==0) end
    local vmd=C("vmd_load",edge and "endpoint.vmd" or variant and "camera 2.vmd" or "camera.vmd")
    C("vmd_get_camera",vmd,.5,30)
    assert(C("vmd_free",vmd))
    assert(not C("is_valid",vmd))
    local spline=C("spline_create",tetra,false)
    C("spline_eval_arclen",spline,.46)
    assert(C("is_valid",spline))
    if profile~="base" then C("handle_count") C("info") end
    local wrapped=C("wrap_handle",spline)
    assert(C("destroy",spline))
    assert(not C("is_valid",spline))
    wrapped=nil
    collectgarbage("collect")
    C("cubic_bezier",.56,.1,.35,.65,.9)
    C("vm_bezier_lut",.1,.35,.65,.9,64)
    C("vm_nurbs_arclen",{0,0,0,1,2,1,0,1,4,0,0,1},2,64)
    C("vm_particle_flight",180,2026,1280,720,220,360,0,0,1,1)
    C("vm_motion_batch",16,9,2,1,.55,.35,1,12,.25,.1,.25,1)
    C("vm_boids_step",{1,2},{3,4},{5,6},{8,-9},{1,0},{2,-3},2,1/60,130,1.6,1.2,.9,90,589,331,180)
    C("vm_particle_integrate",{1,96,2026,1,1,48,3,0,0,160,-1.5,2,260,1280,720,0},{0,240,0,0,0,.25,0},{.45,0,0,0})
    C("proximity_links",{0,0,0,1,0,0,2,0,0},1.25,2)
    C("dual_num_eval","sin",.39,2)
    C("quat_slerp",0,0,0,1,0,1,0,0,.3)
    C("quat_squad",{0,0,0,1,0,1,0,0,1,0,0,0,0,0,0,1},.3)
    C("dual_quat_sclerp",unit,moved,.4)
    C("pga_sclerp",unit,moved,.4)
    C("pga_batch_transform",moved,tri)
    C("svd2x2",1,.4,.2,.6)
    C("svd3x3",m)
    C("eigen_sym3x3",m)
    C("kabsch_align",tetra,{0,0,0,0,1,0,-1,0,0,0,0,1},true)
    C("prime_sieve",300)
    C("prng_philox",1,2,3,4,5,6)
    C("prng_pcg32",7)
    C("hilbert3d_encode",3,7,5)
    C("morton3d_encode",5,6,7)
    C("ign",29,48)
    C("r2_seq",19)
    C("blue_noise_2d",16,19)
    C("simplex2s_2d",.31,1.4,9)
    C("simplex2s_3d",.31,1.4,.9,9)
    C("simplex2s_4d",.31,1.4,.9,.2,9)
    C("simplex2s_2d_batch",xs,ys,9)
    C("simplex2s_3d_batch",xs,ys,zs,9)
    C("curl_noise_2d",.35,.1,11)
    C("curl_noise_3d",.35,.1,.4,11,1.25)
    C("curl_noise_3d_batch",xs,ys,zs,11,1.25,.9)
    C("gabor_noise",.3,.4,4,.35,1,61)
    C("phasor_noise",.3,.4,4,.35,1,61)
    C("perlin_worley",.3,.4,11)
    C("worley_smin",.4,.7,.12,33)
    C("turb_jordan",.3,.6,4,2,.6,.4,9)
    C("turb_swiss",.3,.6,4,2,.6,.4,9)
    assert(C("vortex_biot_savart",.1,.2,.3,{0,0,0,1,1,1,2,.05})~=0)
    C("srgb_to_linear",.2,.4,.7)
    C("linear_to_srgb",.2,.4,.7)
    C("rgb_to_oklab",.2,.4,.7)
    C("oklab_to_rgb",.75,.05,-.08)
    C("rgb_to_oklch",.2,.4,.7)
    C("oklch_to_rgb",.7,.15,1)
    C("rgb_to_jzazbz",.25,.7,.3,203)
    C("jzazbz_to_rgb",.11,.01,-.02,203)
    C("ciede2000",50,2.7,-79.7,50,0,-82.7)
    C("tonemap_aces",2,.2,.65)
    C("tonemap_agx",1.5,.8,.35,.2,true)
    C("tonemap_pbr_neutral",1.1,.9,.5)
    C("tonemap_rgba_batch",picture(0),N,N,.25,true)
    local dimension=edge and 2 or variant and 5 or 4
    local lut=C("lut3d_create_identity",dimension)
    local r,g,b=C("lut3d_eval",lut,.25,.3,.8)
    assert(math.abs(r-.25)+math.abs(g-.3)+math.abs(b-.8)<1e-5)
    if profile~="base" then
        local x,y,z=C("lut3d_eval",lut,1,0,1)
        assert(math.abs(x-1)+math.abs(y)+math.abs(z-1)<1e-5)
    end
    C("lut3d_export_strip",lut,buffer(4*dimension^3),dimension^2,dimension)
    C("lut3d_fill_strip",buffer(4*dimension^3),dimension^2,dimension,dimension,
        vector(3*dimension^3,function(i)return (i%dimension)/(dimension-1) end))
    local source="LUT_3D_SIZE 2\n0 0 0\n0 0 1\n0 1 0\n0 1 1\n1 0 0\n1 0 1\n1 1 0\n1 1 1\n"
    if variant then source=source:gsub("0 0 1","0.25 0 1") end
    if edge then source="# header\n"..source:gsub("\n","\r\n") end
    local cube=C("lut3d_load_cube",source,true)
    local file=assert(io.open("test.cube","wb"))
    file:write(source)
    file:close()
    local from_file=C("lut3d_load_cube","test.cube",false)
    assert(encode(pack(C("lut3d_eval",cube,.12,.57,.91)))==encode(pack(C("lut3d_eval",from_file,.12,.57,.91))))
    C("lut3d_apply_rgba",cube,picture(1),N,N,.8)
    local transfer=C("color_transfer_wasserstein",src,N,N,ref,N,N,5)
    C("lut3d_eval",transfer,.18,.75,.4)
    C("kmeans_oklab",picture(2),N,N,8,5,true)
    C("palette_quantize",picture(2),N,N,8,true,true,false,{})
    C("pixel_sort",picture(4),N,N,0,15,.1,.9)
    C("dither_ostromoukhov",picture(3),N,N,4)
    C("classic_filter",picture(3),N,N,10,5,65,3)
    C("ccl_label",src,N,N,128,8)
    C("morph_2d",picture(1),N,N,2,3,1,0)
    C("inpaint_2d",picture(1),ref,N,N,3)
    assert(C("extrude_3d",picture(0),N,N,7,128,1,100,.2,45).quad_count>0)
    C("detect_features_2d",src,N,N,24,.02,3)
    local edges=out()
    ffi.fill(edges,N*N*2,255)
    assert(C("canny_edges_2d",edges,N,N,.05,.15,out())>0)
    C("guided_filter_2d",src,ref,N,N,3,.01,out())
    C("skeleton_2d",picture(1),N,N,128)
    C("persistence_filter_2d",picture(1),N,N,.05)
    C("seam_carve_2d",src,N,N,59,61,out())
    C("ewa_warp_rgba",src,out(),N,N,N,N,{1,0,2,0,1,1,0,0,1})
    C("lanczos3_resize_rgba",src,out(),N,N,48,33)
    C("resize_into",src,N,N,out(),42,32,1)
    C("poisson_blend_2d",src,picture(5),ref,N,N,.05)
    C("geodesic_heat_2d",src,12,14,N,N,out(),true)
    local sdf=C("edt_exact",src,N,N,128)
    C("sdf_sample",sdf,32,31)
    local flow=C("flow_dis_compute",src,ref,N,N,4)
    C("flow_sample",flow,23,33)
    C("flow_stats",flow)
    C("flow_warp_rgba",flow,src,out(),N,N,.5)
    local corr=C("phase_corr_2d",src,ref,N,N)
    assert(math.abs(corr.dx+3)<.01 and math.abs(corr.dy)<.01 and corr.peak>.9)
    C("homography_dlt",xy,uv)
    C("ransac_homography_2d",xy,uv,2,50,false)
    C("mls_deform_points",{2,3,4,5},xy,uv)
    C("mls_warp_rgba",src,out(),N,N,xy,uv)
    C("puppet_deform",picture(0),N,N,xy,uv,8,1,1)
    local arap=C("arap_create",xy,{0,1,2,0,2,3},{0,1})
    C("arap_solve",arap,{1,2,20,1},3)
    C("font_outline","Arial",65,42,.4)
    C("font_msdf_generate","Arial",65,out(),N,N,5)
    C("glyph_extract","A","Arial",42,true,false,.3)
    C("svg_path_parse","M0 0 L 4 12 Q 10 5 24 12 Z",.1)
    C("stroke_expand_2d",xy,1.5,true,0,0,4)
    C("orient2d",0,0,1,2,4,7)
    C("incircle",0,0,3,0,0,3,1,1)
    C("winding_2d",10,10,xy,true)
    C("winding_3d",.1,.1,.1,tetra,{0,2,1,0,1,3,0,3,2,1,2,3})
    C("poly2d_convex_hull",uv)
    C("poly2d_offset",xy,2)
    C("poly2d_boolean",xy,uv,1)
    C("poly2d_clipped_voronoi",{3,4,11,12,19,17},xy,2)
    C("poly2d_simplify_rdp",xy,.2,true)
    C("poly2d_straight_skeleton_inset",xy,3)
    C("geom_earcut",xy)
    C("earcut_triangulate",xy,{})
    C("cdt_triangulate_2d",xy)
    C("geom_extrude_bevel",xy,2,.2)
    C("geom_fibonacci_sphere",20)
    C("geom_poisson_disk",N,N,4,13,40)
    C("geom_subdivide_loop",tri,ids,1)
    C("geom_marching_squares",{0,1,1,0},2,2,.5)
    C("morph_hilbert_match",tri,{1,0,0,0,1,0,0,0,0})
    C("shape_morph_match_2d",xy,uv,12)
    C("ot_sinkhorn",xy,uv,10,20)
    C("rmf_bishop_frames",tetra,0,1,0)
    C("layout_circle_pack",N,N,12,2,6,17)
    C("layout_graph_fr",xy,{0,1,1,2,2,3},N,N,8)
    C("layout_lloyd_voronoi",uv,N,N,3)
    C("wfc_2d",8,8,"pipes",13)
    C("path2d_astar",vector(64,function(i)return i==19 and 1 or 0 end),8,8,0,0,7,7,true)
    C("crowd2d_orca_step",{0,0,1,1,9,9,9,9,-1,-1,0,0},.033,1,16,3)
    C("fabrik_solve",tri,1,.1,.5,6,.001)
    C("ik2d_fabrik_limited",{0,0,1,0,2,0},1,1,{-2,-1},{2,1},10)
    C("ik2d_two_bone",0,0,8,8,10,8,1)
    local tree=C("bvh_build",tri,ids)
    local hit,t=C("bvh_raycast",tree,.2,.3,2,0,0,-1,10)
    assert(hit and math.abs(t-2)<1e-6)
    local scene=C("pbr_scene_create",N,N,.1,.1,.1,1)
    C("pbr_set_camera",scene,0,0,-5,0,0,0,45,.1,200)
    C("pbr_add_light",scene,0,2,3,-3,1,1,1)
    local sphere=C("pbr_add_primitive",scene,"sphere",1,1,12,10)
    C("pbr_add_mesh",scene,tri,ids)
    C("pbr_load_obj",scene,variant and "quad.obj" or "triangle.obj",false)
    C("pbr_load_obj",scene,"v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n",true)
    C("pbr_set_material",scene,sphere,.75,.26,.31,.5,.4)
    C("pbr_skin_dq",{1,2,3},{0,0,0,0},{1,0,0,0},unit)
    local sh=C("pbr_bake_sh_from_env",src,N,N)
    C("pbr_set_ibl_sh",scene,sh)
    C("pbr_render",scene,out(),N,N,1,0,.8,.3)
    local pcm=vector(2048,function(i) return .5*math.sin(i*.175)+.1*math.cos(i*.037) end)
    local rate=variant and 44100 or edge and 8000 or 48000
    if edge then pcm={0} elseif variant then pcm=vector(1500,function(i)return .32*math.cos(i*.015) end) end
    local mir=C("audio_mir_create",rate)
    C("audio_analyze",mir,pcm,rate,edge and 0 or 1/30)
    C("audio_fft",pcm,0)
    C("audio_cqt",mir,pcm,rate)
    local re=vector(64,function(i) return math.cos(i*.31) end)
    local im=vector(64,function(i) return math.sin(i*.2) end)
    if edge then
        re=vector(64,function(i) return i==1 and 1 or 0 end)
        im=vector(64,function() return 0 end)
    elseif variant then
        re,im=im,re
    end
    local fr,fi=C("fft2d_forward",re,im,8,8)
    local br,bi=C("fft2d_inverse",fr,fi,8,8)
    for i=1,64 do
        assert(math.abs(br[i]-re[i])+math.abs(bi[i]-im[i])<1e-5)
    end
    C("helmholtz_decompose_2d",re,im,8,8)
    C("savgol_filter",re,7,2,0)
    local kal=C("kalman_create",.01,.2)
    C("kalman_update",kal,.4,.016)
    C("kalman_update",kal,.9,.016)
    local oe=C("one_euro_create",1,.01,1)
    C("one_euro_step",oe,.1,.016)
    C("one_euro_step",oe,.8,.016)
    local dyn=C("dynamics2_create",3,.7,1,0)
    C("dynamics2_step",dyn,1,.016)
    local phys=C("phys2d_create",1)
    C("phys2d_add_body",phys,1,1,2,0,0,1,1,0,.1,.3,0)
    C("phys2d_add_body",phys,2,1,2,0,4,1,1,0,0,0,0)
    C("phys2d_add_plane",phys,"PY",10,.5,.2)
    C("phys2d_raycast",phys,-5,0,1,0,20)
    C("phys2d_add_joint",phys,1,2,0,0,0,0,0,5,.2)
    C("phys2d_step",phys,4,60,3)
    C("phys2d_get_bodies",phys)
    assert(C("phys2d_destroy",phys))
    assert(not C("is_valid",phys))
    local xp=C("xpbd_create",0,-9.8,0,-5,true)
    local rigid=C("xpbd_add_rigid",xp,0,1,0)
    C("xpbd_add_cloth",xp,4,4,2,2)
    C("xpbd_add_softbody",xp,xy,{0,1,2,0,2,3})
    C("xpbd_fracture_voronoi",xp,N,N,6,10,20,5,17)
    C("xpbd_step_frame",xp,3,60,3)
    C("xpbd_get_rigid",xp,rigid)
    C("xpbd_get_rigid_poly",xp,1)
    C("xpbd_get_cloth_verts",xp)
    C("xpbd_state_hash",xp)
    local fl=C("fluid_create",N,N)
    C("fluid_set_obstacle",fl,10,12,3)
    C("fluid_inject",fl,30,30,1,-1,1,.3,.2,4)
    C("fluid_step_frame",fl,3,30)
    C("fluid_export_rgba",fl,out(),N,N)
    assert(C("fluid_get_stats",fl).dye_mass>0)
    local part=C("particle_create",256,42)
    C("particle_emit",part,80,"sphere",0,0,0,10,1,10)
    C("particle_add_field",part,"curl")
    C("particle_set_sdf_collider",part,sdf)
    C("particle_step_frame",part,2,30,2)
    C("particle_clear_fields",part)
    if edge then C("particle_clear_fields",part) end
    C("particle_boids_step",part)
    C("particle_sph_step",part)
    C("particle_sort_depth",part,0,0,-100,0,0,1)
    C("particle_build_ribbons",part)
    assert(C("particle_get_stats",part).alive>0)
    C("particle_state_hash",part)
    C("particle_render_rgba",part,out(),N,N)
    local mp=C("mpm_create",32,500)
    C("mpm_add_rect",mp,.25,.25,.48,.48,0,1,.4,.2,0,0,.04,true)
    C("mpm_add_image",mp,src,N,N,1,8,0,.2)
    C("mpm_step",mp,2,2,0,-9.8)
    assert(C("mpm_info",mp).count>0)
    C("mpm_render",mp,out(),N,N,1.5)
    C("mpm_clear",mp)
    if edge then C("mpm_clear",mp) end
    assert(C("mpm_info",mp).count==0)
    if edge and not in_editor then
        local function rejected(name,message,...)
            expected_error=message
            call(name,...)
            expected_error=nil
        end
        rejected("spline_eval_arclen","invalid Spline handle",spline,1)
        rejected("lut3d_load_cube","LUT_3D_SIZE","LUT_3D_SIZE 1",true)
        rejected("lut3d_fill_strip","requires",out(),3,2,2,{})
        rejected("morph_hilbert_match","equal-size",tri,{0,0,0})
        rejected("xpbd_add_softbody","invalid softbody mesh",xp,{1,2},{0,1,2})
        rejected("svd3x3","requires 9 doubles",{1,0,0})
        rejected("bvh_build","index OOB",tri,{0,1,4})
        rejected("audio_analyze","invalid AudioMIR handle",0,pcm,48000,.01)
        rejected("flow_sample","invalid OpticalFlow handle",0,0,0)
    end
    if check_patches then check_patches() end
end

