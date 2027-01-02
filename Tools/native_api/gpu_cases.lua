-- Both the SDK process and the portable ExEdit2 project use these exact requests.
local function gpu_cases(key, edge)
    local function pair(normal, limit)
        if edge then return limit end
        return normal
    end
    local function options(normal, limit)
        return {B.native_params(pair(normal,limit))}
    end
    return {
        prepare_builtin=pair({2,0x00aa66,1},{3,200,0}),
        prepare_shader={"jfa_seed","object",{"object"},{64,64,edge and 0 or .5,0},5,0,0,0},
        prepare_spectrum=pair({.7,1,.4},{.1,0,0}),
        prepare_history_push=pair({"hist_fixture",0,8},{"hist_edge",0,4}),
        prepare_history_fetch=pair({"hist_fixture",0},{"hist_edge",0}),
        prepare_param_cache_store=pair({"pc_s","pc_in",{1,2,3,4}},{"pc_es","pc_ein",{0}}),
        prepare_param_cache_fetch=pair({"pc_s","pc_in",{1,2,3,4}},{"pc_es","pc_ein",{0}}),
        prepare_quads={1,{count=edge and 1 or 24,scale=.22,time=.5,life=2,fade=1,sw=64,sh=64,
                          shape=2,radius=18,seed=19},64,64,0,0,0},
        prepare_jfa_sdf=pair({.3,24,2,1.3,3,.3,.7,.9},{0,1,0,0,0,0,0,0}),
        prepare_kawase_bloom=pair({.24,.7,1.5,7,4,.45,.8,.55,1},{0,0,0,1,1,0,1,1,1}),
        prepare_kuwahara=pair({5,1.3,.65,.8},{1,0,0,0}),
        prepare_agx_spectral=pair({0,.45,1,2,.05},{0,0,-12,3,-.25}),
        prepare_lut3d=pair({0,.65,-.5,1,.03},{0,1,0,0,0}),
        prepare_radiance_cascades=pair({3,3,1.2,2,.17,.1,.2,.4,.3},{1,1,0,0,0,0,0,0,0}),
        prepare_fluid_step=pair({1,.02,.04,16,.95,16,.8,.2,-14,39,.15,.3,.5,1,.8,false,true},
                                {1,.0005,0,0,1,4,0,1,0,0,.005,0,0,0,0,false,false}),
        prepare_aces_grade=pair({1,3,.75,.25,.1,1.2,.1,.2,.15,1.2},{0,0,-10,0,0,1,0,0,0,0}),
        prepare_scopes=pair({true,true,3,2,1},{false,false,1,1,0}),
        prepare_fast_blur=pair({7,.75,2,true},{0,1,0,false}),
        prepare_fast_glow=pair({.2,.65,1.45,8,1,.8,.4,.7,1.5},{0,0,0,1,0,0,0,0,0}),
        prepare_fast_outline=pair({3,.7,.5,1,.8,-3,2,4},{0,1,1,1,0,0,0,0}),
        prepare_anime4k=key=="smartfx" and options({strength=.8,line_thin=.4,passes=2},{strength=0,passes=1})
                        or pair({1.5,1,.72,.3,.65,1},{1,0,0,0,0,0}),
        prepare_cas=pair({.85,1,1.5},{0,0,1}),
        prepare_noise_grain=pair({2,.33,3,4,2,.4,372},{0,0,1,1,0,0,0}),
        prepare_oklab_key=pair({.4,.5,.25,.18,.14,.4,2,1,true},{0,0,0,0,0,0,0,0,false}),
        prepare_stats=pair({.33},{0}),
        prepare_bezier_roto=options({feather_inner=2,expansion=3,invert=true},{feather_inner=0,feather_outer=0,expansion=0}),
        prepare_ibk_key=options({screen_type=1,screen_balance=.33},{screen_type=0,screen_balance=0}),
        prepare_laplacian_blend=options({levels=3,mask_mode=2,bg_hex=0xd43a90},{levels=1,mask_mode=0,bg_hex=0}),
        prepare_optical_flares=options({light_x=.28,light_y=.75,intensity=1.6,scale=.75},{light_x=0,light_y=1,intensity=0}),
        prepare_planar_track=options({output_mode=1,border_mode=2,quad_radius=.28},{reset_track=true,output_mode=0,quad_radius=0}),
        prepare_retime_mosh=options({mode=1,blend_t=.3,advect_scale=.6},{mode=0,blend_t=0,advect_scale=0}),
        prepare_rsmb=options({samples=9,shutter_angle=270,max_blur_px=24},{samples=1,shutter_angle=0}),
        prepare_smartvector_uv=options({output_mode=1,blend=.3},{output_mode=0,blend=0}),
        prepare_stabilizer=options({strength=.66,stab_scale=true,auto_zoom=false},{strength=0,reset_track=true,auto_zoom=false}),
        prepare_svgf=options({temporal_strength=.75,spatial_strength=.4},{temporal_strength=0,spatial_strength=0}),
        prepare_z_defocus=options({focal_depth=.25,aperture=6,blades=5},{focal_depth=1,aperture=0,blades=3}),
        prepare_clouds=options({coverage=.67,density=.63,sun_azimuth=72},{coverage=0,density=0,sun_elevation=90}),
        prepare_fire_smoke=options({mode=1,fog_density=.3,light_x=.17},{mode=0,fog_density=0,godray_intensity=0}),
        prepare_mpm_2d=options({sim_id=13,count=512,material=1,gravity_y=3},{sim_id=2,count=1,material=0,gravity_y=0}),
        prepare_particles=options({sim_id=11,count=768,emitter_shape=2,shape_mode=1},{sim_id=1,count=1,emitter_shape=0}),
        prepare_depth_relight=options({output_mode=1,normal_strength=2,depth_scale=.6},{output_mode=0,depth_scale=0}),
        prepare_denoise=options({strength=.7,search_radius=3,sigma_luma=.12},{strength=0,search_radius=1}),
        prepare_frame_interp=options({timestep=.25},{timestep=1,reset_history=true}),
        prepare_inpaint=options({mask_mode=1,box_x=.2,box_y=.4,box_w=.5},{mask_mode=0,box_x=0,box_y=1,refine_iters=0}),
        prepare_matting=options({output_mode=1,sensitivity=.6,threshold=.2},{output_mode=0,threshold=1,softness=0}),
        prepare_shape=options({shape_type=3,points=6,size_w=42,size_h=38},{shape_type=0,size_w=1,size_h=1,corner_radius=0}),
        prepare_mtsdf_text=options({text="Ab12",font="Arial",font_size=19,align=1},{text=".",font="Arial",font_size=1}),
        prepare_svg_lottie=options({svg_text='<svg width="48" height="48"><path d="M4 1L46 12L1 45Z"/></svg>',time=.53},
                                   {file_path="path.svg",time=0,trim_start=0}),
        prepare_geometry=pair({{albedo_hex=0x60acfe,exposure_ev=.35},{-1,-1,0,1,-1,0,1,1,0,-1,1,0},{0,1,2,0,2,3},{1,2}},
                              {{albedo_hex=0x010101},{0,0,0,1,0,0,0,1,0},{0,1,2},{}}),
        prepare_render=options({model_path="triangle.obj",key_intensity=5,exposure_ev=.5},{key_intensity=0,exposure_ev=-10,tonemap=0})
    }
end
