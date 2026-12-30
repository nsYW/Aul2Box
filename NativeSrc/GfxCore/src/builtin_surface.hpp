// Extra numeric forms of prepare_builtin. Keep all validation before queueing,
// so malformed, unknown and older three-number calls never write the object.
static bool prepare_surface(GpuCommand& cmd,SCRIPT_MODULE_PARAM* p) {
    const int count=p->get_param_num();
    if ((count!=4 && count!=5 && count!=7) || !p->get_param_double) return false;
    double args[7]{};
    for (int i=0;i<count;++i) {
        if (Args::typed(p) && p->get_param_type(i)!=PARAM_TYPE::NUMBER) return false;
        args[i]=p->get_param_double(i);
        if (!std::isfinite(args[i])) return false;
    }
    if (args[0]==21 && count==4) {
        if (g_host_version.load(std::memory_order_relaxed)<2011500 ||
            args[1]<40 || args[1]>2000 || std::abs(args[2])>2000 || std::abs(args[3])>2000 ||
            std::trunc(args[2])!=args[2] || std::trunc(args[3])!=args[3]) return false;
        cmd.op=GpuOp::RadialBlur;
        cmd.radial_centipercent=int16_t(std::round(std::min(args[1],80.)*100.));
        cmd.shift_x=float(args[2]);
        cmd.shift_y=float(args[3]);
        return true;
    }
    if ((args[0]==30 || args[0]==31 || args[0]==32) && count==5) {
        if (g_host_version.load(std::memory_order_relaxed)<2011500) return false;
        for (int i=1;i<=4;++i)
            if (args[i]<0 || args[i]>4000 || args[i]!=std::trunc(args[i])) return false;
        const double sign=args[0]==31 ? -1. : 1.;
        cmd.op=GpuOp::Canvas;
        cmd.extend_edges=args[0]==32;
        cmd.border_x=int16_t(sign*args[1]);
        cmd.border_y=int16_t(sign*args[2]);
        cmd.border_right=int16_t(sign*args[3]);
        cmd.border_bottom=int16_t(sign*args[4]);
        return true;
    }
    if (args[0]==36 && count==4) {
        if (g_host_version.load(std::memory_order_relaxed)<2011500 || args[1]!=50 ||
            args[2]<0 || args[2]>100 || std::abs(args[3])>1000) return false;
        cmd.op=GpuOp::Geometry;
        cmd.border_x=int16_t(args[0]);
        cmd.shift_x=float(args[2]);
        cmd.shift_y=float(args[3]);
        return true;
    }
    if ((args[0]==34 || args[0]==35) && count==4) {
        if (g_host_version.load(std::memory_order_relaxed)<2011500 ||
            args[1]<768 || args[1]>1000 || args[2]<1 || args[2]>400 ||
            args[3]<0 || args[3]>100) return false;
        cmd.op=GpuOp::Geometry;
        cmd.border_x=int16_t(args[0]);
        cmd.border_y=int16_t(std::round(args[1]));
        cmd.border_right=int16_t(std::round(args[2]));
        cmd.border_bottom=int16_t(std::round(args[3]*100.));
        return true;
    }
    // 37/38 are the suite's seeded wave, not the host's hidden random
    // state. Keep 34/35 available for callers requiring the host profile.
    const bool seeded=(args[0]==37 || args[0]==38);
    if ((args[0]==25 || args[0]==27 || seeded) && count==5) {
        if (g_host_version.load(std::memory_order_relaxed)<2011500 ||
            args[1]<0 || args[1]>1000 || args[2]<1 || args[2]>400 ||
            args[3]<0 || args[3]>100 || args[4]<0 || args[4]>1e6) return false;
        cmd.op=GpuOp::Geometry;
        cmd.border_x=int16_t(seeded ? (args[0]==37 ? 25 : 27) : args[0]);
        cmd.shift_pair=seeded ? 1 : 0;
        cmd.border_y=int16_t(std::round(args[1]));
        cmd.shift_x=float(std::round(args[2]));
        cmd.shift_y=float(std::fmod(args[4]*(std::round(args[3]*100.)*.01),1.));
        return true;
    }
    if (args[0]==33 && count==5) {
        if (g_host_version.load(std::memory_order_relaxed)<2011500 ||
            args[1]<0 || args[1]>500 || args[2]<0 || args[2]>800 ||
            args[3]<0 || args[3]>100 || (args[4]!=0 && args[4]!=1)) return false;
        const double strength=std::round(args[1]*10.)*.1;
        cmd.op=GpuOp::Geometry;
        cmd.border_x=33;
        cmd.border_y=int16_t(std::max(10.,std::round(args[2])));
        cmd.shift_x=float((strength+2.*std::max(strength-100.,0.))*.0125);
        cmd.shift_y=float(std::round(args[3]*10.)*.001);
        cmd.shift_pair=uint8_t(args[4]);
        return true;
    }
    auto pass=std::make_shared<ScriptShader>();
    if (args[0]==2 && count==4) {
        if (args[1]<0 || args[1]>0xffffff || std::trunc(args[1])!=args[1] ||
            (args[2]!=0 && args[2]!=1) || args[3]<0 || args[3]>100) return false;
        pass->index=shader_index("aul2_builtin_color",false);
        const unsigned c=unsigned(args[1]);
        pass->constants={float((c>>16)&255)/255.f,float((c>>8)&255)/255.f,
                         float(c&255)/255.f,float(args[2]),float(1.-std::round(args[3]*10.)*.001)};
    } else if (args[0]==26 && count==7) {
        if (args[1]<1 || args[1]>1000 || args[2]<0 || args[2]>400 ||
            std::abs(args[3])>100 || std::abs(args[4])>16384 || std::abs(args[5])>16384 ||
            args[6]<0 || args[6]>1e6) return false;
        pass->index=shader_index("aul2_builtin_ripple",false);
        pass->sampler=1; // bilinear with transparent border
        const float span=float(std::round(args[1]*10.)*.1);
        pass->constants={float(std::round(args[4]*10.)*.1),float(std::round(args[5]*10.)*.1),
            span,float(std::round(args[2]*10.)*.1),float(std::round(args[3]*10.)*.1*args[6])};
    } else if (args[0]==23 && count==5) {
        // -1 denotes a transparent stop, i.e. leave the source color intact.
        if (std::abs(args[3])>16384 || args[4]<0 || args[4]>2000 ||
            (args[1]==-1 && args[2]==-1)) return false;
        pass->index=shader_index("aul2_builtin_gradient",false);
        for (int j=1;j<=2;++j) {
            if (args[j]<-1 || args[j]>0xffffff || std::trunc(args[j])!=args[j]) return false;
            const unsigned c=args[j]<0 ? 0 : unsigned(args[j]);
            pass->constants.insert(pass->constants.end(),{
                float((c>>16)&255)/255.f,float((c>>8)&255)/255.f,float(c&255)/255.f,
                args[j]<0 ? 0.f : 1.f});
        }
        pass->constants.push_back(float(std::round(args[3]*10.)*.1));
        pass->constants.push_back(float(1.+std::round(args[4])));
    } else if (args[0]==24 && count==4) {
        if (args[1]<0 || args[1]>400 || std::abs(args[2])>360 || args[3]<0 || args[3]>1)
            return false;
        pass->index=shader_index("aul2_builtin_bevel",false);
        const float angle=float(std::round(args[2]*100.)*.01*quads::radians);
        const float width=float(std::round(args[1]));
        pass->constants={-std::sin(angle),std::cos(angle),width,
            float(std::round(args[3]*100.)*.005)/std::max(1.f,width)};
    } else return false;
    if (pass->index<0) return false;
    pass->dest=L"object";
    pass->sources={L"object"};
    cmd.op=GpuOp::ScriptShader;
    cmd.shader=std::move(pass);
    return true;
}
