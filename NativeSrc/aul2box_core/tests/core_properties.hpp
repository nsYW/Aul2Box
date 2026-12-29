#pragma once

// Exercise the registered ABI, including marshaling and resource lifetime.
template<class Call>
static void core_properties(Call& call) {
    const auto a = Val::make_arr_dbl;
    const auto d = Val::make_dbl;
    const auto i = Val::make_int;
    const auto b = Val::make_bool;
    auto run = [&](const char* key, std::vector<Val> args = {}) {
        auto r = call(key, std::move(args));
        CHECK(!r.empty(), key << " returned no result");
        for (auto& v : r) {
            CHECK(std::isfinite(v.d), key << " nonfinite scalar");
            for (double x : v.ad) CHECK(std::isfinite(x), key << " nonfinite array");
            for (const auto& kv : v.td) CHECK(std::isfinite(kv.second), key << " nonfinite table");
        }
        return r;
    };

    double rgb_err = 0, svd_err = 0, scale_err = 0, transport_err = 0, gram_err = 0;
    std::mt19937 rng(0xA212);
    auto uniform = [&](){ return double(rng()) / double(rng.max()); };
    for (int trial = 0; trial < 192; ++trial) {
        double k = std::pow(10.0, (trial % 13 - 6) * 30.0);
        std::vector<double> m(9);
        for (double& x : m) x = (2*uniform()-1)*k;
        if (trial % 5 == 0) for (int j = 0; j < 3; ++j) m[6+j] = m[j];
        auto q = run("svd3x3", {a(m)});
        CHECK(q.size()==3 && q[0].ad.size()==9 && q[1].ad.size()==3 && q[2].ad.size()==9, "SVD shapes");
        for (int y=0; y<3; ++y) for (int x=0; x<3; ++x) {
            double z = 0;
            for (int j=0; j<3; ++j) z += q[0].ad[3*y+j]*q[1].ad[j]*q[2].ad[3*x+j];
            svd_err = std::max(svd_err, std::abs((z-m[y*3+x])/k));
        }
        const auto u = a({0,0,0, k,0,0, 0,k,0, 0,0,k});
        auto fit = run("kabsch_align", {u,a({0,0,0, 0,2*k,0, -2*k,0,0, 0,0,2*k}),b(true)});
        scale_err = std::max(scale_err, std::abs(fit[2].d-2));
        auto plan = run("ot_sinkhorn", {a({0,0,k,0}),a({0,0,k,0}),d(.05),i(25)})[0].ad;
        transport_err = std::max(transport_err, std::abs(plan[0]-.5/(1+std::exp(-20.0))));
        double c[3]={uniform(),uniform(),uniform()};
        if (trial < 3) for (int j=0;j<3;++j) c[j] = (trial==j);
        auto nits=d(trial%2 ? 203 : 4000);
        auto jz=run("rgb_to_jzazbz",{d(c[0]),d(c[1]),d(c[2]),nits});
        auto rgb=run("jzazbz_to_rgb",{jz[0],jz[1],jz[2],nits});
        for (int j=0;j<3;++j) rgb_err=std::max(rgb_err,std::abs(c[j]-rgb[j].d));
    }
    auto shifted=run("ot_sinkhorn",{a({1e200,0,1e200,1e-180}),a({1e200,0,1e200,1e-180})})[0].ad;
    CHECK(std::abs(shifted[0]-.5/(1+std::exp(-20.0)))<1e-14,"OT ignores constant axes");
    for(double eps:{0.0001,0.00999,0.01,0.05,100.}) {
        // This rectangular example is symmetric, including the middle column.
        auto t=run("ot_sinkhorn",{a({-1,0,1,0}),a({-1,0,0,0,1,0}),d(eps),i(200)})[0].ad;
        CHECK(t.size()==6 && std::abs(t[0]-1./(3*(1+std::exp(-1/eps))))<1e-11,"rectangular transport");
        for(int j=0;j<3;++j) CHECK(std::abs(t[j]+t[3+j]-1./3)<1e-11,"column mass");
        CHECK(std::abs(t[0]+t[1]+t[2]-.5)<1e-11,"row mass");
    }
    CHECK(std::abs(run("ciede2000",{d(50),d(2.6772),d(-79.7751),d(50),d(0),d(-82.7485)})[0].d-2.0425)<5e-5, "CIEDE2000 reference pair");
    for (int win : {7, 15, 51}) for(int degree=0;degree<=6;++degree) {
        std::vector<double> poly(win);
        for (int x=0; x<win; ++x) poly[x]=std::pow(double(x-win/2)/(win/2),degree);
        double exact=1;
        for (int order=0;order<=6;++order) {
            auto y=run("savgol_filter",{a(poly),i(win),i(6),i(order)})[0].ad;
            gram_err=std::max(gram_err,std::abs(y[win/2]-(degree==order?exact:0.0)));
            exact*=double(order+1)/(win/2);
        }
    }
    std::cout << "Max errors: svd=" << svd_err << " kabsch=" << scale_err << " sinkhorn=" << transport_err
              << " jz=" << rgb_err << " polynomial=" << gram_err << "\n";
    CHECK(svd_err<5e-13 && scale_err<5e-13 && transport_err<5e-13 && rgb_err<5e-11 && gram_err<2e-12, "scale invariance & polynomial reproduction");

    auto data = Val::make_data;
    auto str = Val::make_str;
    auto ints = Val::make_arr_int;
    auto release = [&](Val h){run("destroy",{h});};
    auto yes = [&](const char* key, std::vector<Val> args) {
        CHECK(run(key,std::move(args))[0].b, key << " returned false");
    };
    run("set_ram_budget",{i(512)});
    constexpr int w=64;
    const Val dim=i(w);
    std::vector<PIXEL_RGBA> src(w*w), dst(w*w);
    auto in=data(src.data()), out=data(dst.data());
    for (int y=0;y<w;++y) for(int x=0;x<w;++x)
        src[y*w+x]={BYTE(4*x),BYTE(4*y),BYTE((x^y)*4),BYTE(x<32?0:255)};
    auto sdf=run("edt_exact",{in,dim,dim})[0];
    CHECK(run("sdf_sample",{sdf,i(31),i(23)})[0].d>0 && run("sdf_sample",{sdf,i(32),i(23)})[0].d<0, "EDT signed half plane");

    const Val tri=a({0,0,0, 1,0,0, 0,1,0}), ids=ints({0,1,2});
    const Val quad=a({0,0, 10,0, 10,10, 0,10});
    CHECK(run("geom_earcut",{quad})[0].ai.size()==6,"two triangles");
    run("geom_extrude_bevel",{quad});
    run("geom_subdivide_loop",{tri,ids,i(1)});
    run("geom_marching_squares",{a({0,1,1,0}),i(2),i(2)});
    auto disk=run("geom_poisson_disk",{dim,dim,d(8),i(7),i(40)})[0].ad;
    CHECK(disk.size()>4 && disk.size()%2==0,"disk count");
    for (size_t j=0;j<disk.size();j+=2) for(size_t k=0;k<j;k+=2)
        CHECK(std::hypot(disk[j]-disk[k],disk[j+1]-disk[k+1])>=7.9999,"Poisson minimum distance");
    auto sphere=run("geom_fibonacci_sphere",{i(33)})[0].ad;
    CHECK(sphere.size()==99,"sphere count");
    for(size_t j=0;j<sphere.size();j+=3)
        CHECK(std::abs(std::hypot(sphere[j],sphere[j+1],sphere[j+2])-1)<2e-6,"unit sphere");
    auto tree=run("bvh_build",{tri,ids})[0];
    auto hit=run("bvh_raycast",{tree,d(.2),d(.3),i(2),i(0),i(0),i(-1)});
    CHECK(hit[0].b && std::abs(hit[1].d-2)<1e-5,"BVH hit distance");
    release(tree);
    auto scene=run("pbr_scene_create",{dim,dim})[0];
    run("pbr_set_camera",{scene,i(0),i(0),i(-5),i(0),i(0),i(0)});
    run("pbr_add_light",{scene,i(0),i(2),i(3),i(-3),i(1),i(1),i(1)});
    auto sh=run("pbr_bake_sh_from_env",{in,dim,dim})[0];
    CHECK(sh.ad.size()==27,"SH coefficients");
    run("pbr_set_ibl_sh",{scene,sh});
    auto mesh=run("pbr_add_primitive",{scene,str("sphere")})[0];
    run("pbr_add_mesh",{scene,tri,ids});
    run("pbr_load_obj",{scene,str("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n"),b(true)});
    run("pbr_set_material",{scene,mesh,d(.7),d(.2),d(.1)});
    auto skin=run("pbr_skin_dq",{a({1,2,3}),ints({0,0,0,0}),a({1,0,0,0}),a({0,0,0,1,0,0,0,0})})[0];
    CHECK(skin.ad==std::vector<double>({1,2,3}),"identity skinning");
    yes("pbr_render",{scene,out,dim,dim});
    CHECK(dst[32*w+32].a!=0,"opaque sphere center");
    release(scene);

    auto ps=run("particle_create",{i(256),i(42)})[0];
    run("particle_emit",{ps,i(80),str("sphere"),i(0),i(0),i(0),i(10),i(1),i(10)});
    run("particle_add_field",{ps,str("curl")});
    run("particle_set_sdf_collider",{ps,sdf});
    run("particle_step_frame",{ps,i(2)});
    run("particle_clear_fields",{ps});
    run("particle_boids_step",{ps});
    run("particle_sph_step",{ps});
    run("particle_sort_depth",{ps,i(0),i(0),i(-100),i(0),i(0),i(1)});
    run("particle_build_ribbons",{ps});
    run("particle_get_stats",{ps});
    run("particle_state_hash",{ps});
    yes("particle_render_rgba",{ps,out,dim,dim});
    release(ps);
    release(sdf);

    auto fl=run("fluid_create",{dim,dim})[0];
    run("fluid_set_obstacle",{fl,i(10),i(12),i(3)});
    run("fluid_inject",{fl,i(30),i(30),d(1),d(-1),i(1),i(0),i(0)});
    run("fluid_step_frame",{fl,i(3)});
    yes("fluid_export_rgba",{fl,out,dim,dim});
    run("fluid_get_stats",{fl});
    release(fl);
    auto world=run("xpbd_create")[0];
    auto rigid=run("xpbd_add_rigid",{world,i(0),i(1),i(0)})[0];
    run("xpbd_add_cloth",{world,i(4),i(4)});
    run("xpbd_add_softbody",{world,a({0,0,1,0,0,1}),ids});
    run("xpbd_fracture_voronoi",{world,dim,dim,i(6)});
    run("xpbd_step_frame",{world,i(2)});
    CHECK(run("xpbd_get_rigid",{world,rigid})[0].ad.size()==10,"rigid pose");
    run("xpbd_get_cloth_verts",{world});
    run("xpbd_state_hash",{world});
    release(world);

    std::vector<Val> c={d(.25),d(.55),d(.85)};
    auto roundtrip=[&](const char* forward,const char* inverse) {
        auto q=run(inverse,run(forward,c));
        for (int k=0;k<3;++k) CHECK(std::abs(c[k].d-q[k].d)<2e-6,forward << " roundtrip");
    };
    roundtrip("srgb_to_linear","linear_to_srgb");
    roundtrip("rgb_to_oklab","oklab_to_rgb");
    roundtrip("rgb_to_oklch","oklch_to_rgb");
    for(auto key : {"tonemap_agx","tonemap_pbr_neutral","tonemap_aces"}) run(key,c);
    yes("tonemap_rgba_batch",{out,dim,dim});
    auto lut=run("lut3d_load_cube",{str("LUT_3D_SIZE 2\n0 0 0\n1 0 0\n0 1 0\n1 1 0\n0 0 1\n1 0 1\n0 1 1\n1 1 1\n"),b(true)})[0];
    auto identity=run("lut3d_eval",{lut,c[0],c[1],c[2]});
    for (int k=0;k<3;++k) CHECK(std::abs(identity[k].d-c[k].d)<1e-6,"identity LUT");
    yes("lut3d_apply_rgba",{lut,out,dim,dim});
    release(lut);
    run("color_transfer_wasserstein",{out,dim,dim,in,dim,dim,i(2)});
    auto flow=run("flow_dis_compute",{in,in,dim,dim,i(2)})[0];
    auto mv=run("flow_sample",{flow,i(20),i(20)});
    CHECK(std::hypot(mv[0].d,mv[1].d)<1e-5,"zero motion");
    run("flow_stats",{flow});
    yes("flow_warp_rgba",{flow,in,out,dim,dim});
    release(flow);
    auto mapped=run("mls_deform_points",{a({3,4}),quad,quad})[0].ad;
    CHECK(mapped.size()==2 && std::hypot(mapped[0]-3,mapped[1]-4)<1e-5,"MLS fixed point");
    yes("mls_warp_rgba",{in,out,dim,dim,quad,quad});
    auto arap=run("arap_create",{quad,ints({0,1,2,0,2,3}),ints({0,1})})[0];
    run("arap_solve",{arap,a({0,0,10,0})});
    release(arap);
    yes("ewa_warp_rgba",{in,out,dim,dim,dim,dim,a({1,0,0,0,1,0,0,0,1})});
    yes("lanczos3_resize_rgba",{in,out,dim,dim,dim,dim});
    CHECK(std::memcmp(src.data(),dst.data(),src.size()*sizeof(PIXEL_RGBA))==0,"identity resize");
    for (bool vertical : {false,true}) {
        std::vector<PIXEL_RGBA> stripe(256*16), reduced(64*16);
        for(int j=0;j<256*16;++j) stripe[j]={BYTE((vertical?j/16:j)%4==0?255:0),42,77,255};
        int width=vertical?16:256, height=vertical?256:16;
        int ow=vertical?16:64, oh=vertical?64:16;
        auto args=std::vector<Val>{data(stripe.data()),data(reduced.data()),i(width),i(height),i(ow),i(oh)};
        yes("lanczos3_resize_rgba",args);
        auto legacy=reduced[32*(vertical?16:1)].r;
        args.push_back(b(true));
        yes("lanczos3_resize_rgba",args);
        std::cout << "Lanczos 4:1 stripe " << int(legacy) << " -> " << int(reduced[32*(vertical?16:1)].r) << "\n";
        for (int j=0;j<64*16;++j) {
            int u=vertical?j/16:j%64;
            if(u>3 && u<60) CHECK(std::abs(reduced[j].r-63.75)<1,"antialias rejects periodic stripes");
            CHECK(reduced[j].g==42 && reduced[j].a==255,"constant channels");
        }
        args[1]=args[0];
        yes("lanczos3_resize_rgba",args);
        CHECK(std::memcmp(stripe.data(),reduced.data(),reduced.size()*sizeof(PIXEL_RGBA))==0,"overlapping buffers");
    }
    run("dither_ostromoukhov",{out,dim,dim,i(4)});
    const auto x=d(.53), y=d(.26), z=d(.44);
    for (auto key : {"perlin_worley","worley_smin","gabor_noise","phasor_noise","turb_swiss","turb_jordan",
                     "ign","curl_noise_2d"}) {
        auto value=run(key,{x,y});
        CHECK(value[0].d==run(key,{x,y})[0].d,key << " repeatable");
    }
    auto xs=a({x.d,0,1,2,3,4,5,6,7}), ys=a({y.d,0,1,2,3,4,5,6,7}), zs=a({z.d,0,1,2,3,4,5,6,7});
    auto n2=run("simplex2s_2d_batch",{xs,ys,i(29)});
    auto n3=run("simplex2s_3d_batch",{xs,ys,zs,i(29)});
    for (int j=0;j<9;++j) {
        auto ax=d(xs.ad[j]), ay=d(ys.ad[j]), az=d(zs.ad[j]);
        CHECK(std::abs(run("simplex2s_2d",{ax,ay,i(29)})[0].d-n2[0].ad[j])<1e-5,"noise batch 2D");
        CHECK(std::abs(run("simplex2s_3d",{ax,ay,az,i(29)})[0].d-n3[0].ad[j])<1e-5,"noise batch 3D");
    }
    run("simplex2s_4d",{x,y,z,d(.32)});
    run("curl_noise_3d",{x,y,z});
    run("curl_noise_3d_batch",{xs,ys,zs});
    run("vortex_biot_savart",{x,y,z,a({0,0,0, 1,0,0, 1,.25})});
    run("prng_philox",{i(0),i(1),i(2),i(3)});
    run("prng_pcg32",{i(42)});
    run("r2_seq",{i(31)});
    run("cubic_bezier",{d(.5)});
    {
        // No DLL search or load in the module. The standalone harness exercises
        // the missing-runtime branch; Tools/test_lua_vm.py also preloads LuaJIT.
        auto vm_lut=run("vm_bezier_lut",{i(0),i(0),i(1),i(1),i(16)})[0];
        auto vm_arc=run("vm_nurbs_arclen",{a({0,0,0,1, 3,4,0,1}),i(1),i(64)})[0];
        auto vm_flight=run("vm_particle_flight",{i(4),i(1),i(100),i(80),i(20),i(0),i(1),i(2),i(1),i(1)})[0];
        auto vm_motion=run("vm_motion_batch",{i(4),i(1),i(-1),i(0),i(0),i(1),i(1),i(1),i(0),i(0),i(1),i(1)})[0];
        auto vm_boids=run("vm_boids_step",{a({0}),a({0}),a({0}),a({20}),a({0}),a({0}),
             i(2),d(.25),i(10),i(1),i(1),i(1),i(50),i(100),i(100),i(100)})[0];
        auto vm_emitter=run("vm_particle_integrate",{a({1,1,42,1,0,1,3,0,0,120,0,1,260,1280,720,0}),
             a({0,240,0,0,0,.25,0}),a({.45,0,0,0})})[0];
        if (GetModuleHandleW(L"luaJIT.dll")) {
            CHECK(vm_lut.ad.size()==16 && vm_lut.ad[7]==.5 && vm_lut.ad.back()==1,"private VM linear easing");
            CHECK(vm_arc.ad.size()==64 && std::abs(vm_arc.ad.back()-5)<1e-12,"private VM line length");
            CHECK(vm_flight.ad==std::vector<double>({-50,-40,0,50,-40,0,-50,40,0,50,40,0}),"private VM grid flight");
            CHECK(vm_motion.ad==std::vector<double>({.25,.5,.75,1}),"private VM uniform motion");
            CHECK(vm_boids.ad==std::vector<double>({10,0,0,20,0,0}),"private VM Boids integration");
            CHECK(vm_emitter.ad.size()==18 && vm_emitter.ad[0]==0 && vm_emitter.ad[1]==3,
                  "private VM emitter at birth");
        } else {
            CHECK(vm_lut.kind==Val::BOOL && !vm_lut.b && vm_arc.kind==Val::BOOL && !vm_arc.b,"no implicit DLL load");
            CHECK(vm_flight.kind==Val::BOOL && !vm_flight.b,"flight does not load the runtime");
            CHECK(vm_motion.kind==Val::BOOL && !vm_motion.b,"motion does not load the runtime");
            CHECK(vm_emitter.kind==Val::BOOL && !vm_emitter.b,"emitter does not load the runtime");
            CHECK(vm_boids.kind==Val::BOOL && !vm_boids.b,"Boids does not load the runtime");
        }
        CHECK(!run("vm_bezier_lut",{i(0),i(0),i(1),i(1),i(4097)})[0].b,"VM rejects oversized LUT");
        CHECK(!run("vm_nurbs_arclen",{a({0,0,0,1, 0,0,0,0}),i(1),i(8)})[0].b,"VM rejects zero weight");
        CHECK(!run("vm_particle_flight",{i(5),i(1),i(100),i(80),i(20),i(0),i(1),i(2),i(1),i(1)})[0].b,
              "VM rejects incomplete flight grid");
        CHECK(!run("vm_motion_batch",{i(65),i(64),i(2),i(0),i(0),i(0),i(1),i(1),i(0),i(0),i(1),i(1)})[0].b,
              "VM rejects oversized motion grid");
        CHECK(!run("vm_particle_integrate",{a({1,3001,42,1,0,1,3,0,0,120,0,1,260,1280,720,0}),
             a({0,240,0,0,0,.25,0}),a({.45,0,0,0})})[0].b,"VM rejects oversized emitter");
        CHECK(!run("vm_boids_step",{a({0}),a({0,1}),a({0}),a({20}),a({0}),a({0}),
             i(2),d(.25),i(10),i(1),i(1),i(1),i(50),i(100),i(100),i(100)})[0].b,"VM rejects unequal Boids arrays");
    }
    auto line=a({0,0,0, 1,0,0, 2,0,0, 3,0,0});
    auto spline=run("spline_create",{line})[0];
    CHECK(std::abs(run("spline_eval_arclen",{spline,d(.5)})[0].d-1.5)<1e-4,"spline midpoint");
    release(spline);
    run("rmf_bishop_frames",{line});
    auto fab=run("fabrik_solve",{line,i(5),i(0),i(0)})[0].ad;
    CHECK(fab.size()==12 && std::abs(fab[9]-3)<1e-5,"unreachable target preserves length");
    run("morph_hilbert_match",{tri,tri});
    for (auto key:{"morton3d_encode","hilbert3d_encode"}) run(key,{i(3),i(7),i(9)});
    auto q=run("quat_slerp",{i(0),i(0),i(0),i(1),i(0),i(0),i(1),i(0),d(.5)});
    CHECK(std::abs(q[2].d-std::sqrt(.5))<1e-6,"quaternion midpoint");
    run("quat_squad",{a({0,0,0,1, 0,0,0,1, 0,0,0,1, 0,0,0,1}),x});
    CHECK(std::abs(run("dual_num_eval",{str("sin"),x,i(2)})[1].d-2*std::cos(x.d))<1e-12,"chain rule");
    auto eig=run("eigen_sym3x3",{a({2,1,0,1,2,0,0,0,0})})[0].ad;
    std::sort(eig.begin(),eig.end());
    CHECK(std::abs(eig[2]-3)+std::abs(eig[1]-1)+std::abs(eig[0])<1e-12,"symmetric spectrum");
    auto dyn=run("dynamics2_create")[0], euro=run("one_euro_create")[0], kal=run("kalman_create")[0];
    for (int j=0;j<64;++j) {
        auto dt=d(j%2 ? 1./60 : 1./24);
        run("dynamics2_step",{dyn,x,dt});
        CHECK(std::abs(run("one_euro_step",{euro,x,dt})[0].d-x.d)<1e-6,"One Euro fixed point");
        CHECK(std::abs(run("kalman_update",{kal,x,dt})[0].d-x.d)<1e-10,"Kalman fixed point");
    }
    release(dyn); release(euro); release(kal);
    std::vector<double> pcm(1024);
    for (int j=0;j<1024;++j) pcm[j]=std::sin(2*3.141592653589793*16*j/1024);
    auto mag=run("audio_fft",{a(pcm),i(0)})[0].ad;
    CHECK(mag.size()==513 && std::abs(mag[16]-1023./2048)<2e-5,"legacy Hann gain");
    std::vector<double> alternating(1024,1);
    for(int j=1;j<1024;j+=2) alternating[j]=-1;
    for(int win=0;win<3;++win) {
        auto amp=[&](const std::vector<double>& v,int bin){
            return run("audio_fft",{a(v),i(win),b(true)})[0].ad[bin];
        };
        CHECK(std::abs(amp(pcm,16)-1)<2e-5,"sinusoid amplitude");
        CHECK(std::abs(amp(std::vector<double>(1024,1),0)-1)<2e-5,"DC amplitude");
        CHECK(std::abs(amp(alternating,512)-1)<2e-5,"Nyquist amplitude");
    }
    auto mir=run("audio_mir_create",{i(48000)})[0];
    run("audio_cqt",{mir,a(pcm)});
    run("audio_analyze",{mir,a(pcm)});
    release(mir);
    run("font_outline",{str("Arial"),i(65)});
    yes("font_msdf_generate",{str("Arial"),i(65),out,dim,dim});
    run("layout_circle_pack",{dim,dim,i(10),i(1),i(5)});
    run("layout_lloyd_voronoi",{quad,dim,dim,i(3)});
    run("layout_graph_fr",{quad,ints({0,1,1,2,2,3,3,0}),dim,dim,i(3)});
    {
        auto xyz=a({0,0,0, 1,0,0, -1,0,0, 0,0,0});
        const std::vector<double> expected{1,2,.5, 3,1,.5, 4,2,.5};
        auto links=run("proximity_links",{xyz,i(2),i(1)})[0];
        CHECK(links.ad==expected,"proximity ties, duplicate points and symmetric edge suppression");
        auto none=run("proximity_links",{xyz,i(1),i(4)})[0];
        CHECK(none.kind==Val::ARR_DBL && none.ad.empty(),"strict proximity radius");
        auto invalid=run("proximity_links",{xyz,i(1),i(33)})[0];
        CHECK(invalid.kind==Val::BOOL && !invalid.b,"proximity limit validation");
    }
    run("purge_cache");
}

// Benchmarks include host marshaling, filter setup, worker synchronization and output writes.
template<class Call>
static void resize_benchmark(Call& call, bool antialias) {
    auto i=Val::make_int;
    for(int w : {1920,3840,7680}) {
        int h=w*9/16;
        std::vector<PIXEL_RGBA> src(w*h), dst(w*h/4);
        std::mt19937 rng(7122);
        for(auto& c:src) c={BYTE(rng()),BYTE(rng()),BYTE(rng()),BYTE(rng())};
        std::vector<Val> args={Val::make_data(src.data()),Val::make_data(dst.data()),i(w),i(h),i(w/2),i(h/2)};
        if (antialias) args.push_back(Val::make_bool(true));
        std::vector<double> ms;
        for(int sample=-3;sample<20;++sample) {
            auto start=std::chrono::steady_clock::now();
            auto result=call("lanczos3_resize_rgba",args);
            auto end=std::chrono::steady_clock::now();
            CHECK(!result.empty() && result[0].b,"resize benchmark");
            if(sample>=0) ms.push_back(std::chrono::duration<double,std::milli>(end-start).count());
        }
        uint64_t hash=14695981039346656037ULL;
        for(auto& c:dst) for(auto v:{c.r,c.g,c.b,c.a}) hash=(hash^v)*1099511628211ULL;
        std::sort(ms.begin(),ms.end());
        std::cout << "resize " << w << "x" << h << " half, aa=" << antialias << " n=20 p50=" << (ms[9]+ms[10])*.5
                  << " p95=" << ms[18] << " ms hash=" << hash << "\n";
    }
}
