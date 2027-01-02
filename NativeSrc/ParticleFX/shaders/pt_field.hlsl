#include "vol_common.hlsli"

// Same packing as ParticleField. Positions are in object pixels, positive Y down.
cbuffer Field : register(b0) {
    uint count, seed, sourceMode, sprite;
    float2 canvas; float clockSec, lifetime;
    float rate, stagger, batch, radius;
    float speed, accel, direction, spread;
    float jitterSpeed, jitterLife, jitterSize, jitterAlpha;
    float jitterRot, jitterGravity, jitterWind, opacity;
    float wind, gravity, drag, vortex;
    float turbulence, frequency, attraction, depthRange;
    float2 origin, target;
    float diameter, endSize, fadeIn, fadeOut;
    float3 colorA; float gain;
    float3 colorB; float motion;
    float threshold, lumaZ, lineWidth, lineAlpha;
    float reach, faceAlpha, specular, rotation;
    uint cols, rows, sorted, passId;
    uint points, graph, sampling, sampleColumns;
    float2 sampleScale; float lumaSize; uint binaryAlpha;
    uint depthMode, depthSource, reflectionMode, collisionSteps;
    float planeDepth, unitsPerPixel, depthBias, softness;
    float reflectivity, roughness, envYaw, maxMip;
    float4 basisX, basisY, basisZ;
    float focalPx, lightGain, radiusPx, restitution;
    float friction, stepSec, focusZ, lensBlur;
    uint hashMask, iteration, envSource, collisionTick;
    uint lifeCurve, materialMode; float sampleTint, metallic;
    float3 colorMid; float middleSize;
    float reflectionFocalPx, historyDt, historyDrag; uint historyAction;
    uint gridFlags; float gridProgress, gridLineY, gridDiagonal;
    uint childMotion, extraMotion; float childAmplitude, childFrequency;
    float2 srcSize; uint useLifeLut; uint influence;
    float4 effA, effB, effExtent, effShift;
    float4 effResponse, effWave, effNoiseParams, effWorld;
    uint pairMode; float pairRange, pairPull, pairPush;
    float netFeather, netGuard; float2 netOrigin;
    float2 netInvRadius; float depthNear, depthFar;
};

cbuffer FieldLifeLut : register(b2) {
    float4 lifeRgbSize[65];
    float4 lifeAlphaSpeed[65];
};

Texture2D image : register(t0);
Texture2D<float> depthImage : register(t1);
TextureCube<float4> envCube : register(t2);
TextureCube<float4> irradianceCube : register(t3);
Texture2D<float2> brdfLut : register(t4);
SamplerState linearSampler : register(s0);
SamplerState panoramaSampler : register(s1);
RWStructuredBuffer<GpuParticle> particles : register(u0);
RWStructuredBuffer<SortEntry> keys : register(u1);
RWStructuredBuffer<uint> bins : register(u2);
struct Contact { float3 shift; float3 dv; };
RWStructuredBuffer<Contact> history : register(u5);
StructuredBuffer<Contact> retiringHistory : register(t5);

float2 turn(float2 p, float a) {
    float s,c; sincos(a,s,c);
    return float2(p.x*c-p.y*s,p.x*s+p.y*c);
}

uint mixBits(uint x) {
    x ^= x>>16; x *= 0x7feb352du; x ^= x>>15; x *= 0x846ca68bu;
    return x^(x>>16);
}
float random01(uint x) { return float(mixBits(x)>>8) * (1.0/16777216.0); }

// Keep the angular increment precise even at the millionth sample.
float goldenAngle(uint k, uint phase) {
    return float((k*0x61c88647u+phase)>>8)*(SV_TWO_PI/16777216.0);
}

void finishParticle(uint id,GpuParticle pt) {
    float3 pos=pt.pos;
    if (lensBlur>0) {
        float blur=lensBlur*saturate(abs(pos.z-focusZ)/max(1,focalPx*.35));
        float area=pt.size*pt.size;
        pt.size=sqrt(area+4*blur*blur);
        pt.alpha_wt*=area/max(pt.size*pt.size,1e-6);
    }
    particles[id]=pt;
    if (sorted!=0) {
        SortEntry se;
        se.idx=id;
        // Use all 16 radix bits around the emitter. Quantizing focalPx+z
        // by its high float bits merged layers many pixels apart at 4K.
        float extent=.5*depthRange+(sourceMode==3 ? radius : 0)+(sourceMode==0 ? .5*abs(lumaZ) : 0)
            +(childMotion==6 ? (180+childAmplitude*3.5)*.45 : 0)
            +(childMotion==12 ? (260+childAmplitude*4) : 0)
            +(extraMotion==4 ? 80.0 : 0);
        float z=pos.z/(max(1,extent)+abs(pos.z));
        se.key=(uint)round(saturate(.5-.5*z)*65535);
        keys[id]=se;
    }
    if (graph!=0 && pt.alpha_wt>0 && all(pos.xy>=0) && all(pos.xy<canvas)) {
        float2 grid=pos.xy*float2(cols,rows)/canvas;
        uint2 cell=min((uint2)grid,uint2(cols-1,rows-1));
        float2 delta=frac(grid)-.5;
        // 12-bit rank + 20-bit particle id. Unique tie-break independent of scheduling.
        uint rank=(uint)round(8188*dot(delta,delta));
        // Keep the runner-up too. Displaced minima and losing candidates are
        // precisely the set of non-winners, independent of thread scheduling.
        uint key=(rank<<20)|id, slot=cell.y*cols+cell.x, prev;
        InterlockedMin(bins[slot],key,prev);
        uint other=max(prev,key);
        if (other!=0xffffffffu && prev!=key)
            InterlockedMin(bins[slot+cols*rows],other);
    }
}

// Exact integral of the collision velocity under linear damping. Use a
// series near zero to avoid cancellation in (1 - exp(-k dt)) / k.
float contactTravel(float dt,float decay) {
    float k=motion*(drag+attraction);
    float x=k*dt;
    if (x<.05) return dt*(1+x*(-.5+x*(1.0/6.0+x*(-1.0/24.0+x/120.0))));
    return (1-decay)/max(k,1e-8);
}

// Child motion operates on the emitted point before projection, contact solving
// and graph binning. The graph and sprite therefore share one animated position.
void animatePoint(uint id, float4 rnd, float age, float life, float u,
                  inout float2 p, inout float z, inout float alpha,
                  inout float sizeFactor, inout float roll) {
    float a=childAmplitude, w=childFrequency;
    float t=clockSec*w;
    float e=smoothstep(0,max(.12,min(life*.65,2.2/w)),age);
    float k=1-e;
    float i=float(id+1);
    if (childMotion==1)
        p+=.25*a*float2(sin(t*9+i*3.7),cos(t*8.3+i*5.1));
    else if (childMotion==2)
        alpha*=saturate(.45+.55*sin((t+rnd.x)*SV_TWO_PI));
    else if (childMotion==3) {
        float bounce=abs(sin((t+rnd.y)*SV_PI));
        p.y-=bounce*a*.55;
        sizeFactor*=.85+.3*bounce;
    } else if (childMotion==4)
        roll+=sin((t+rnd.z)*SV_TWO_PI)*radians(a*.6);
    else if (childMotion==5) {
        uint edge=(id+1u)&3u;
        float2 delta=(canvas*.58+a*2.5)*k*k*((edge&1u)==0 ? -1.0 : 1.0);
        p+=edge<2u ? float2(delta.x,0) : float2(0,delta.y);
    } else if (childMotion==6) {
        float d=(180+a*3.5)*k*k;
        p+=turn(float2(d,0),rnd.x*SV_TWO_PI);
        z+=(rnd.y-.5)*d*.9;
    } else if (childMotion==7) {
        sizeFactor*=max(.01,e+sin(e*SV_PI)*(.2+a*.006));
        alpha*=saturate(e*2.2);
    } else if (childMotion==8) {
        p.y-=(180+a*3.5)*k*k;
        roll+=(rnd.x-.5)*.8*k;
    } else if (childMotion==9) {
        float bounce=abs(sin(k*SV_PI*2.5))*k;
        p.y-=bounce*(140+a*2.5);
        sizeFactor*=.85+.25*(1-bounce);
    } else if (childMotion==10) {
        p*=.15+.85*e; z*=.15+.85*e;
        sizeFactor*=max(.05,e*(1+a*.004*k));
    } else if (childMotion==12) {
        z+=(260+a*4)*k*k;
        sizeFactor*=.35+.65*e;
        alpha*=e;
    } else if (childMotion==13)
        p+=turn(float2(sin((age*w+2*rnd.x)*SV_PI)*(a*1.4),0),rnd.w*SV_TWO_PI);
    else if (childMotion==15 && e<.999)
        alpha*=lerp(sin(age*w*9.5+rnd.x*17)>=-.15 ? 1.0 : .12,1.0,e*.35);
    float phase=age*SV_TWO_PI;
    if (extraMotion==1) p+=turn(float2(32,0),phase);
    else if (extraMotion==2) sizeFactor*=1+.35*sin(phase);
    else if (extraMotion==3) roll+=radians(45.0)*sin(phase);
    else if (extraMotion==4) {
        float d=20+60*u;
        p+=float2(d*cos(phase),-120*u); z+=d*sin(phase);
    }
}

// Use the same 16 gradient directions and integer hash as B.simplex3.
float effNoiseCorner(int3 cell, float3 v) {
    uint code=asuint(cell.x)*374761393u+asuint(cell.y)*668265263u+asuint(cell.z)*2147483647u;
    code=((code^(code>>16))*1274126177u>>16)&15u;
    float a=(code&1u)!=0u ? -1.0 : 1.0;
    float b=(code&2u)!=0u ? -1.0 : 1.0;
    float g=code<4u ? a*v.x+b*v.y : (code<8u ? a*v.x+b*v.z : a*v.y+b*v.z);
    g=code<12u ? g*.70710678 : (a*b*v.x+b*v.y+a*v.z)*.57735027;
    float t=max(0.0,.5-dot(v,v));
    return g*t*t*t*t;
}
float effNoise(float3 q) {
    int3 c=(int3)floor(q+dot(q,float3(1,1,1))/3.0);
    float3 v=q-(float3)c+float(c.x+c.y+c.z)/6.0;
    int3 first,second;
    if (v.x>=v.y) {
        first=v.x>=v.z ? int3(1,0,0) : int3(0,0,1);
        second=v.y>=v.z ? int3(1,1,0) : int3(1,0,1);
    } else {
        first=v.y>=v.z ? int3(0,1,0) : int3(0,0,1);
        second=v.x>=v.z ? int3(1,1,0) : int3(0,1,1);
    }
    return 105.0*(effNoiseCorner(c,v)+effNoiseCorner(c+first,v-first+1.0/6.0)
        +effNoiseCorner(c+second,v-second+1.0/3.0)+effNoiseCorner(c+1,v-.5));
}
float3 effUnit(float3 v) {
    float d2=dot(v,v);
    return d2>1e-8 ? v*rsqrt(max(d2,1e-8)) : float3(0,-1,0);
}
// Runs before perspective projection. All particles, including those outside
// the camera, sample the same field as the text and delay consumers.
void applyEffector(uint id,float age,inout float2 xyPos,inout float zPos,
                   inout float sizeFactor,inout float alpha) {
    float3 pt=float3(xyPos,zPos), v=pt-effA.xyz;
    float3 normal=effUnit(v);
    float rad=effA.w, feather=effB.w, t=clockSec+effNoiseParams.w;
    float dist=length(v);
    float u=1.0-smoothstep(rad-feather,rad,dist);
    uint flags=(uint)effWorld.w;
    if (influence==1u) {
        if (effWave.x>.01) u*=.5+.5*cos(SV_TWO_PI*effWave.x*dist/rad-effWave.y*t);
    } else if (influence==2u) {
        float3 ab=effB.xyz-effA.xyz;
        float lenSq=dot(ab,ab);
        if (effResponse.w>2.5) {
            normal=lenSq>1e-10 ? ab*rsqrt(max(lenSq,1e-10)) : float3(1,0,0);
            dist=max(0.0,-dot(v,normal));
        } else if (effResponse.w>.5 && lenSq>1e-5) {
            float k=dot(ab,v)/lenSq;
            v-=ab*(effResponse.w>1.5 ? saturate(k) : k);
            normal=effUnit(v);
            dist=length(v);
        }
        u=1.0-smoothstep(rad-feather,rad,dist);
        if ((flags&1u)!=0u) u=1-u;
    } else if (influence==3u) {
        float3 q=(pt+effWorld.xyz)*effNoiseParams.x+float3(t*effNoiseParams.y,0,effNoiseParams.z*.13);
        u=.5+.5*effNoise(q);
        normal=effUnit(effShift.xyz);
    } else if (influence==4u) {
        float angle=degrees(atan2(v.y,dot(v.xy,v.xy)==0 ? 1e-6 : v.x))+90;
        float d=abs(frac((angle-effWave.z)/360+.5)-.5)*360;
        if ((flags&2u)!=0u) d=min(d,180-d);
        u=1.0-smoothstep(0.0,effWave.w,d);
        normal=float3(cos(radians(effWave.z-90)),sin(radians(effWave.z-90)),0);
    } else if (influence==5u) {
        u=1.0-smoothstep(0.0,rad,length(v.xy));
        normal=effUnit(float3(v.xy,0));
    } else {
        float3 sg=step(0.0,v)*2-1;
        float rho=length(v.xy);
        float2 dir=rho>1e-6 ? v.xy/max(rho,1e-6) : float2(1,0);
        if (influence==6u) {
            float3 d=abs(v)-effExtent.xyz;
            float edge=max(d.x,max(d.y,d.z));
            dist=length(max(d,0.0))+min(edge,0.0);
            normal=edge>0 ? effUnit(max(d,0.0)*sg) : (edge==d.x ? float3(sg.x,0,0) :
                (edge==d.y ? float3(0,sg.y,0) : float3(0,0,sg.z)));
        } else if (influence==7u) {
            float2 d=float2(rho-rad,abs(v.z)-effExtent.z);
            float edge=max(d.x,d.y);
            dist=length(max(d,0.0))+min(edge,0.0);
            normal=edge>0 ? effUnit(float3(dir*max(d.x,0),sg.z*max(d.y,0))) :
                (d.x>=d.y ? float3(dir,0) : float3(0,0,sg.z));
        } else {
            float3 a=float3(dir*(rho-rad),v.z);
            float magnitude=length(a);
            dist=magnitude-effExtent.w;
            normal=magnitude>1e-6 ? a/max(magnitude,1e-6) : float3(dir,0);
        }
        u=smoothstep(0.0,feather,-dist);
        if ((flags&1u)!=0u) u=1-u;
    }
    float weight=clamp(u*effShift.w,-1.0,1.0)*effResponse.z;
    if (abs(weight)<=1e-5) return;
    float3 phase=float3(1,1.31,1.73)*((id+1)*.137*SV_TWO_PI)+age*2.1*float3(1,1.13,-.87);
    float3 osc=pt.yzx*.014+phase;
    float3 jitter=float3(sin(osc.x),cos(osc.y),sin(osc.z));
    float3 offset=(normal*88+jitter*34+effShift.xyz)*weight;
    xyPos+=offset.xy;
    zPos+=offset.z;
    sizeFactor*=max(.05,1+weight*effResponse.x);
    alpha*=saturate(1+weight*effResponse.y);
}

[numthreads(256,1,1)]
void field_cs(uint id : SV_DispatchThreadID) {
    if (id>=count) return;
    uint key=mixBits(id^mixBits(seed));
    float4 r=float4(random01(key),random01(key+1),random01(key+2),random01(key+3));
    float4 j=float4(random01(key+4),random01(key+5),random01(key+6),random01(key+7));
    float life=lifetime*max(0.05,1-jitterLife*j.x);
    float age;
    if (rate>0) {
        float cycle=float(count)/rate;
        // Complete fades and color changes before a saturated pool recycles this slot.
        life=min(life,cycle);
        float birth=floor(float(id)/batch)*batch/rate;
        float t=clockSec-birth;
        // Offset within a slot's current emission cycle without subtracting
        // the birth time from a large timestamp before division.
        float phase=fmod(clockSec,cycle)-birth;
        age=t<0 ? -1 : (phase<0 ? phase+cycle : phase);
    } else {
        float t=clockSec-stagger*(floor(float(id)/batch)*batch/float(count));
        age=t<0 ? -1 : t;
    }
    float u=saturate(age/life);
    float alpha=(age>=0 && age<life) ? opacity*(1-jitterAlpha*j.y) : 0;
    float4 lifeStyle;
    float cumSpeedFrac=u, velocityScale=1, extraRoll=0;
    [branch] if (useLifeLut!=0) {
        float fp=u*64.0;
        uint i0=min((uint)fp,63u);
        float fr=fp-(float)i0;
        lifeStyle=lerp(lifeRgbSize[i0],lifeRgbSize[i0+1],fr);
        float4 asVal=lerp(lifeAlphaSpeed[i0],lifeAlphaSpeed[i0+1],fr);
        alpha*=saturate(asVal.x);
        velocityScale=asVal.y;
        cumSpeedFrac=asVal.z;
        extraRoll=asVal.w*life;
    } else {
        if (fadeIn>0) alpha*=smoothstep(0,fadeIn,u);
        if (fadeOut>0) alpha*=1-smoothstep(1-fadeOut,1,u);
        float4 startKey=float4(colorA,1), endKey=float4(colorB,endSize);
        float phase=u;
        if (lifeCurve>=2) {
            float4 midpoint=float4(colorMid,middleSize);
            if (u<.5) endKey=midpoint;
            else startKey=midpoint;
            phase=2*u-(u>=.5 ? 1 : 0);
        }
        if ((lifeCurve&1u)!=0) phase=phase*phase*(3-2*phase);
        lifeStyle=lerp(startKey,endKey,phase);
    }
    float3 rgb=lifeStyle.rgb;
    float3 pos=float3(0,0,(r.z-.5)*depthRange);
    float2 xy=2*r.xy-1;
    float f=(id+.5)/count;
    float sizeFactor=1;
    if (sourceMode==0) {
        float2 sampleCanvas=all(srcSize>0) ? srcSize : canvas;
        float2 uv=r.xy;
        if (sampling!=2) {
            uint nx=sampleColumns!=0 ? min(sampleColumns,count) :
                     clamp((uint)round(sqrt(count*sampleCanvas.x/max(sampleCanvas.y,1.0))),1u,count);
            uint col=id%nx;
            uint ny=(count-1-col)/nx+1;
            // Permute births within each column so a partial burst spans the image.
            uint row=(id/nx+mixBits(col^seed)%ny)%ny;
            uv=(float2(col,row)+(sampling==1 ? r.xy : .5))/float2(nx,ny);
        }
        float4 sampleColor=image.SampleLevel(linearSampler,uv,0);
        rgb=clamp(sampleColor.rgb/max(sampleColor.a,1e-5),0,64);
        float y=dot(rgb,float3(.2126,.7152,.0722));
        rgb=lerp(rgb,lifeStyle.rgb,sampleTint);
        float coverage=binaryAlpha!=0 ? step(.5,sampleColor.a) : saturate(sampleColor.a);
        alpha*=y>=threshold ? coverage : 0;
        sizeFactor=1+lumaSize*(2*saturate(y)-1);
        pos.xy=(uv-.5)*sampleCanvas*sampleScale;
        pos.z+=(y-.5)*lumaZ;
    } else if (sourceMode==2) pos.xy=xy*radius;
    else if (sourceMode==3) {
        float z=f*2-1;
        pos+=radius*float3(turn(float2(sqrt(saturate(1-z*z)),0),goldenAngle(id,0)),z);
    } else if (sourceMode==4) pos.xy=turn(float2(radius,0),SV_TWO_PI*f);
    else if (sourceMode==5) pos.x=(2*f-1)*radius;
    else if (sourceMode==6) pos.xy=xy*.5*canvas;
    else if (sourceMode==7) pos.xy=turn(float2(radius*sqrt(f),0),f*SV_TWO_PI*4);

    float2 dir=turn(float2(1,0),direction+spread*(r.w-.5));
    float2 v0=dir*speed*(1+jitterSpeed*(2*j.z-1));
    float2 a=dir*accel+float2(wind*(1+jitterWind*xy.x),gravity*(1+jitterGravity*xy.y));
    float t=(useLifeLut!=0 ? (age>=0 ? life*cumSpeedFrac : 0) : max(age,0))*motion;
    // Exact linear drag with a series at the removable singularity.
    float dt=drag*t;
    float h=dt<.01 ? t*(1-dt*(.5-dt/6)) : (1-exp(-dt))/max(drag,1e-6);
    float g=dt<.01 ? t*t*(.5-dt*(1.0/6-dt/24)) : (t-h)/max(drag,1e-6);
    float2 p=pos.xy+v0*h+a*g;
    float2 vel=v0*(1-drag*h)+a*h;
    if (turbulence>0) {
        // Cross-coupled waves give a spatially coherent, divergence-free displacement.
        float2 q=pos.yx*(frequency*.006)+float2(.035,-.021)*seed;
        float2 omega=float2(1.8,-1.4)*frequency;
        p+=turbulence*(sin(q+omega*t)-sin(q));
        vel+=turbulence*omega*cos(q+omega*t);
    }
    p=turn(p,vortex*t);
    vel=turn(vel,vortex*t)+vortex*float2(-p.y,p.x);
    float2 rel=origin+p-target;
    float decay=exp(-attraction*t);
    p=target+rel*decay;
    vel=(vel-rel*attraction)*decay;
    // Position uses integrated travel time. Use its derivative for the
    // instantaneous velocity used by collision residuals and motion streaks.
    vel*=velocityScale;
    float roll=rotation*max(age,0)+jitterRot*r.z*SV_TWO_PI+extraRoll;
    [branch] if ((childMotion|extraMotion)!=0 && age>=0 && age<life)
        animatePoint(id,r,age,life,u,p,pos.z,alpha,sizeFactor,roll);
    [branch] if (influence!=0 && age>=0 && age<life && alpha>0)
        applyEffector(id,age,p,pos.z,sizeFactor,alpha);
    float focal=focalPx;
    float scale=focal/max(focal+pos.z,.1*focal);
    pos.xy=p*scale+.5*canvas;
    alpha*=smoothstep(.1*focal,.25*focal,focal+pos.z);
    GpuParticle pt=(GpuParticle)0;
    pt.pos=pos; pt.vel=float3(vel*scale*motion,0);
    pt.life=life; pt.age=age;
    pt.color_rgb=rgb*gain;
    pt.size=diameter*sizeFactor*lifeStyle.w*max(0,1+jitterSize*(2*j.w-1))*scale;
    pt.col_seed=roll;
    pt.alpha_wt=saturate(alpha);
    if (collisionSteps!=0) {
        // Integrate only the collision residual. The emitter, force field and
        // source samples remain at their analytic values even after a seek.
        Contact old=(Contact)0;
        if (historyAction!=0 && age>=historyDt && age<life && pt.alpha_wt>0) {
            // A checkpoint rotates buffers. The previous residual is the
            // immutable input and this dispatch fills the new live buffer.
            if (historyAction==4) old=retiringHistory[id];
            else old=history[id];
            if (historyAction==3) {
                // Blend only the preview, never feed it back into either solver.
                // The grid pass is separate, so its progress slot is free here.
                Contact before=retiringHistory[id];
                old.shift=lerp(before.shift,old.shift,gridProgress);
                old.dv=lerp(before.dv,old.dv,gridProgress);
            }
        }
        pt.pos+=old.shift;
        if (historyAction==2 || historyAction==3) {
            pt.pos+=old.dv*contactTravel(historyDt,historyDrag);
            pt.vel+=old.dv*historyDrag;
            finishParticle(id,pt);
            return;
        }
        pt.vel+=old.dv;
        pt.pos-=float3(vel*scale*motion,0)*min(max(age,0),historyDt);
        history[id]=old;
        particles[id]=pt;
        return;
    }
    finishParticle(id,pt);
}

StructuredBuffer<GpuParticle> stream : register(t0);
StructuredBuffer<SortEntry> order : register(t1);
StructuredBuffer<uint> cells : register(t2);

// Distance alone cannot hide a link that loses its endpoint to another
// cell. Fade before crossing a cell boundary or exchanging representatives.
// No temporal cache: scrubbing and a linear render use exactly the same keys.
float cellContinuity(uint slot, uint winner, float2 pos) {
    // A regular, stationary GetColor lattice often has perfectly tied
    // distances. Its winner never changes, so keep its full support.
    if (sourceMode==0u && motion==0. && childMotion==0u && influence==0u) return 1.;
    float2 offset=abs(frac(pos*float2(cols,rows)/canvas)-.5);
    float border=1.-smoothstep(.36,.5,max(offset.x,offset.y));
    uint second=cells[slot+cols*rows];
    if (second==0xffffffffu) return border;
    float rank=float(winner>>20);
    float gap=float(second>>20)-rank;
    return border*smoothstep(0.,min(96.,max(1.,.12*rank)),gap);
}

// Minimum distance to the *primitive*, in the unit ellipse. Endpoints
// alone miss long crossing edges and faces that enclose the subject.
float segmentRadius2(float2 a, float2 b) {
    float2 d=b-a;
    float2 p=a-d*saturate(dot(a,d)/max(dot(d,d),1e-20));
    return dot(p,p);
}
float graphClearance(float2 a, float2 b, float2 c, bool face) {
    float2 center=.5*canvas+netOrigin;
    a=(a-center)*netInvRadius;
    b=(b-center)*netInvRadius;
    c=(c-center)*netInvRadius;
    float d=segmentRadius2(a,b);
    if (face) {
        float3 s=float3(a.x*b.y-a.y*b.x,b.x*c.y-b.y*c.x,c.x*a.y-c.y*a.x);
        if (all(s>0) || all(s<0)) d=0;
        else d=min(d,min(segmentRadius2(b,c),segmentRadius2(c,a)));
    }
    return 1-netGuard*(1-smoothstep(.60,1.,sqrt(d)));
}

struct FieldVertex {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float4 color : TEXCOORD1;
    float distanceZ : TEXCOORD2;
    float3 normal : TEXCOORD3;
    float lifeFraction : TEXCOORD4;
};

float materialAge(GpuParticle p) {
    float t=saturate(p.age/max(p.life,1e-6));
    return (lifeCurve&1u)!=0 ? t*t*(3-2*t) : t;
}

float4 project(float2 px,float z) {
    // A reciprocal lets D32_FLOAT retain precision far away. Rasterization
    // interpolates 1/z for sloping faces, matching a perspective mesh.
    return float4(px/canvas*float2(2,-2)+float2(-1,1),1e-4/z,1);
}

// GetColor samples both ends of each axis. Its grid has (cols+1)*(rows+1)
// vertices, independently of the dynamic field's screen-space cell bins.
struct GridVertex { float4 p:SV_Position; float4 color:COLOR0; };

float4 gridColor(uint2 id) {
    uint2 pixel=id*(uint2(canvas)-1u)/uint2(cols,rows);
    float4 s=image.Load(int3(pixel,0));
    s.rgb=clamp(s.rgb/max(s.a,1e-5),0,64);
    s.a=binaryAlpha!=0 ? step(.5,s.a) : saturate(s.a);
    return s;
}

GridVertex grid_vs(uint v:SV_VertexID,uint inst:SV_InstanceID) {
    GridVertex o=(GridVertex)0;
    o.p=float4(2,2,2,1);
    uint n=passId==0 ? 1u : (passId==1 ? 5u : 2u);
    uint cell=inst/n, side=inst%n;
    uint nx=cols+(passId==0 ? 1u : 0u);
    uint2 a=uint2(cell%nx,cell/nx);
    float2 spacing=canvas*sampleScale/float2(cols,rows);
    float2 pos=(float2(a)-.5*float2(cols,rows))*spacing;
    bool right=v==1 || v==2 || v==4;
    bool bottom=v==2 || v>=4;
    float2 corner=float2(right?1:-1,bottom?1:-1);
    if (passId==0) {
        float4 s=gridColor(a);
        if ((gridFlags&4u)==0) {
            // Match the twelve-triangle fan used by Draw(Mein).
            uint k=(v/3u+(v%3u==2u ? 1u : 0u))%12u;
            corner=v%3u==0u ? float2(0,0) : turn(float2(1,0),k*(SV_TWO_PI/12));
        }
        pos+=.5*diameter*corner;
        o.color=float4(s.rgb,1)*(s.a*opacity);
    } else if (passId==1) {
        if ((side==3 && a.x!=0) || (side==4 && a.y+1!=rows)) return o;
        bool gradient=(gridFlags&2u)!=0;
        bool odd=(a.y&1u)!=0;
        uint2 b=a+uint2(1,0), d=a+uint2(0,1), c=a+uint2(1,1);
        uint2 start=a, finish=b;
        float width=lineWidth;
        if (side==1) { start=b; finish=c; width=gridLineY; }
        if (side==2) {
            start=odd ? a : (gradient ? d : b);
            finish=odd ? c : (gradient ? b : d);
            width=gridDiagonal;
        }
        if (side==3) { finish=d; width=gridLineY; }
        if (side==4) { start=d; finish=c; }
        if (width<=0) return o;
        bool reversed=odd && side<2;
        if (reversed) { uint2 tmp=start; start=finish; finish=tmp; }
        float4 s=gridColor(start), e=gridColor(finish);
        if (s.a<=0 || e.a<=0) return o;
        float2 delta=(float2(finish)-float2(start))*spacing;
        float len=length(delta);
        if (len<1e-5) return o;
        float t=right ? gridProgress : 0;
        pos+=(float2(start)-float2(a))*spacing+delta*t+float2(-delta.y,delta.x)*(.5*corner.y*width/len);
        float4 color=gradient ? lerp(s,e,t) : float4(reversed ? e.rgb : s.rgb,s.a*e.a);
        o.color=float4(color.rgb,1)*(lineAlpha*color.a);
    } else {
        bool tri=(gridFlags&8u)!=0;
        bool alternate=tri && (a.y&1u)==0;
        float4 sa=gridColor(a), sb=gridColor(a+uint2(1,0));
        float4 sc=gridColor(a+uint2(1,1)), sd=gridColor(a+uint2(0,1));
        uint k;
        float mask;
        if (alternate) {
            k=side==0 ? (v==2 ? 3u : v) : v+1u;
            mask=sb.a*sd.a*(side==0 ? sa.a : sc.a);
        } else {
            k=side==0 || v==0 ? v : v+1u;
            mask=sa.a*sc.a*(tri ? (side==0 ? sb.a : sd.a) : sb.a*sd.a);
        }
        pos+=float2(k==1 || k==2 ? 1 : 0,k>=2 ? 1 : 0)*spacing;
        float3 rgb=k==0 ? sa.rgb : k==1 ? sb.rgb : k==2 ? sc.rgb : sd.rgb;
        o.color=float4(rgb,1)*(mask*faceAlpha);
    }
    o.p=float4(pos*float2(2,-2)/(canvas+2*origin),0,1);
    return o;
}

float4 grid_ps(GridVertex i):SV_Target { return i.color; }

float3 viewPosition(float3 p) {
    float d=max(1e-4,planeDepth+p.z*unitsPerPixel);
    return float3((p.xy-.5*canvas)*float2(1,-1)*(d/max(reflectionFocalPx,1)), -d);
}

cbuffer ParticleView : register(b1) {
    row_major float4x4 localToView, sceneProjection;
    float2 viewport; float layerAlpha, sceneFocal;
};

float unprojectScale(float z) { return max(.1,1+z/focalPx); }

float3 scenePosition(float3 p) {
    float2 xy=(p.xy-.5*canvas)*unprojectScale(p.z);
    float z=unitsPerPixel>0 ? p.z*unitsPerPixel*256 : p.z;
    float3 view=mul(float4(xy,z,1),localToView).xyz;
    if (planeDepth>0) view.z-=localToView[3].z+planeDepth;
    return view;
}

float4 sceneClip(float3 view) {
    return mul(float4(view,1),sceneProjection);
}

void buildFieldVertex(uint v, uint inst, bool scene, inout FieldVertex o) {
    o.position=float4(2,2,2,1);
    float2 uv=float2(v==1 || v==2 || v==4 ? 1 : -1,v==2 || v>=4 ? 1 : -1);
    if (passId==0) {
        uint id=inst;
        [branch] if (sorted!=0) id=order[inst].idx;
        if (id>=count) return;
        GpuParticle pt=stream[id];
        if (pt.alpha_wt<=0 || pt.size<=0) return;
        float2 local=uv*(.5*pt.size);
        if (sprite==2) {
            float speedPx=length(pt.vel.xy);
            float2 axis=speedPx>.01 ? pt.vel.xy/speedPx : float2(1,0);
            local.x+=uv.x*min(speedPx*.015,pt.size*14);
            local=axis*local.x+float2(-axis.y,axis.x)*local.y;
        } else if (sprite==3) {
            float2 sprSize=all(srcSize>0) ? srcSize : canvas;
            local.y*=sprSize.y/max(sprSize.x,1.0);
        }
        local=turn(local,pt.col_seed);
        o.lifeFraction=materialAge(pt);
        if (scene) {
            // Face the camera, without flattening the emitter or its depth.
            float3 view=scenePosition(pt.pos);
            float2 scale=float2(length(localToView[0].xyz),length(localToView[1].xyz))*unprojectScale(pt.pos.z);
            view.xy+=local*float2(scale.x,-scale.y);
            // Sphere depth in view units, separate from the projected sprite size.
            if (sprite==0 && materialMode!=0) o.normal.z=.5*pt.size*min(scale.x,scale.y);
            o.position=sceneClip(view);
            o.distanceZ=-view.z;
        } else {
            o.distanceZ=max(1e-4,planeDepth+pt.pos.z*unitsPerPixel);
            o.position=project(pt.pos.xy+local,o.distanceZ);
        }
        o.uv=sprite==0 ? turn(uv,pt.col_seed) : uv;
        o.color=float4(pt.color_rgb,pt.alpha_wt);
        return;
    }
    bool face=passId==2;
    uint cell=inst/(face?2u:3u);
    uint side=inst%(face?2u:3u);
    if ((face || side!=1) && cell%cols==cols-1) return;
    if ((face || side!=0) && cell/cols==rows-1) return;
    uint a=cell, b=cell+(side==0?1u:side==1?cols:cols+1), c=cell;
    if (face) {
        b=cell+(side==0?1u:cols+1);
        c=cell+(side==0?cols+1:cols);
    }
    uint ia=cells[a],ib=cells[b],ic=cells[c];
    if (max(ia,max(ib,ic))==0xffffffffu) return;
    GpuParticle pa=stream[ia&0xfffffu],pb=stream[ib&0xfffffu],pc=stream[ic&0xfffffu];
    float3 ab=pb.pos-pa.pos;
    float len=length(ab.xy);
    float dist=length(ab);
    if (face) dist=max(dist,max(length(pc.pos-pa.pos),length(pc.pos-pb.pos)));
    if (dist>=reach || len<.01) return;
    float coverage=1-smoothstep((1-max(.01,netFeather))*reach,reach,dist);
    [branch] if (netGuard>0) coverage*=graphClearance(pa.pos.xy,pb.pos.xy,pc.pos.xy,face);
    if (coverage<=0) return;
    float support=min(cellContinuity(a,ia,pa.pos.xy),cellContinuity(b,ib,pb.pos.xy));
    if (face) support=min(support,cellContinuity(c,ic,pc.pos.xy));
    coverage*=support;
    if (face) {
        float3 n=cross(ab,pc.pos-pa.pos);
        if (scene) {
            float3 av=scenePosition(pa.pos);
            n=cross(scenePosition(pb.pos)-av,scenePosition(pc.pos)-av);
            if (dot(n,n)<1e-18) return;
            n=normalize(n)*(dot(n,av)>0 ? -1 : 1);
        } else {
            if (abs(n.z)<.1) return;
            n*=rsqrt(max(dot(n,n),1e-8))*sign(n.z);
        }
        float shine=specular*pow(saturate(dot(n,normalize(float3(-.25,.28,1)))),18);
        float3 rgb=v==0?pa.color_rgb:v==1?pb.color_rgb:pc.color_rgb;
        float3 corner=v==0?pa.pos:v==1?pb.pos:pc.pos;
        o.normal=scene ? n : n*float3(-1,1,1);
        float lambert=.35+.65*saturate(n.z);
        if (envSource!=0 && max(reflectivity,basisX.w)>0) {
            o.lifeFraction=v==0 ? materialAge(pa) : v==1 ? materialAge(pb) : materialAge(pc);
            if (!scene) {
                float3 originView=viewPosition(pa.pos);
                float3 viewN=cross(viewPosition(pb.pos)-originView,viewPosition(pc.pos)-originView);
                float lengthSquared=dot(viewN,viewN);
                if (lengthSquared>1e-18)
                    o.normal=viewN*rsqrt(lengthSquared)*(dot(viewN,originView)>0 ? -1 : 1);
            }
            if (materialMode!=0) o.uv=float2(lambert,shine);
        }
        if (scene) {
            float3 view=scenePosition(corner);
            o.position=sceneClip(view);
            o.distanceZ=-view.z;
        }
        else {
            o.distanceZ=max(1e-4,planeDepth+corner.z*unitsPerPixel);
            o.position=project(corner.xy,o.distanceZ);
        }
        float3 shaded=o.uv.x>0 ? rgb : rgb*lambert+shine;
        o.color=float4(shaded,faceAlpha*coverage*min(pa.alpha_wt,min(pb.alpha_wt,pc.alpha_wt)));
    } else {
        if (scene) {
            float3 av=scenePosition(pa.pos),bv=scenePosition(pb.pos);
            float2 axis=av.xy*bv.z-bv.xy*av.z;
            float3 q=uv.x<0 ? av : bv;
            float width=.5*lineWidth*length(localToView[0].xyz)+.5*abs(q.z)/sceneFocal;
            q.xy+=float2(-axis.y,axis.x)*rsqrt(max(dot(axis,axis),1e-20))*uv.y*width;
            o.position=sceneClip(q);
            o.distanceZ=-q.z;
        } else {
            float2 d=float2(-ab.y,ab.x)/len;
            float2 q=uv.x<0 ? pa.pos.xy : pb.pos.xy;
            o.distanceZ=max(1e-4,planeDepth+(uv.x<0?pa.pos.z:pb.pos.z)*unitsPerPixel);
            o.position=project(q+d*uv.y*(lineWidth*.5+.5),o.distanceZ);
        }
        o.uv=uv;
        o.color=float4(uv.x<0 ? pa.color_rgb : pb.color_rgb,lineAlpha*coverage*min(pa.alpha_wt,pb.alpha_wt));
    }
}

FieldVertex field_vs(uint v : SV_VertexID, uint inst : SV_InstanceID) {
    FieldVertex o=(FieldVertex)0;
    buildFieldVertex(v,inst,false,o);
    return o;
}

FieldVertex field_scene_vs(uint v : SV_VertexID, uint inst : SV_InstanceID) {
    FieldVertex o=(FieldVertex)0;
    buildFieldVertex(v,inst,true,o);
    return o;
}

float3 worldRay(float3 r) {
    float3 w=basisX.xyz*r.x+basisY.xyz*r.y+basisZ.xyz*r.z;
    w.xz=turn(w.xz,envYaw);
    return w;
}

float3 environment(float3 r, float rough) {
    float3 w=worldRay(r);
    float3 radiance=0;
    if (envSource!=2) {
        radiance=envCube.SampleLevel(linearSampler,w,rough*maxMip).rgb*lightGain;
    } else {
        float lon=atan2(w.x,abs(w.z)+abs(w.x)<1e-6?1e-6:w.z);
        float2 uv=float2(lon/SV_TWO_PI+.5,acos(clamp(w.y,-1,1))*2/SV_TWO_PI);
        // A dynamic panorama uses the mip footprint of a roughness-squared cone.
        if (maxMip>0 || rough<=0) {
            float lod=max(0,maxMip-2+log2(max(1e-6,rough*rough)));
            radiance=image.SampleLevel(panoramaSampler,uv,lod).rgb;
        } else {
            float2 d=rough*rough*float2(.06,.12);
            float3 s=image.SampleLevel(panoramaSampler,uv,0).rgb*4;
            [unroll] for (int j=0;j<4;++j) {
                float2 q=uv+float2((j&1)?1:-1,(j&2)?1:-1)*d;
                s+=image.SampleLevel(panoramaSampler,q,0).rgb;
            }
            radiance=s*.125;
        }
    }
    return radiance;
}

float3 shadeMaterial(float3 rgb,float3 n,float3 v,float3 radiance,float rough,float metal) {
    float nv=saturate(dot(n,v));
    float3 irradiance=0;
    float2 dfg=0;
    if (envSource==3) {
        irradiance=irradianceCube.SampleLevel(linearSampler,worldRay(n),0).rgb*lightGain;
        dfg=brdfLut.SampleLevel(linearSampler,float2(nv,rough),0);
    } else {
        irradiance=environment(n,1);
        // Analytic split-sum fit when the scene has no integrated BRDF lookup.
        float4 p=rough*float4(-1,-.0275,-.572,.022)+float4(1,.0425,1.04,-.04);
        float a=min(p.x*p.x,exp2(-9.28*nv))*p.x+p.y;
        dfg=saturate(float2(-1.04,1.04)*a+p.zw);
    }
    float3 albedo=saturate(rgb/max(gain,1e-5));
    float3 f0=lerp(float3(.04,.04,.04),albedo,metal);
    float3 singleScatter=saturate(f0*dfg.x+dfg.y);
    float missing=1-clamp(dfg.x+dfg.y,.05,1);
    float3 avg=f0+(1-f0)/21;
    float3 multi=singleScatter*avg*missing/max(1-missing*avg,1e-4);
    float3 diffuse=albedo*(1-metal)*max(1-singleScatter-multi,0);
    float facetStrength=passId==2 ? specular*4 : 1;
    return gain*(diffuse*irradiance+facetStrength*(singleScatter*radiance+multi*irradiance));
}

float depthCoverage(float gap) {
    return softness>0 ? smoothstep(-softness,softness,gap) : step(0,gap);
}

float decodeExternalDepth(float raw) {
    float d = au2_sanitize_scalar(raw);
    if (depthSource == 1u) {
        return (d > 1e-4f && d < 1000.0f) ? d : 1.0e6f;
    }
    if (depthSource == 2u) {
        if (d <= 1e-4f) return 1.0e6f;
        float zn = max(depthNear, 1e-3f);
        float zf = max(depthFar, zn + 1e-3f);
        return lerp(zf, zn, saturate(d));
    }
    return 1.0e6f;
}

float4 shadeField(FieldVertex i, bool scene) {
    float4 c=i.color;
    if (!scene && depthSource!=0) {
        float2 depthUV=i.position.xy/canvas;
        float viewZ=1e-4/max(i.position.z,1e-20);
        // Compare before filtering for both linear (Mesh3D) and normalized (SmartFX) depth
        // so background sentinel depth never blends with foreground edges.
        uint w,h;
        depthImage.GetDimensions(w,h);
        [branch] if (all(float2(w,h)==canvas)) {
            float d=decodeExternalDepth(depthImage.Load(int3(int2(i.position.xy),0)));
            c.a*=d<1.0e5f ? depthCoverage(d+depthBias-viewZ) : 1;
        } else {
            float2 q=depthUV*float2(w,h)-.5;
            int2 hi=int2(w,h)-1;
            int2 p=int2(floor(q));
            float2 t=frac(q);
            float4 covered;
            [unroll] for (int k=0;k<4;++k) {
                int2 tap=clamp(p+int2(k&1,k>>1),int2(0,0),hi);
                float d=decodeExternalDepth(depthImage.Load(int3(tap,0)));
                covered[k]=d<1.0e5f ? depthCoverage(d+depthBias-viewZ) : 1;
            }
            c.a*=lerp(lerp(covered.x,covered.y,t.x),lerp(covered.z,covered.w,t.x),t.y);
        }
    }
    if (passId==1) {
        // Perpendicular distance in output pixels, also under perspective.
        // Difference of two saturated ramps integrates a subpixel strip.
        float span=rcp(max(length(float2(ddx(i.uv.y),ddy(i.uv.y))),1e-5));
        float sampleY=i.uv.y*span;
        c.a*=saturate(span-sampleY)-saturate(1.0-span-sampleY);
    } else if (passId==0) {
        float r2=dot(i.uv,i.uv);
        if (sprite==3) {
            // The layer SRV has no mip chain. Integrate a rotated four-tap
            // footprint only during minification; keep RGBA premultiplied
            // until after the reconstruction to avoid dark alpha fringes.
            float2 tex=.5+.5*i.uv;
            float2 dx=ddx(tex), dy=ddy(tex);
            float2 sz=all(srcSize>0) ? srcSize : canvas;
            float2 tx=dx*sz, ty=dy*sz;
            float fp=max(dot(tx,tx),dot(ty,ty));
            float4 s;
            [branch] if (fp>1.0) {
                float radius=.125*smoothstep(1.0,4.0,fp);
                float2 du=(3*dx+dy)*radius, dv=(dx-3*dy)*radius;
                s=.25*(image.SampleLevel(linearSampler,tex+du,0)
                      +image.SampleLevel(linearSampler,tex-du,0)
                      +image.SampleLevel(linearSampler,tex+dv,0)
                      +image.SampleLevel(linearSampler,tex-dv,0));
            } else s=image.SampleLevel(linearSampler,tex,0);
            c.rgb*=s.rgb/max(s.a,1e-5);
            c.a*=s.a;
        } else if (sprite==1) c.a*=exp2(-5*r2)*saturate(2-2*r2);
        else c.a*=saturate(.5+(1-r2)/max(fwidth(r2),1e-4));
    }
    if (depthMode>=2) clip(c.a-1e-4);
    float3 material=lerp(float3(reflectivity,roughness,metallic),float3(basisX.w,basisY.w,basisZ.w),i.lifeFraction);
    bool litFace=passId==2 && i.uv.x>0;
    float3 base=litFace ? c.rgb*i.uv.x+i.uv.y : c.rgb;
    if (envSource!=0 && material.x>0 && passId!=1 && c.a>0) {
        float2 uv=i.uv*float2(1,-1);
        float3 n=passId==2 ? i.normal : normalize(float3(uv,sqrt(saturate(1-dot(uv,uv)))));
        if (materialMode!=0 && passId==0 && sprite==3) n=float3(0,0,1);
        float2 center=.5*(scene ? viewport : canvas);
        float3 v=normalize(float3((center-i.position.xy)*float2(1,-1),scene ? sceneFocal : max(reflectionFocalPx,1)));
        float3 radiance=clamp(environment(reflect(-v,n),material.y),0,256);
        if (materialMode!=0) {
            c.rgb=lerp(base,clamp(shadeMaterial(c.rgb,n,v,radiance,material.y,material.z),0,256),material.x);
        } else {
            float f=material.x+(1-material.x)*pow(1-saturate(dot(n,v)),5);
            c.rgb=lerp(c.rgb,radiance,f);
        }
    } else c.rgb=base;
    return float4(c.rgb*c.a,c.a);
}

float4 field_ps(FieldVertex i) : SV_Target0 {
    return shadeField(i,false);
}

// Matches Mesh3D's oit_lists.hlsli. A negative stored depth identifies
// particle fragments for replay. Capacity is at most 2^23 nodes.
struct ParticleNode { float4 rgba; float depth; uint next; };
cbuffer ParticleTile : register(b5) {
    uint2 tileOrigin, tileExtent;
    uint tileSamples, tileCapacity;
    uint2 tileFlags;
};
RWStructuredBuffer<uint> particleHeads : register(u0);
RWStructuredBuffer<ParticleNode> particleNodes : register(u1);

[earlydepthstencil]
void field_scene_ps(FieldVertex i, uint sampleId : SV_SampleIndex) {
    float4 c=shadeField(i,true)*layerAlpha;
    if (c.a<=0 || !all(isfinite(c)) || !isfinite(i.distanceZ)) return;
    uint2 pixel=uint2(i.position.xy)-tileOrigin;
    if (any(pixel>=tileExtent)) return;
    uint slot;
    InterlockedAdd(particleHeads[0],1,slot);
    if (slot>=tileCapacity) return;
    ParticleNode node;
    node.rgba=float4(c.rgb,depthMode==4 ? 0 : c.a);
    float sphereZ=passId==0 ? i.normal.z*sqrt(saturate(1-dot(i.uv,i.uv))) : 0;
    node.depth=-max(1e-5,i.distanceZ-sphereZ-depthBias);
    uint head=1+(pixel.y*tileExtent.x+pixel.x)*tileSamples+sampleId;
    InterlockedExchange(particleHeads[head],slot+1,node.next);
    uint fade=softness>0 ? (uint)clamp(round((log2(max(softness,1e-6))+11)*16)+1,1,255) : 0;
    node.next|=fade<<24;
    particleNodes[slot]=node;
}

float4 field_overlay_ps(FieldVertex i, out float4 foreground : SV_Target1) : SV_Target0 {
    float4 c=field_ps(i);
    foreground=float4(c.rgb,depthMode==4 ? 0 : c.a);
    return c;
}

// Header (peak, groups, pile flags, tails), ranges, groups, degrees, tail ids.
RWStructuredBuffer<uint> buckets : register(u3);
RWByteAddressBuffer contactArgs : register(u6);
struct Proposal {
    float3 shift;
    float3 dv;
    uint cursor;
};
RWStructuredBuffer<Proposal> impulses : register(u4);
static const uint NO_CELL=0xffffffu;
static const uint DONE=0xffffffffu;
static const uint CONTACT_PAGE=64u;
static const uint TAIL_PAGES=13u;
static const uint DIRECT_LIMIT=256u;
static const uint PILE_LIMIT=1024u;

bool volumeContacts() { return (gridFlags & 0x80000000u)!=0; } // kContactVolume
int3 cellAt(float3 p) { return (int3)floor(p/(2*radiusPx)); }
uint cellHash(int3 cell) {
    uint3 c=asuint(cell);
    uint h=mixBits(c.x*73856093u + c.y*19349663u + c.z*83492791u);
    // Neighbors differ modulo four on at least one axis. A query can therefore
    // visit each range at most once, even when distant cells share a hash.
    uint xy=(c.x&3u)|((c.y&3u)<<2);
    if (!volumeContacts()) return ((h&~15u)|xy)&hashMask;
    return ((h&~63u)|xy|((c.z&3u)<<4))&hashMask;
}
uint queueBase() { return 4u+2u*(hashMask+1u); }
uint degreeBase(uint id) { return queueBase()+2*((count+255u)>>8)+2*id; }
uint tailBins() { return degreeBase(count)+count; }
// Two ranges of at least 64 entries cannot start in the same 64-slot block.
uint splitBase(uint first) { return tailBins()+2u*TAIL_PAGES+((first>>6)<<3); }

// 4096, 4096, 8192, ... 131072, 131072, ... candidates. The group
// handles at most 512 iterations per lane even for a million neighbors.
uint tailPageSize(uint page) { return 4096u<<min(5u,max(1u,page)-1u); }
uint lastTailPage(uint total) {
    uint chunk=(total-DIRECT_LIMIT-1u)>>12;
    if (chunk==0u) return 0u;
    if (chunk<32u) return 1u+(uint)firstbithigh(chunk);
    return 5u+(chunk>>5);
}
uint2 readDegree(uint id) {
    uint i=degreeBase(id);
    return uint2(buckets[i],buckets[i+1]);
}
void writeDegree(uint id,uint2 degree) {
    uint i=degreeBase(id);
    buckets[i]=degree.x;
    buckets[i+1]=degree.y;
}

float3 releaseAxis(uint id) {
    uint h=mixBits(id^seed);
    float z=volumeContacts() ? 2*random01(h+1)-1 : 0;
    return float3(turn(float2(sqrt(saturate(1-z*z)),0),random01(h)*SV_TWO_PI),z);
}

// Pass 0/1 counts overlapping and closing contacts. Pass 2 applies the same
// symmetric weight to both ends of an edge. Each row sums to at most one,
// so a simultaneous update is a convex combination of pair solutions.
void resolveContact(uint id,uint other,GpuParticle p,GpuParticle b,inout Proposal acc,inout uint2 degree) {
    float diameterContact=2*radiusPx;
    float3 d=p.pos-b.pos;
    float d2=dot(d,d);
    if (d2>=diameterContact*diameterContact) return;
    float3 rel=p.vel-b.vel;
    float3 n=d;
    if (d2<1e-10) {
        // At an emitter's birth many particles have identical velocities.
        // Their normal cannot contribute a closing contact in the count pass.
        if (passId!=2 && all(rel==0)) { degree.x++; return; }
        // Coherent directions let coincident piles separate instead of
        // cancelling independent random pair normals as density increases.
        n=releaseAxis(id)-releaseAxis(other);
        if (dot(n,n)<1e-10) n=float3(id<other ? -1 : 1,0,0);
    }
    float closing=dot(rel,n);
    if (passId!=2) {
        degree.x++;
        if (closing<0) degree.y++;
        return;
    }
    float len=sqrt(d2);
    float invLen=rsqrt(max(dot(n,n),1e-10));
    n*=invLen;
    float2 weight=rcp(float2(max(uint2(1,1),max(degree,readDegree(other)))));
    acc.shift+=(.5*(diameterContact-len)*weight.x)*n;
    if (closing<0) {
        float normalV=closing*invLen;
        float3 tangentV=rel-n*normalV;
        float j=-.5*(1+restitution)*normalV;
        float fj=min(.5,friction*j*rsqrt(max(dot(tangentV,tangentV),1e-10)));
        acc.dv+=weight.y*(j*n-fj*tangentV);
    }
}

bool participates(GpuParticle p) {
    return p.alpha_wt>0 && p.age>=(collisionSteps-iteration-1)*stepSec;
}

// Sum independently of the traversal order. The denominator caps the net
// acceleration of dense regions without weakening an isolated pair.
void addPair(uint id,uint other,float3 pos,float reachPx,float samples,inout float4 force) {
    if (id==other) return;
    GpuParticle b=particles[other];
    if (!participates(b)) return;
    float3 n=pos-b.pos;
    float d2=dot(n,n);
    if (d2>=reachPx*reachPx) return;
    uint mode=pairMode>=5 ? pairMode-3 : pairMode;
    float q=sqrt(d2)/reachPx;
    if (d2<1e-10) {
        if (mode==2) return;
        n=releaseAxis(id)-releaseAxis(other);
        if (dot(n,n)<1e-10) n=float3(id<other ? -1 : 1,0,0);
    }
    float w=(1-q)*(1-q);
    float a=(mode==2 ? -pairPull : pairPush)*w;
    if (mode==4) {
        // Short-range repulsion balances a smooth shell of attraction.
        // Both lobes meet at a stable separation of 30% of the search radius.
        float push=saturate(1-q/.3);
        float pull=saturate(1-abs(q-.65)/.35);
        a=pairPush*push-pairPull*pull;
        w=push+pull;
    }
    force+=samples*float4(n*(a*rsqrt(max(dot(n,n),1e-10))),w);
}

void gatherPairs(uint id) {
    Proposal acc=(Proposal)0;
    if (pairMode>=5) acc=impulses[id];
    GpuParticle p=particles[id];
    if (participates(p)) {
        float4 force=0;
        float reachPx=radiusPx*pairRange;
        if (count<DIRECT_LIMIT) {
            [loop] for (uint j=0;j<count;++j) addPair(id,j,p.pos,reachPx,1,force);
        } else {
            // The coarser hash uses a cell width of reachPx. Stratify
            // oversubscribed buckets by stable id, never by render order.
            // This caps work even if every particle occupies a single cell.
            bool volume=volumeContacts();
            int3 home=(int3)floor(p.pos/reachPx);
            float3 offset=p.pos/reachPx-float3(home);
            [loop] for (uint c=0;c<(volume ? 27u : 9u);++c) {
                int3 delta=int3(int(c%3)-1,int(c/3%3)-1,volume ? int(c/9)-1 : 0);
                float3 gap=max(abs(.5-offset+float3(delta))-.5,0);
                if (dot(gap,gap)>1.0001) continue;
                uint h=cellHash(home+delta);
                uint first=buckets[4+2*h],end=buckets[5+2*h];
                if (end<=first) continue;
                uint len=end-first;
                uint take=min(len,volume ? 12u : 24u);
                uint jitter=len>take ? mixBits(id^h^seed)%len : 0;
                [loop] for (uint k=0;k<take;++k) {
                    uint rank=((k*len)/take+jitter)%len;
                    addPair(id,keys[first+rank].idx,p.pos,reachPx,float(len)/take,force);
                }
            }
        }
        float dt=clamp(p.age-(collisionSteps-iteration-1)*stepSec,0,stepSec);
        acc.dv+=force.xyz*(dt/max(1.0,force.w));
    }
    impulses[id]=acc;
}

// A single workgroup is cheaper than the radix pipeline for small emitters.
void directContacts(uint id) {
    GpuParticle p=particles[id];
    Proposal acc=(Proposal)0;
    acc.cursor=DONE;
    uint2 degree=uint2(0,0);
    if (passId==2) degree=readDegree(id);
    if (participates(p) && (passId!=2 || degree.x>0)) {
        [loop] for (uint other=0;other<count;++other) {
            if (id==other) continue;
            GpuParticle b=particles[other];
            if (participates(b)) resolveContact(id,other,p,b,acc,degree);
        }
    }
    if (passId==2) impulses[id]=acc;
    else writeDegree(id,degree);
}

int3 subcellAt(float3 p) {
    float3 q=p/(2*radiusPx);
    return (int3)floor(q)*2+(int3)step(.5,frac(q));
}

[numthreads(256,1,1)]
void field_hash(uint id:SV_DispatchThreadID) {
    if (id>=count) return;
    // A dense bucket containing spatial aliases gets a stable lexicographic
    // radix sort by the complete signed coordinates, one axis at a time.
    if (passId>=3) {
        SortEntry sorted=keys[id];
        bool inactive=sorted.key==(passId==3 ? NO_CELL : DONE);
        int3 c=subcellAt(impulses[sorted.idx].shift);
        int coordinate=passId==3 ? c.x : passId==4 ? c.y : c.z;
        sorted.key=inactive ? DONE : (asuint(coordinate)^0x80000000u);
        keys[id]=sorted;
        return;
    }
    GpuParticle p=particles[id];
    SortEntry e;
    e.idx=id;
    e.key=NO_CELL;
    if (participates(p)) {
        float3 q=p.pos/(2*radiusPx);
        uint3 hi=(uint3)step(.5,frac(q));
        e.key=(cellHash((int3)floor(q))<<3)|hi.x|(hi.y<<1)|(hi.z<<2);
    }
    keys[id]=e;
}

uint lowerCell(uint first,uint last,uint key) {
    [loop] while (first<last) {
        uint mid=(first+last)>>1;
        if (keys[mid].key<key) first=mid+1;
        else last=mid;
    }
    return first;
}

uint coordinateBound(uint first,uint last,int3 key,bool upper) {
    [loop] while (first<last) {
        uint mid=(first+last)>>1;
        SortEntry e=keys[mid];
        int3 c=subcellAt(impulses[e.idx].shift);
        bool less=c.z!=key.z ? c.z<key.z : c.y!=key.y ? c.y<key.y : c.x<key.x;
        if (e.key!=DONE && (less || (upper && all(c==key)))) first=mid+1;
        else last=mid;
    }
    return first;
}

// Every run longer than PILE_LIMIT contains an aligned pivot on at least
// one side of each member. Share its bounds via the unused tail queue.
void pileInterval(uint tile) {
    uint pivot=tile<<8;
    if (pivot>=count) return;
    SortEntry e=keys[pivot];
    bool aliases=(buckets[2]&2u)!=0;
    if (e.key==(aliases ? DONE : NO_CELL)) return;
    uint first,last;
    if (aliases) {
        int3 c=subcellAt(impulses[e.idx].shift);
        first=coordinateBound(0,pivot,c,false);
        last=coordinateBound(pivot+1,count,c,true);
    } else {
        first=lowerCell(0,pivot,e.key);
        last=lowerCell(pivot+1,count,e.key+1);
    }
    if (last-first<=PILE_LIMIT) return;
    uint dst=degreeBase(count)+2u*tile;
    buckets[dst]=first;
    buckets[dst+1]=last;
}

[numthreads(256,1,1)]
void field_ranges(uint i:SV_DispatchThreadID) {
    if (passId>=3) { pileInterval(i); return; }
    if (i>=count) return;
    uint key=keys[i].key;
    if (key==NO_CELL) return;
    uint prevKey=NO_CELL,nextKey=NO_CELL;
    if (i>0) prevKey=keys[i-1].key;
    if (i+1<count) nextKey=keys[i+1].key;
    if (passId==0) {
        if (key!=nextKey && i>=PILE_LIMIT) {
            if (keys[i-PILE_LIMIT].key==key) InterlockedOr(buckets[2],1u);
        } else if (nextKey==key) {
            uint offset=PILE_LIMIT/2;
            if (keys[max(i,offset)-offset].key==key && i>=offset ||
                keys[min(count-1,i+offset)].key==key && i+offset<count) {
                if (any(cellAt(particles[keys[i].idx].pos)!=cellAt(particles[keys[i+1].idx].pos)))
                    InterlockedOr(buckets[2],2u);
            }
        }
    } else {
        uint h=key>>3;
        if ((prevKey>>3)!=h) {
            buckets[4+2*h]=i;
            if (i+63u<count && (keys[min(i+63u,count-1u)].key>>3)==h) {
                uint splits=splitBase(i);
                uint start=i;
                uint limit=volumeContacts() ? 8u : 4u;
                [loop] for (uint s=1u;s<limit;++s) {
                    start=lowerCell(start,count,(h<<3)+s);
                    buckets[splits+s]=start;
                }
            }
        }
        if ((nextKey>>3)!=h) buckets[5+2*h]=i+1;
    }
}

// A subcell is only r wide: all occupants overlap even across its 3D diagonal.
// Resolve singular emitter piles collectively, conserving the centroid with
// opposite offsets. Rebuild the grid before computing any velocity impulses.
[numthreads(256,1,1)]
void field_spread(uint i:SV_DispatchThreadID) {
    if (i>=count) return;
    uint tile=i>>8;
    uint src=degreeBase(count)+2u*tile;
    uint first=buckets[src],last=buckets[src+1];
    if (i>=last) {
        if (((tile+1u)<<8)>=count) return;
        first=buckets[src+2];
        last=buckets[src+3];
    }
    if (i<first || i>=last) return;
    SortEntry e=keys[i];
    float3 base=impulses[e.idx].shift;
    uint n=last-first;
    if (n<=PILE_LIMIT) return;
    uint rank=i-first,pairs=n>>1;
    if (rank>=2*pairs) return;
    uint mate=first+(rank<pairs ? rank+pairs : rank-pairs);
    // Use immutable positions from the preceding pass. Never move a hash
    // alias in response to a particle in a different physical subcell.
    float3 other=impulses[keys[mate].idx].shift;
    if (any(subcellAt(base)!=subcellAt(other))) return;
    uint k=rank<pairs ? rank : rank-pairs;
    bool volume=volumeContacts();
    uint3 cell=asuint(subcellAt(base));
    uint salt=mixBits(cell.x*73856093u+cell.y*19349663u+cell.z*83492791u+seed);
    float z=volume ? 2*random01(k^salt)-1 : 0;
    float a=goldenAngle(k,salt);
    float3 dir=float3(turn(float2(sqrt(saturate(1-z*z)),0),a),z);
    // Grow continuously above the all-pairs threshold. Retain substantial
    // overlap here so the actual contact solver controls the separation.
    float excess=float(n-PILE_LIMIT)*(float(k)+.5)/float(pairs);
    float r=volume ? .32*pow(excess,1.0/3.0) : .16*sqrt(excess);
    float3 delta=dir*(r*(rank<pairs ? 2*radiusPx : -2*radiusPx));
    if (dot(delta,base-other)<0) delta=-delta;
    particles[e.idx].pos=base+delta;
    history[e.idx].shift+=delta;
}

uint mask4(bool4 occupied) {
    uint4 bits=(uint4)occupied&1u;
    return bits.x|(bits.y<<1)|(bits.z<<2)|(bits.w<<3);
}

// The low three radix bits already group half-cell AABBs along X/Y/Z.
// Test their nearest points against the query sphere before loading particles.
uint contactMask(float3 q,bool volume,float bound) {
    float3 a=max(abs(q-.25)-.25,0);
    float3 b=max(abs(q-.75)-.25,0);
    a*=a;
    b*=b;
    float4 d=float4(a.x,b.x,a.x,b.x)+float4(a.y,a.y,b.y,b.y);
    uint mask=mask4(d+a.z<=bound);
    if (volume) mask|=mask4(d+b.z<=bound)<<4;
    return mask;
}

void scanContacts(uint id, bool resume, uint left, uint lane, uint spacing,
                  inout Proposal acc, inout uint2 degree, out uint total) {
    total=0;
    uint firstCell=0,nextSlot=0;
    if (resume) {
        firstCell=(acc.cursor>>21)&31u;
        nextSlot=acc.cursor&0x1fffffu;
        acc.cursor=DONE;
    }
    GpuParticle p=particles[id];
    int3 home=cellAt(p.pos);
    float diameterContact=2*radiusPx;
    float3 offset=p.pos/diameterContact-float3(home);
    bool volume=volumeContacts();
    float3 magnitude=abs(float3(home));
    float bound=1.0001+1e-6*max(max(magnitude.x,magnitude.y),magnitude.z);
    uint subCount=volume ? 8u : 4u;
    [loop] for (uint c=firstCell;c<(volume ? 27u : 9u);++c) {
        int3 delta=int3(int(c%3)-1,int(c/3%3)-1,volume ? int(c/9)-1 : 0);
        float3 q=offset-float3(delta);
        float3 gap=max(abs(.5-q)-.5,0);
        if (dot(gap,gap)>bound) continue;
        int3 cell=home+delta;
        uint h=cellHash(cell);
        uint begin=buckets[4+2*h],end=buckets[5+2*h];
        if (begin==end) continue;
        uint cursor=(resume && c==firstCell) ? nextSlot : begin;
        uint full=(1u<<subCount)-1u;
        uint mask=full;
        if (end-begin>=64u) mask=contactMask(q,volume,bound);
        [loop] while (mask!=0) {
            // Merge adjacent subcells into a single span, retaining radix order.
            uint first=begin,last=end;
            if (mask!=full) {
                uint lo=(uint)firstbitlow(mask);
                uint hi=lo+(uint)firstbitlow(~(mask>>lo));
                uint splits=splitBase(begin);
                if (lo>0) first=buckets[splits+lo];
                if (hi<subCount) last=buckets[splits+hi];
                mask&=(0xffffffffu<<hi);
            } else mask=0;
            first=max(first,cursor);
            if (first>=last) continue;
            total+=last-first;
            uint take=min(last-first,left);
            left-=take;
            uint stop=first+take;
            [loop] for (uint k=first+lane;k<stop;k+=spacing) {
                uint other=keys[k].idx;
                if (other==id) continue;
                // Neighbor hashes are distinct. A distant alias cannot pass
                // the exact distance test, and no candidate is visited twice.
                resolveContact(id,other,p,particles[other],acc,degree);
            }
            lane=(lane-take)&(spacing-1u);
            // Only the first count page needs the remaining dispatch bound.
            if (stop<last && acc.cursor==DONE) {
                acc.cursor=(c<<21)|stop;
                if (resume || passId==2) return;
            }
        }
    }
}

void gatherContacts(uint i,bool resume,out uint total) {
    total=0;
    SortEntry e=keys[i];
    uint id=e.idx;
    Proposal acc=(Proposal)0;
    acc.cursor=DONE;
    if (resume) {
        acc=impulses[id];
        if (acc.cursor==DONE) return;
        if (passId==1 && acc.shift.x>0) {
            // First resume scatters each tail once. The degree pass has no
            // displacements, so it can hold exact integer bin/rank pairs.
            uint bin=(uint)acc.shift.x-1u;
            uint rank=(uint)acc.shift.y;
            uint base=buckets[tailBins()+TAIL_PAGES+bin];
            buckets[degreeBase(count)+base+rank]=i;
            acc.shift=0;
        }
    }
    uint2 degree=uint2(0,0);
    if (passId==2 || resume) degree=readDegree(id);
    if (e.key!=NO_CELL && (passId!=2 || degree.x!=0))
        scanContacts(id,resume,CONTACT_PAGE,0,1,acc,degree,total);
    if (!resume && passId==1 && total>DIRECT_LIMIT) {
        uint bin=lastTailPage(total),rank;
        InterlockedAdd(buckets[tailBins()+bin],1u,rank);
        acc.shift.xy=float2(bin+1u,rank);
    }
    if (passId!=2) writeDegree(id,degree);
    impulses[id]=acc;
}

[numthreads(256,1,1)]
void field_contact(uint i:SV_DispatchThreadID) {
    if (i>=count) return;
    [branch] if (passId==6) { gatherPairs(i); return; }
    if (count<DIRECT_LIMIT) { directContacts(i); return; }
    if (passId==0) {
        // Dispatched only for a potential pile, before any coordinate sort.
        uint id=keys[i].idx;
        impulses[id].shift=particles[id].pos;
        return;
    }
    uint total=0;
    gatherContacts(i,false,total);
    if (passId==2 || total<=CONTACT_PAGE) return;
    uint groupId=i>>8,prior;
    // A group is enqueued once. Its independent per-particle accumulators
    // make the order of groups within the queue immaterial.
    InterlockedMax(buckets[queueBase()+((count+255u)>>8)+groupId],total,prior);
    if (total>prior) InterlockedMax(buckets[0],total);
    if (prior==0) {
        uint slot;
        InterlockedAdd(buckets[1],1u,slot);
        buckets[queueBase()+slot]=groupId;
    }
}

// First schedule conditional radix passes. Once positions are final, reuse
// these arguments for both the degree and impulse passes on the same grid.
[numthreads(16,1,1)]
void field_schedule(uint t:SV_GroupIndex) {
    if (passId==0) {
        if (t>=6u) return;
        uint groups=(count+255u)>>8;
        uint n=(t%3==0) ? groups : (t%3==1) ? (groups+15u)>>4 : 1u;
        uint flags=buckets[2];
        bool enabled=t<3u ? (flags&3u)==3u : (flags&1u)!=0;
        contactArgs.Store3(12u*t,uint3(enabled ? n : 0u,1,1));
        return;
    }
    uint peak=buckets[0];
    if (t<3u) {
        uint n=peak>(t+1u)*CONTACT_PAGE ? buckets[1] : 0u;
        contactArgs.Store3(12u*t,uint3(n,1,1));
    }
    if (t>=TAIL_PAGES) return;
    // Descending length order. Every later dispatch visits just the prefix
    // of still-active queries without compacting the queue again.
    uint prefix=0;
    [unroll] for (uint p=0;p<TAIL_PAGES;++p)
        if (p>t) prefix+=buckets[tailBins()+p];
    buckets[tailBins()+TAIL_PAGES+t]=prefix;
    uint tails=prefix+buckets[tailBins()+t];
    if (t==0) buckets[3]=tails;
    contactArgs.Store3(36u+12u*t,uint3(min(tails,1024u),max(1u,(tails+1023u)>>10),1));
}

[numthreads(256,1,1)]
void field_continue(uint3 group:SV_GroupID,uint t:SV_GroupIndex) {
    if (group.x>=buckets[1]) return;
    uint i=(buckets[queueBase()+group.x]<<8)+t;
    uint unused=0;
    if (i<count) gatherContacts(i,true,unused);
}

[numthreads(256,1,1)]
void field_advance(uint id:SV_DispatchThreadID) {
    if(id>=count) return;
    GpuParticle p=particles[id];
    Proposal a=impulses[id];
    float dt=clamp(p.age-(collisionSteps-iteration-1)*stepSec,0,stepSec);
    Contact carry=history[id];
    float3 baseVelocity=p.vel-carry.dv;
    if (any(a.shift!=0) || any(a.dv!=0) || any(carry.dv!=0)) {
        float decay=historyDrag;
        [branch] if (dt<stepSec) decay=exp(-motion*(drag+attraction)*dt);
        float3 impulse=carry.dv+a.dv;
        float3 move=a.shift+impulse*contactTravel(dt,decay);
        carry.shift+=move;
        carry.dv=impulse*decay;
        history[id]=carry;
        p.pos+=move;
        p.vel=baseVelocity+carry.dv;
    }
    // The next field_cs reconstructs the final frame from the residual.
    // Only intermediate substeps need the full particle stream.
    if (iteration+1<collisionSteps) {
        p.pos+=baseVelocity*dt;
        particles[id]=p;
    }
}
