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
    int spawned=run("xpbd_fracture_voronoi",{world,dim,dim,i(6)})[0].i;
    run("xpbd_step_frame",{world,i(2)});
    CHECK(run("xpbd_get_rigid",{world,rigid})[0].ad.size()==10,"rigid pose");
    CHECK(spawned>0,"voronoi shard count");
    auto shard_poly=run("xpbd_get_rigid_poly",{world,i(1)})[0].ad;
    CHECK(shard_poly.size()>=6 && (shard_poly.size()%2)==0,"rigid poly verts");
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
        // These six public entry points also work in a process without Lua.
        auto vm_lut=run("vm_bezier_lut",{i(0),i(0),i(1),i(1),i(16)})[0];
        auto vm_arc=run("vm_nurbs_arclen",{a({0,0,0,1, 3,4,0,1}),i(1),i(64)})[0];
        auto vm_flight=run("vm_particle_flight",{i(4),i(1),i(100),i(80),i(20),i(0),i(1),i(2),i(1),i(1)})[0];
        auto vm_motion=run("vm_motion_batch",{i(4),i(1),i(-1),i(0),i(0),i(1),i(1),i(1),i(0),i(0),i(1),i(1)})[0];
        auto vm_boids=run("vm_boids_step",{a({0}),a({0}),a({0}),a({20}),a({0}),a({0}),
             i(2),d(.25),i(10),i(1),i(1),i(1),i(50),i(100),i(100),i(100)})[0];
        auto vm_emitter=run("vm_particle_integrate",{a({1,1,42,1,0,1,3,0,0,120,0,1,260,1280,720,0}),
             a({0,240,0,0,0,.25,0}),a({.45,0,0,0})})[0];
        CHECK(vm_lut.ad.size()==16 && vm_lut.ad[7]==.5 && vm_lut.ad.back()==1,"native linear easing");
        CHECK(vm_arc.ad.size()==64 && std::abs(vm_arc.ad.back()-5)<1e-12,"native line length");
        CHECK(vm_flight.ad==std::vector<double>({-50,-40,0,50,-40,0,-50,40,0,50,40,0}),"native grid flight");
        CHECK(vm_motion.ad==std::vector<double>({.25,.5,.75,1}),"native uniform motion");
        CHECK(vm_boids.ad==std::vector<double>({10,0,0,20,0,0}),"native Boids integration");
        CHECK(vm_emitter.ad.size()==18 && vm_emitter.ad[0]==0 && vm_emitter.ad[1]==3,
              "native emitter at birth");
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

    // === M44-M55 Regression Assertions ===
    // M44: AgX neutral gray (0.18) matches HLSL (~0.497, zero channel divergence) across scalar/AVX2/tail
    {
        auto g_s = run("tonemap_agx", {d(0.18), d(0.18), d(0.18), d(0.0), b(false)});
        CHECK(std::abs(g_s[0].d - 0.497) < 0.004 &&
              std::abs(g_s[1].d - 0.497) < 0.004 &&
              std::abs(g_s[2].d - 0.497) < 0.004 &&
              std::max({std::abs(g_s[0].d - g_s[1].d), std::abs(g_s[1].d - g_s[2].d), std::abs(g_s[0].d - g_s[2].d)}) < 1e-3,
              "M44 scalar AgX neutral 0.18 gray matches HLSL ~0.497 with neutral channels");
        // Verify batch AVX2 (8-lane) + tail (11 pixels) parity against SSE2 and scalar
        constexpr int agx_n = 11;
        // sRGB 117/255 -> linear ~0.178 (close to 0.18)
        std::vector<PIXEL_RGBA> agx_avx(agx_n, PIXEL_RGBA{117, 117, 117, 255});
        std::vector<PIXEL_RGBA> agx_sse = agx_avx;
        run("set_force_sse2", {b(false)});
        yes("tonemap_rgba_batch", {data(agx_avx.data()), i(agx_n), i(1), d(0.0), d(0.0)});
        run("set_force_sse2", {b(true)});
        yes("tonemap_rgba_batch", {data(agx_sse.data()), i(agx_n), i(1), d(0.0), d(0.0)});
        run("set_force_sse2", {b(false)});
        for (int k = 0; k < agx_n; ++k) {
            CHECK(std::abs(int(agx_avx[k].r) - int(agx_sse[k].r)) <= 1 &&
                  std::abs(int(agx_avx[k].g) - int(agx_sse[k].g)) <= 1 &&
                  std::abs(int(agx_avx[k].b) - int(agx_sse[k].b)) <= 1,
                  "M44 AgX batch AVX2 vs SSE2 parity across lanes and tail");
            CHECK(std::abs(int(agx_avx[k].r) - int(agx_avx[k].g)) <= 1 &&
                  std::abs(int(agx_avx[k].g) - int(agx_avx[k].b)) <= 1 &&
                  agx_avx[k].r >= 124 && agx_avx[k].r <= 129,
                  "M44 AgX batch neutral gray ~126/255 (~0.495)");
        }
        // Punchy=1 matches HLSL punchy formula (1.35 saturation factor, neutral gray remains neutral)
        auto gp = run("tonemap_agx", {d(0.18), d(0.18), d(0.18), d(1.0), b(false)});
        CHECK(std::max({std::abs(gp[0].d - gp[1].d), std::abs(gp[1].d - gp[2].d)}) < 1e-3,
              "M44 AgX punchy=1 preserves neutral gray");
    }

    // M45: Pixel sort luma key parity across lengths 7, 8, 9 and tie-case RGB=(4,41,25)
    {
        for (int len : {7, 8, 9}) {
            std::vector<PIXEL_RGBA> base(static_cast<size_t>(len));
            for (int k = 0; k < len; ++k) {
                if (k == 0 || k == len - 1) base[k] = {4, 41, 25, static_cast<BYTE>(200 + k)};
                else if (k % 2 == 0) base[k] = {4, 41, 25, static_cast<BYTE>(100 + k)};
                else base[k] = {static_cast<BYTE>(30 * k), static_cast<BYTE>(15 * k), static_cast<BYTE>(50), 255};
            }
            auto p_avx = base, p_sse = base;
            run("set_force_sse2", {b(false)});
            yes("pixel_sort", {data(p_avx.data()), i(len), i(1), i(0), d(0.0), d(0.0), d(1.0), b(false)});
            run("set_force_sse2", {b(true)});
            yes("pixel_sort", {data(p_sse.data()), i(len), i(1), i(0), d(0.0), d(0.0), d(1.0), b(false)});
            run("set_force_sse2", {b(false)});
            CHECK(std::memcmp(p_avx.data(), p_sse.data(), base.size() * sizeof(PIXEL_RGBA)) == 0,
                  "M45 pixel_sort AVX2 == SSE2 bit-exact for len=" << len);
            // Verify relative order of identical RGB=(4,41,25) pixels is preserved (stable sort!)
            std::vector<BYTE> alphas;
            for (const auto& px : p_avx) if (px.r == 4 && px.g == 41 && px.b == 25) alphas.push_back(px.a);
            CHECK(alphas.size() >= 2 && alphas.front() == 200 && alphas.back() == static_cast<BYTE>(200 + len - 1),
                  "M45 pixel_sort stable tie order for RGB=(4,41,25) len=" << len);
        }
    }

    // M46: NURBS arc-length integration across internal knots & high-weight rational curves
    {
        auto poly = a({0,0,0,1, 1,0,0,1, 4,0,0,1});
        for (int segs : {4, 5, 7, 16}) {
            auto arc = run("vm_nurbs_arclen", {poly, i(1), i(segs)})[0].ad;
            CHECK(arc.size() == static_cast<size_t>(segs) && std::abs(arc.back() - 4.0) < 1e-11,
                  "M46 degree-1 NURBS exact length 4.0 for segs=" << segs);
            for (size_t k = 1; k < arc.size(); ++k) CHECK(arc[k] >= arc[k - 1], "M46 monotonic arclen");
        }
        auto weighted = a({0,0,0,1, 1,2,0,50, 2,0,0,1});
        auto w5 = run("vm_nurbs_arclen", {weighted, i(2), i(5)})[0].ad;
        auto w32 = run("vm_nurbs_arclen", {weighted, i(2), i(32)})[0].ad;
        CHECK(std::abs(w5.back() - w32.back()) < 1e-8, "M46 high-weight rational NURBS length invariant to segment count");
    }

    // M47: Solid sphere collider degenerate center escape vs hollow container
    {
        auto base_emit = a({1,1,42,1, 0.25,1,3,0, 0,0,0,0, 0,1280,720,0});
        auto zero_phys = a({0,0,0,0,0,0,0});
        auto zero_jit  = a({0,0,0,0});
        // Solid sphere at origin R=50, particle at (0,0,0) with v=(0,0,0)
        auto col_solid = a({0,0, 0,0,0, 50,0, 0.8,0,0, 0,0,0, 0});
        auto out_solid = run("vm_particle_integrate", {base_emit, zero_phys, zero_jit, col_solid})[0].ad;
        double d_solid = std::hypot(out_solid[12], out_solid[13], out_solid[14]);
        CHECK(std::abs(d_solid - 50.0) < 1e-9 && std::abs(out_solid[13] - 50.0) < 1e-9,
              "M47 solid sphere center particle projects cleanly to surface");
        // Moving solid sphere at (0.005, 0, 0) R=50, particle at origin -> radial escape along (-1,0,0)
        auto col_off = a({0,0, 0,0,0, 0,0, 0.8,0,0, 0.005,0,0, 50});
        auto out_off = run("vm_particle_integrate", {base_emit, zero_phys, zero_jit, col_off})[0].ad;
        CHECK(std::abs(out_off[12] - (-49.995)) < 1e-9 && std::abs(out_off[13]) < 1e-9,
              "M47 solid sphere near-center (0.005) projects along radial normal");
        // Hollow container sphere R=50 (mode=1), particle at center stays undisturbed
        auto col_hollow = a({0,0, 0,0,0, 50,1, 0.8,0,0, 0,0,0, 0});
        auto out_hollow = run("vm_particle_integrate", {base_emit, zero_phys, zero_jit, col_hollow})[0].ad;
        CHECK(std::hypot(out_hollow[12], out_hollow[13], out_hollow[14]) < 1e-9,
              "M47 hollow container center particle remains undisturbed");
    }

    // M48: classic_filter op=9 double accumulator prevents float 2^24 saturation on >16.7M white pixels
    {
        auto run_cluster_dist = [&](int cw, int ch) -> std::array<int, 3> {
            const size_t total = static_cast<size_t>(cw) * static_cast<size_t>(ch);
            std::vector<PIXEL_RGBA> img(total);
            for (size_t idx = 0; idx < total; ++idx) {
                const size_t m8 = idx & 7u;
                if (m8 == 0) img[idx] = {0, 0, 0, 255};
                else if (m8 == 1) img[idx] = {128, 128, 128, 255};
                else img[idx] = {255, 255, 255, 255};
            }
            yes("classic_filter", {data(img.data()), i(cw), i(ch), i(9), i(3), i(0), i(255), d(0.0)});
            return {img[0].r, img[1].r, img[2].r};
        };
        auto c_small = run_cluster_dist(64, 64);
        auto c_large = run_cluster_dist(4800, 4800); // 75% = 17,280,000 > 2^24
        CHECK(c_small == c_large && c_large[0] == 0 && c_large[1] == 128 && c_large[2] == 255,
              "M48 classic_filter k-means double accumulator preserves centers at >2^24 pixels");
    }

    // M49 & M50: Exact double EDT on 5003x2 & 2x5003, plus 1x2 / 2x1 / 1x1 sampling
    {
        std::vector<PIXEL_RGBA> wide_mask(5003 * 2, PIXEL_RGBA{0, 0, 0, 0});
        wide_mask[5001] = {255, 255, 255, 255};
        wide_mask[5002] = {255, 255, 255, 255};
        auto h_wide = run("edt_exact", {data(wide_mask.data()), i(5003), i(2)})[0];
        CHECK(std::abs(run("sdf_sample", {h_wide, i(5002), i(0)})[0].d - (-1.0)) < 1e-5 &&
              std::abs(run("sdf_sample", {h_wide, i(5001), i(0)})[0].d - (-1.0)) < 1e-5 &&
              std::abs(run("sdf_sample", {h_wide, i(5000), i(0)})[0].d - 1.0) < 1e-5,
              "M49 5003x2 EDT exact SDF -1 at (5002,0)");
        release(h_wide);

        std::vector<PIXEL_RGBA> tall_mask(2 * 5003, PIXEL_RGBA{0, 0, 0, 0});
        tall_mask[static_cast<size_t>(5001) * 2] = {255, 255, 255, 255};
        tall_mask[static_cast<size_t>(5002) * 2] = {255, 255, 255, 255};
        auto h_tall = run("edt_exact", {data(tall_mask.data()), i(2), i(5003)})[0];
        CHECK(std::abs(run("sdf_sample", {h_tall, i(0), i(5002)})[0].d - (-1.0)) < 1e-5,
              "M49 2x5003 transposed EDT exact SDF -1 at (0,5002)");
        release(h_tall);

        PIXEL_RGBA m12[2] = {{255,255,255,255}, {0,0,0,0}};
        auto h12 = run("edt_exact", {data(m12), i(1), i(2)})[0];
        CHECK(std::abs(run("sdf_sample", {h12, i(0), i(0)})[0].d - (-1.0)) < 1e-5 &&
              std::abs(run("sdf_sample", {h12, i(0), i(1)})[0].d - 1.0) < 1e-5,
              "M50 1x2 EDT exact -1 and +1");
        release(h12);

        auto h21 = run("edt_exact", {data(m12), i(2), i(1)})[0];
        CHECK(std::abs(run("sdf_sample", {h21, i(0), i(0)})[0].d - (-1.0)) < 1e-5 &&
              std::abs(run("sdf_sample", {h21, i(1), i(0)})[0].d - 1.0) < 1e-5,
              "M50 2x1 EDT exact -1 and +1");
        release(h21);
    }

    // M51: MLS alpha=4 at x=1000 translates cleanly without underflow or shrinkage
    {
        auto P = a({0,0, 1,0});
        auto Q = a({10,0, 11,0});
        for (int mode : {0, 1, 2}) {
            auto r = run("mls_deform_points", {a({1000,0, 5,3}), P, Q, i(mode), d(4.0)})[0].ad;
            CHECK(r.size() == 4 &&
                  std::abs(r[0] - 1010.0) < 1e-3 && std::abs(r[1] - 0.0) < 1e-3 &&
                  std::abs(r[2] - 15.0) < 1e-4 && std::abs(r[3] - 3.0) < 1e-4,
                  "M51 MLS alpha=4 at x=1000 pure translation mode=" << mode);
        }
    }

    // M52: ARAP duplicate anchors, out-of-bounds anchors, unanchored component, and mismatched targets rejected
    {
        auto tri2d = a({0,0, 10,0, 0,10});
        auto tri_i = ints({0,1,2});
        CHECK(call("arap_create", {tri2d, tri_i, ints({0,0})}).empty(), "M52 ARAP rejects duplicate anchors [0,0]");
        CHECK(call("arap_create", {tri2d, tri_i, ints({0,5})}).empty(), "M52 ARAP rejects out-of-bounds anchor");
        CHECK(call("arap_create", {tri2d, tri_i, ints({-1})}).empty(), "M52 ARAP rejects negative anchor");
        auto two_tris = a({0,0, 10,0, 0,10, 20,0, 30,0, 20,10});
        CHECK(call("arap_create", {two_tris, ints({0,1,2, 3,4,5}), ints({0})}).empty(),
              "M52 ARAP rejects unanchored connected component");
        auto h_arap = run("arap_create", {tri2d, tri_i, ints({0,1})})[0];
        CHECK(call("arap_solve", {h_arap, a({0,0})}).empty(), "M52 ARAP rejects missing target positions");
        auto ok_arap = run("arap_solve", {h_arap, a({10,0, 20,0})})[0].ad;
        CHECK(ok_arap.size() == 6 && std::abs(ok_arap[0] - 10.0) < 0.05 && std::abs(ok_arap[2] - 20.0) < 0.05,
              "M52 ARAP valid solve preserves anchor targets");
        release(h_arap);
    }

    // M53: In-place and partially overlapping buffers for flow_warp_rgba, mls_warp_rgba, ewa_warp_rgba
    {
        constexpr int ow = 32, oh = 24;
        std::vector<PIXEL_RGBA> orig(ow * oh), ref(ow * oh), inpl(ow * oh), ov_buf((oh + 2) * ow);
        for (int py = 0; py < oh; ++py) for (int px = 0; px < ow; ++px)
            orig[py * ow + px] = {BYTE((px * 7 + py * 3) & 255), BYTE((px * 5 + py * 11) & 255), BYTE((px ^ py) * 9), 255};
        // MLS warp translation by (+2, +1)
        auto P = a({0,0, 31,0, 0,23, 31,23});
        auto Q = a({2,1, 33,1, 2,24, 33,24});
        yes("mls_warp_rgba", {data(orig.data()), data(ref.data()), i(ow), i(oh), P, Q, i(0), d(1.0)});
        inpl = orig;
        yes("mls_warp_rgba", {data(inpl.data()), data(inpl.data()), i(ow), i(oh), P, Q, i(0), d(1.0)});
        CHECK(std::memcmp(ref.data(), inpl.data(), ref.size() * sizeof(PIXEL_RGBA)) == 0, "M53 mls_warp_rgba in-place == disjoint");
        std::copy(orig.begin(), orig.end(), ov_buf.begin());
        yes("mls_warp_rgba", {data(ov_buf.data()), data(ov_buf.data() + ow), i(ow), i(oh), P, Q, i(0), d(1.0)});
        CHECK(std::memcmp(ref.data(), ov_buf.data() + ow, ref.size() * sizeof(PIXEL_RGBA)) == 0, "M53 mls_warp_rgba 1-row overlap == disjoint");

        // EWA warp translation by (+2, +1)
        auto Hmat = a({1,0,-2, 0,1,-1, 0,0,1});
        yes("ewa_warp_rgba", {data(orig.data()), data(ref.data()), i(ow), i(oh), i(ow), i(oh), Hmat});
        inpl = orig;
        yes("ewa_warp_rgba", {data(inpl.data()), data(inpl.data()), i(ow), i(oh), i(ow), i(oh), Hmat});
        CHECK(std::memcmp(ref.data(), inpl.data(), ref.size() * sizeof(PIXEL_RGBA)) == 0, "M53 ewa_warp_rgba in-place == disjoint");
        std::copy(orig.begin(), orig.end(), ov_buf.begin());
        yes("ewa_warp_rgba", {data(ov_buf.data()), data(ov_buf.data() + ow), i(ow), i(oh), i(ow), i(oh), Hmat});
        CHECK(std::memcmp(ref.data(), ov_buf.data() + ow, ref.size() * sizeof(PIXEL_RGBA)) == 0, "M53 ewa_warp_rgba 1-row overlap == disjoint");

        // Flow warp with non-zero synthetic motion
        std::vector<PIXEL_RGBA> orig2(ow * oh);
        for (int py = 0; py < oh; ++py) for (int px = 0; px < ow; ++px)
            orig2[py * ow + px] = orig[py * ow + std::clamp(px - 1, 0, ow - 1)];
        auto hfl = run("flow_dis_compute", {data(orig.data()), data(orig2.data()), i(ow), i(oh), i(2)})[0];
        yes("flow_warp_rgba", {hfl, data(orig.data()), data(ref.data()), i(ow), i(oh), d(1.0)});
        inpl = orig;
        yes("flow_warp_rgba", {hfl, data(inpl.data()), data(inpl.data()), i(ow), i(oh), d(1.0)});
        CHECK(std::memcmp(ref.data(), inpl.data(), ref.size() * sizeof(PIXEL_RGBA)) == 0, "M53 flow_warp_rgba in-place == disjoint");
        std::copy(orig.begin(), orig.end(), ov_buf.begin());
        yes("flow_warp_rgba", {hfl, data(ov_buf.data()), data(ov_buf.data() + ow), i(ow), i(oh), d(1.0)});
        CHECK(std::memcmp(ref.data(), ov_buf.data() + ow, ref.size() * sizeof(PIXEL_RGBA)) == 0, "M53 flow_warp_rgba 1-row overlap == disjoint");
        release(hfl);
    }

    // M54: DIS optical flow boundary windows (7x7, 8x8, 10x10, 13x13) cover right/bottom strips
    {
        for (int sz : {7, 8, 10, 13}) {
            std::vector<PIXEL_RGBA> im1(sz * sz), im2(sz * sz);
            auto pat = [](double fx, double fy) -> BYTE {
                double v = 0.5 + 0.3 * std::sin(fx * 0.9) * std::cos(fy * 0.7) + 0.2 * std::sin((fx + fy) * 1.1);
                return static_cast<BYTE>(std::clamp(v * 255.0, 0.0, 255.0));
            };
            for (int py = 0; py < sz; ++py) {
                for (int px = 0; px < sz; ++px) {
                    BYTE c1 = pat(px, py);
                    BYTE c2 = pat(px - 1.0, py); // image shifted +1 in x
                    im1[py * sz + px] = {c1, c1, c1, 255};
                    im2[py * sz + px] = {c2, c2, c2, 255};
                }
            }
            auto hfl = run("flow_dis_compute", {data(im1.data()), data(im2.data()), i(sz), i(sz), i(2)})[0];
            auto corner = run("flow_sample", {hfl, i(sz - 1), i(sz - 1)});
            CHECK(corner[0].d > 0.5 && corner[0].d < 1.5 && std::abs(corner[1].d) < 0.5,
                  "M54 DIS optical flow covers right/bottom corner for sz=" << sz << " (u=" << corner[0].d << ")");
            release(hfl);
        }
    }

    // M55: Strict .cube LUT validation (rejects truncated rows, NaN, and inverted DOMAIN)
    {
        // Truncated last row (only 1 number)
        CHECK(call("lut3d_load_cube", {str("LUT_3D_SIZE 2\n0 0 0\n1 0 0\n0 1 0\n1 1 0\n0 0 1\n1 0 1\n0 1 1\n1\n"), b(true)}).empty(),
              "M55 rejects truncated .cube row with 1 float");
        // Truncated row with 2 numbers
        CHECK(call("lut3d_load_cube", {str("LUT_3D_SIZE 2\n0 0 0\n1 0 0\n0 1 0\n1 1 0\n0 0 1\n1 0 1\n0 1 1\n1 1\n"), b(true)}).empty(),
              "M55 rejects truncated .cube row with 2 floats");
        // Inverted DOMAIN_MIN >= DOMAIN_MAX
        CHECK(call("lut3d_load_cube", {str("LUT_3D_SIZE 2\nDOMAIN_MIN 1 0 0\nDOMAIN_MAX 0 1 1\n0 0 0\n1 0 0\n0 1 0\n1 1 0\n0 0 1\n1 0 1\n0 1 1\n1 1 1\n"), b(true)}).empty(),
              "M55 rejects inverted DOMAIN_MIN >= DOMAIN_MAX");
        // Non-finite entry
        CHECK(call("lut3d_load_cube", {str("LUT_3D_SIZE 2\n0 0 0\n1 0 0\n0 1 0\n1 1 0\n0 0 1\n1 0 1\n0 1 1\nnan 1 1\n"), b(true)}).empty(),
              "M55 rejects NaN entry in .cube LUT");
    }

    // M56: Phys2D weld huge-angle O(1) wrap + tiny-stiffness spring
    {
        auto pw = run("phys2d_create", {d(1.0)})[0];
        run("phys2d_add_body", {pw, i(1), i(2), i(4), d(0.0), d(0.0), d(2.0), d(10.0), d(0.0)});
        // Dynamic body with huge angle + weld + tiny-stiffness spring must step cleanly without hang/NaN
        run("phys2d_add_body", {pw, i(2), i(1), i(1), d(5.0), d(0.0), d(1.0), d(1.0), d(1e6)});
        run("phys2d_add_joint", {pw, i(2), i(0), str("weld"), d(0.0), d(0.0), d(5.0), d(0.0), d(0.0), d(0.1)});
        run("phys2d_add_joint", {pw, i(2), i(0), str("spring"), d(0.0), d(0.0), d(6.0), d(0.0), d(1e-300), d(0.0)});
        run("phys2d_step", {pw, i(5), d(60.0), i(4)});
        auto bds = run("phys2d_get_bodies", {pw});
        CHECK(bds[0].ad.size() == 14, "M56 phys2d_step with weld & tiny-stiffness spring finite");
        release(pw);
    }

    // M57: MPM snapshot consistency on mid-sim particle addition + scrub-back + extreme svd2x2
    {
        auto mpm = run("mpm_create", {i(32), i(4096)})[0];
        run("mpm_add_rect", {mpm, d(0.3), d(0.3), d(0.45), d(0.45), i(1)});
        run("mpm_step", {mpm, i(2)});
        run("mpm_add_rect", {mpm, d(0.55), d(0.3), d(0.65), d(0.45), i(0)});
        run("mpm_step", {mpm, i(0)}); // scrub back to frame 0
        run("mpm_add_rect", {mpm, d(0.4), d(0.5), d(0.5), d(0.6), i(2)});
        run("mpm_step", {mpm, i(2)});
        yes("mpm_render", {mpm, out, dim, dim, d(2.0)});
        release(mpm);
        auto svd2 = run("svd2x2", {d(1e300), d(0.0), d(0.0), d(1e300)});
        CHECK(svd2[0].ad.size() == 10, "M57 svd2x2 extreme double inputs stay finite");
    }

    // M58: persistence_filter_2d clamps entire pruned peak basin (shoulders included, no fake new peak)
    {
        std::vector<PIXEL_RGBA> row5 = {
            {230, 230, 230, 255},
            { 50,  50,  50, 255},
            {130, 130, 130, 255},
            {100, 100, 100, 255},
            { 80,  80,  80, 255}
        };
        run("persistence_filter_2d", {data(row5.data()), i(5), i(1), d(0.40)});
        CHECK(row5[0].r >= 225 && row5[2].r <= 55 && row5[3].r <= 55 && row5[4].r <= 55,
              "M58 persistence_filter_2d clamps pruned peak AND its shoulder pixels (r2="
              << int(row5[2].r) << " r3=" << int(row5[3].r) << " r4=" << int(row5[4].r) << ")");
    }

    // M59: XPBD scrub-back after mid-sim add_cloth/add_softbody + INT_MAX softbody index guard
    {
        auto xw = run("xpbd_create")[0];
        run("xpbd_step_frame", {xw, i(3)});
        run("xpbd_add_cloth", {xw, i(4), i(4)});
        run("xpbd_add_softbody", {xw, a({0,0, 10,0, 0,10}), ints({0, 1, 2, 0x7fffffff, 0, 1})});
        run("xpbd_step_frame", {xw, i(0)}); // scrub back to frame 0 (verts shrinks to 0)
        run("xpbd_step_frame", {xw, i(2)}); // must not OOB-index stale constraints
        release(xw);
    }

    // M60: PBR/3D BVH axis-aligned ray on flat AABB, small-scale SAH, OBJ v//vn, z_near==z_far, CW extrude, Poisson edge
    {
        auto bvh = run("bvh_build", {tri, ids})[0];
        // Ray on flat AABB boundary (z=0, x=0.05, y=0.05) with axis-aligned dir (0,0,-1)
        auto bh = run("bvh_raycast", {bvh, d(0.05), d(0.05), d(2.0), d(0.0), d(0.0), d(-1.0)});
        CHECK(bh[0].b && std::abs(bh[1].d - 2.0) < 1e-4, "M60 BVH axis-aligned ray hits flat AABB");
        auto bh_zero = run("bvh_raycast", {bvh, d(0.2), d(0.2), d(2.0), d(0.0), d(0.0), d(0.0)});
        CHECK(!bh_zero[0].b, "M60 BVH rejects zero-direction ray cleanly");
        release(bvh);

        auto sc = run("pbr_scene_create", {dim, dim})[0];
        run("pbr_set_camera", {sc, d(0), d(0), d(-5), d(0), d(0), d(0), d(45), d(10.0), d(10.0)});
        run("pbr_load_obj", {sc, str("v 0 0 0\nv 1 0 0\nv 0 1 0\nvn 0 0 -1\nf 1//1 2//1 3//1\nf -3//-1 -2//-1 -1//-1\n"), b(true)});
        yes("pbr_render", {sc, out, dim, dim});
        release(sc);

        // CW quad extrude must have outward side normals matching CCW caps
        const Val cw_quad = a({0,0, 0,10, 10,10, 10,0});
        auto ext = run("geom_extrude_bevel", {cw_quad, d(2.0), d(0.2)});
        const auto& ev = ext[0].ad;
        const auto& ei = ext[1].ai;
        // Side triangles start after 2*2=4 cap triangles (12 indices)
        int checked_sides = 0;
        bool side_outward = true;
        for (size_t t = 12; t + 2 < ei.size(); t += 3) {
            int i0 = ei[t], i1 = ei[t + 1], i2 = ei[t + 2];
            double ax = ev[3*i1]-ev[3*i0], ay = ev[3*i1+1]-ev[3*i0+1], az = ev[3*i1+2]-ev[3*i0+2];
            double bx = ev[3*i2]-ev[3*i0], by = ev[3*i2+1]-ev[3*i0+1], bz = ev[3*i2+2]-ev[3*i0+2];
            double nx = ay*bz - az*by, ny = az*bx - ax*bz;
            if (nx * nx + ny * ny < 1e-9) continue;
            double cx = (ev[3*i0]+ev[3*i1]+ev[3*i2])/3.0 - 5.0;
            double cy = (ev[3*i0+1]+ev[3*i1+1]+ev[3*i2+1])/3.0 - 5.0;
            if (nx * cx + ny * cy <= 0.0) side_outward = false;
            ++checked_sides;
        }
        CHECK(checked_sides >= 8 && side_outward, "M60 geom_extrude_bevel CW polygon emits outward-facing side walls");
        run("geom_poisson_disk", {d(3.181980515339464), d(3.181980515339464), d(0.5), i(7), i(200)});
    }

    // M61: Vision — guided_filter_2d small eps=1e-8 edge preservation, phase_corr_2d huge scale, seam_carve_2d 1-px enlarge
    {
        std::vector<PIXEL_RGBA> edge_img(32 * 32);
        for (int py = 0; py < 32; ++py)
            for (int px = 0; px < 32; ++px) {
                BYTE v = (px < 16) ? 100 : 120;
                edge_img[py * 32 + px] = {v, v, v, 255};
            }
        std::vector<PIXEL_RGBA> edge_out(32 * 32);
        yes("guided_filter_2d", {data(edge_img.data()), data(edge_img.data()), i(32), i(32), i(3), d(1e-8), data(edge_out.data())});
        CHECK(int(edge_out[16 * 32 + 24].r) - int(edge_out[16 * 32 + 8].r) >= 15,
              "M61 guided_filter_2d preserves monochrome edge at eps=1e-8");

        std::vector<double> huge_a(64, 0.0), huge_b(64, 0.0);
        for (int py = 0; py < 8; ++py)
            for (int px = 0; px < 8; ++px) {
                huge_a[py * 8 + px] = 1e25 * std::sin(px * 0.8) * std::cos(py * 0.7);
                huge_b[py * 8 + px] = 1e25 * std::sin((px - 1) * 0.8) * std::cos(py * 0.7);
            }
        run("phase_corr_2d", {a(huge_a), a(huge_b), i(8), i(8)});

        std::vector<PIXEL_RGBA> col1(8, {40, 80, 120, 255}), col4(32, {0, 0, 0, 0});
        auto sc_res = run("seam_carve_2d", {data(col1.data()), i(1), i(8), i(4), i(8), data(col4.data())});
        CHECK(sc_res.size() >= 3 && sc_res[1].i == 4 && sc_res[2].i == 8 && col4[31].b == 120,
              "M61 seam_carve_2d enlarges 1x8 -> 4x8 completely");
    }

    // M62 meta-table vector tests live in test_aul2box_core.cpp (with explicit H.meta_gc)

    // M63: Consolidated — earcut degenerate hole remap, resize partial overlap & extreme aspect, puppet alpha=4, pixel_sort lossless
    {
        // Outer [0..3], degenerate 2-vertex hole [4..5], valid hole [6..9]
        auto ec = run("earcut_triangulate", {
            a({0,0, 20,0, 20,20, 0,20,  1,1, 2,2,  5,5, 5,15, 15,15, 15,5}),
            ints({4, 6})
        })[0].ai;
        bool has_6_to_9 = false, bad_4_or_5 = false;
        for (int idx : ec) {
            if (idx == 4 || idx == 5) bad_4_or_5 = true;
            if (idx >= 6 && idx <= 9) has_6_to_9 = true;
        }
        CHECK(!ec.empty() && !bad_4_or_5 && has_6_to_9, "M63 earcut_triangulate remaps indices past skipped degenerate hole");

        // Partial overlap with interp=0
        std::vector<PIXEL_RGBA> ov(64 * 16 + 64);
        for (size_t k = 0; k < ov.size(); ++k) ov[k] = {BYTE(k * 13), BYTE(k * 7), BYTE(k * 3), 255};
        std::vector<PIXEL_RGBA> ref_out(64 * 16);
        yes("resize_into", {data(ov.data()), i(64), i(16), data(ref_out.data()), i(64), i(16), i(0)});
        yes("resize_into", {data(ov.data()), i(64), i(16), data(ov.data() + 32), i(64), i(16), i(0)});
        CHECK(std::memcmp(ref_out.data(), ov.data() + 32, ref_out.size() * sizeof(PIXEL_RGBA)) == 0,
              "M63 resize_into interp=0 handles partial overlap cleanly");

        // Vertical-first extreme aspect ratio 1x256 -> 256x1
        std::vector<PIXEL_RGBA> strip_v(256, {10, 180, 90, 255}), strip_h(256, {0, 0, 0, 0});
        yes("resize_into", {data(strip_v.data()), i(1), i(256), data(strip_h.data()), i(256), i(1), i(2)});
        CHECK(strip_h[128].g == 180 && strip_h[128].a == 255, "M63 resize_into 1x256 -> 256x1 vertical-first");

        // Puppet deform alpha=4 at >100px distance must still deform smoothly
        std::vector<PIXEL_RGBA> pup(160 * 160, {0, 0, 0, 255});
        pup[140 * 160 + 140] = {255, 255, 255, 255};
        yes("puppet_deform", {data(pup.data()), i(160), i(160),
                              a({10,10, 20,10, 10,20}), a({15,10, 25,10, 15,20}), i(1), i(2), d(4.0)});
        CHECK(pup[140 * 160 + 145].r > 200, "M63 puppet_deform affine alpha=4 stays active at >100px distance");

        // Pixel sort at 37 deg preserves exact pixel channel sums (lossless bijection)
        std::vector<PIXEL_RGBA> ps_img(64 * 64);
        uint64_t sum_before = 0, sum_after = 0;
        for (size_t k = 0; k < ps_img.size(); ++k) {
            ps_img[k] = {BYTE((k * 37) & 255), BYTE((k * 73) & 255), BYTE((k * 19) & 255), 255};
            sum_before += ps_img[k].r + ps_img[k].g + ps_img[k].b;
        }
        yes("pixel_sort", {data(ps_img.data()), i(64), i(64), i(0), d(37.0), d(0.1), d(0.9), b(false)});
        for (const auto& px : ps_img) sum_after += px.r + px.g + px.b;
        CHECK(sum_before == sum_after, "M63 pixel_sort 37 deg preserves exact lossless pixel partition");
    }

    // M64: Noise/Math/Typo — OpenSimplex2S C1 continuity + SSE2/AVX2 parity, OneEuro/Kalman recovery, multi-island font_outline, MSDF smooth O, FR/Hilbert extremes
    {
        // Check C0/C1 continuity of simplex2s_2d across skewed lattice boundary xs=0, ys=0.5
        constexpr double UNSKEW = 0.211324865405187;
        auto unskew_xy = [&](double xs, double ys) -> std::pair<double, double> {
            double t = (xs + ys) * UNSKEW;
            return {xs - t, ys - t};
        };
        auto [xL, yL] = unskew_xy(-1e-4, 0.5);
        auto [xR, yR] = unskew_xy(+1e-4, 0.5);
        auto nL = run("simplex2s_2d", {d(xL), d(yL), i(13)});
        auto nR = run("simplex2s_2d", {d(xR), d(yR), i(13)});
        CHECK(std::abs(nL[0].d - nR[0].d) < 5e-3 && std::abs(nL[1].d - nR[1].d) < 2e-2 && std::abs(nL[2].d - nR[2].d) < 2e-2,
              "M64 simplex2s_2d C0/C1 continuous across skewed cell boundary");
        // Verify AVX2 batch matches scalar at the same points
        auto nb = run("simplex2s_2d_batch", {a({xL, xR, 0.1, 0.9, 1.2, -0.3, 2.5, -1.7}),
                                             a({yL, yR, 0.9, 0.1, 0.4,  0.8, 1.1, -0.2}), i(13)});
        CHECK(std::abs(nb[0].ad[0] - nL[0].d) < 1e-5 && std::abs(nb[0].ad[1] - nR[0].d) < 1e-5,
              "M64 simplex2s_2d_batch AVX2 parity with updated 5th-vertex offsets");

        // OneEuro & Kalman recover from extreme 1e305 input without permanent NaN
        auto oe = run("one_euro_create")[0];
        run("one_euro_step", {oe, d(0.0), d(1.0 / 60.0)});
        run("one_euro_step", {oe, d(1e305), d(1e-6)});
        run("one_euro_step", {oe, d(-1e305), d(1e-6)});
        auto oe_rec = run("one_euro_step", {oe, d(1.0), d(1.0 / 60.0)});
        CHECK(std::isfinite(oe_rec[0].d), "M64 one_euro recovers cleanly from extreme input");
        release(oe);

        auto kf = run("kalman_create")[0];
        run("kalman_update", {kf, d(-1e308), d(1.0 / 60.0)});
        run("kalman_update", {kf, d(1e308), d(1.0 / 60.0)});
        auto kf_rec = run("kalman_update", {kf, d(1.0), d(1.0 / 60.0)});
        CHECK(std::isfinite(kf_rec[0].d) && std::isfinite(kf_rec[1].d), "M64 kalman recovers cleanly from extreme input");
        release(kf);

        // Multi-island glyph 'i' (2 disjoint outer contours) must triangulate both contours
        auto oi = run("font_outline", {str("Arial"), i('i')});
        CHECK(oi.size() == 3 && oi[2].i >= 2 && oi[1].ai.size() >= 6, "M64 font_outline triangulates multi-island 'i'");

        // Smooth contour glyph 'O' MSDF must populate blue channel (not all 0/255)
        std::vector<PIXEL_RGBA> msdf_o(32 * 32);
        yes("font_msdf_generate", {str("Arial"), i('O'), data(msdf_o.data()), i(32), i(32), d(4.0)});
        bool has_mid_blue = false;
        for (const auto& px : msdf_o) if (px.b > 10 && px.b < 245) { has_mid_blue = true; break; }
        CHECK(has_mid_blue, "M64 font_msdf_generate populates smooth blue channel on 'O'");

        // Extreme coordinates in layout_graph_fr & morph_hilbert_match stay finite
        run("layout_graph_fr", {a({0.0, 0.0, 1e160, 0.0}), ints({0, 1}), d(400.0), d(400.0), i(5)});
        run("morph_hilbert_match", {a({-1e308, 0.0, 0.0, 1e308, 0.0, 0.0}), a({0.0, 0.0, 0.0, 1.0, 0.0, 0.0})});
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
