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
    uint hashMask, iteration, envSource, reserved;
};

Texture2D image : register(t0);
Texture2D<float> depthImage : register(t1);
TextureCube<float4> envCube : register(t2);
SamplerState linearSampler : register(s0);
RWStructuredBuffer<GpuParticle> particles : register(u0);
RWStructuredBuffer<SortEntry> keys : register(u1);
RWStructuredBuffer<uint> bins : register(u2);

float2 turn(float2 p, float a) {
    float s,c; sincos(a,s,c);
    return float2(p.x*c-p.y*s,p.x*s+p.y*c);
}

uint mixBits(uint x) {
    x ^= x>>16; x *= 0x7feb352du; x ^= x>>15; x *= 0x846ca68bu;
    return x^(x>>16);
}
float random01(uint x) { return float(mixBits(x)>>8) * (1.0/16777216.0); }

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
        se.key=sv_depth_to_sort_key16(max(.01,focalPx+pos.z));
        keys[id]=se;
    }
    if (graph!=0 && pt.alpha_wt>0 && all(pos.xy>=0) && all(pos.xy<canvas)) {
        float2 grid=pos.xy*float2(cols,rows)/canvas;
        uint2 cell=min((uint2)grid,uint2(cols-1,rows-1));
        float2 delta=frac(grid)-.5;
        // 12-bit rank + 20-bit particle id. Unique tie-break independent of scheduling.
        uint rank=(uint)round(8188*dot(delta,delta));
        InterlockedMin(bins[cell.y*cols+cell.x],(rank<<20)|id);
    }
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
        age=t<0 ? -1 : frac(t/cycle)*cycle;
    } else {
        float t=clockSec-stagger*(floor(float(id)/batch)*batch/float(count));
        age=t<0 ? -1 : frac(t/life)*life;
    }
    float u=saturate(age/life);
    float alpha=(age>=0 && age<life) ? opacity*(1-jitterAlpha*j.y) : 0;
    if (fadeIn>0) alpha*=smoothstep(0,fadeIn,u);
    if (fadeOut>0) alpha*=1-smoothstep(1-fadeOut,1,u);
    float3 rgb=lerp(colorA,colorB,u);
    float3 pos=float3(0,0,(r.z-.5)*depthRange);
    float2 xy=2*r.xy-1;
    float f=(id+.5)/count;
    float sizeFactor=1;
    if (sourceMode==0) {
        float2 uv=r.xy;
        if (sampling!=2) {
            uint nx=sampleColumns!=0 ? min(sampleColumns,count) :
                     clamp((uint)round(sqrt(count*canvas.x/canvas.y)),1u,count);
            uint col=id%nx;
            uint ny=(count-1-col)/nx+1;
            // Permute births within each column so a partial burst spans the image.
            uint row=(id/nx+mixBits(col^seed)%ny)%ny;
            uv=(float2(col,row)+(sampling==1 ? r.xy : .5))/float2(nx,ny);
        }
        float4 sampleColor=image.SampleLevel(linearSampler,uv,0);
        rgb=clamp(sampleColor.rgb/max(sampleColor.a,1e-5),0,64);
        float y=dot(rgb,float3(.2126,.7152,.0722));
        float coverage=binaryAlpha!=0 ? step(.5,sampleColor.a) : saturate(sampleColor.a);
        alpha*=y>=threshold ? coverage : 0;
        sizeFactor=1+lumaSize*(2*saturate(y)-1);
        pos.xy=(uv-.5)*canvas*sampleScale;
        pos.z+=(y-.5)*lumaZ;
    } else if (sourceMode==2) pos.xy=xy*radius;
    else if (sourceMode==3) {
        float z=f*2-1;
        pos+=radius*float3(turn(float2(sqrt(saturate(1-z*z)),0),id*2.39996323),z);
    } else if (sourceMode==4) pos.xy=turn(float2(radius,0),SV_TWO_PI*f);
    else if (sourceMode==5) pos.x=(2*f-1)*radius;
    else if (sourceMode==6) pos.xy=xy*.5*canvas;
    else if (sourceMode==7) pos.xy=turn(float2(radius*sqrt(f),0),f*SV_TWO_PI*4);

    float2 dir=turn(float2(1,0),direction+spread*(r.w-.5));
    float2 v0=dir*speed*(1+jitterSpeed*(2*j.z-1));
    float2 a=dir*accel+float2(wind*(1+jitterWind*xy.x),gravity*(1+jitterGravity*xy.y));
    float t=max(age,0)*motion;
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
    float focal=focalPx;
    float scale=focal/max(focal+pos.z,.1*focal);
    pos.xy=p*scale+.5*canvas;
    alpha*=smoothstep(.1*focal,.25*focal,focal+pos.z);
    GpuParticle pt=(GpuParticle)0;
    pt.pos=pos; pt.vel=float3(vel*scale*motion,0);
    pt.life=life; pt.age=age;
    pt.color_rgb=rgb*gain;
    pt.size=diameter*sizeFactor*lerp(1,endSize,u)*max(0,1+jitterSize*(2*j.w-1))*scale;
    pt.col_seed=rotation*max(age,0)+jitterRot*r.z*SV_TWO_PI;
    pt.alpha_wt=saturate(alpha);
    if (collisionSteps!=0) {
        pt.pos-=pt.vel*min(max(age,0),stepSec*collisionSteps);
        particles[id]=pt;
        return;
    }
    finishParticle(id,pt);
}

StructuredBuffer<GpuParticle> stream : register(t0);
StructuredBuffer<SortEntry> order : register(t1);
StructuredBuffer<uint> cells : register(t2);

struct FieldVertex {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float4 color : TEXCOORD1;
    float distanceZ : TEXCOORD2;
    float3 normal : TEXCOORD3;
};

float4 project(float2 px,float z) {
    return float4(px/canvas*float2(2,-2)+float2(-1,1),z/(1+z),1);
}

FieldVertex field_vs(uint v : SV_VertexID, uint inst : SV_InstanceID) {
    FieldVertex o=(FieldVertex)0;
    o.position=float4(2,2,2,1);
    static const float2 corners[6]={float2(-1,-1),float2(1,-1),float2(1,1),
                                    float2(-1,-1),float2(1,1),float2(-1,1)};
    float2 uv=corners[v];
    if (passId==0) {
        uint id=sorted!=0 ? order[inst].idx : inst;
        if (id>=count) return o;
        GpuParticle pt=stream[id];
        if (pt.alpha_wt<=0 || pt.size<=0) return o;
        float2 local=uv*(.5*pt.size);
        if (sprite==2) {
            float speedPx=length(pt.vel.xy);
            float2 axis=speedPx>.01 ? pt.vel.xy/speedPx : float2(1,0);
            local.x+=uv.x*min(speedPx*.015,pt.size*14);
            local=axis*local.x+float2(-axis.y,axis.x)*local.y;
        } else if (sprite==3) local.y*=canvas.y/canvas.x;
        o.distanceZ=max(1e-4,planeDepth+pt.pos.z*unitsPerPixel);
        o.position=project(pt.pos.xy+turn(local,pt.col_seed),o.distanceZ);
        o.uv=uv; o.color=float4(pt.color_rgb,pt.alpha_wt);
        return o;
    }
    bool face=passId==2;
    uint cell=inst/(face?2u:3u);
    uint side=inst%(face?2u:3u);
    if ((face || side!=1) && cell%cols==cols-1) return o;
    if ((face || side!=0) && cell/cols==rows-1) return o;
    uint a=cell, b=cell+(side==0?1u:side==1?cols:cols+1), c=cell;
    if (face) {
        b=cell+(side==0?1u:cols+1);
        c=cell+(side==0?cols+1:cols);
    }
    uint ia=cells[a],ib=cells[b],ic=cells[c];
    if (max(ia,max(ib,ic))==0xffffffffu) return o;
    GpuParticle pa=stream[ia&0xfffffu],pb=stream[ib&0xfffffu],pc=stream[ic&0xfffffu];
    float3 ab=pb.pos-pa.pos;
    float len=length(ab.xy);
    float dist=length(ab);
    if (face) dist=max(dist,max(length(pc.pos-pa.pos),length(pc.pos-pb.pos)));
    if (dist>=reach || len<.01) return o;
    float coverage=1-smoothstep(.6*reach,reach,dist);
    if (face) {
        float3 n=cross(ab,pc.pos-pa.pos);
        if (abs(n.z)<.1) return o;
        n*=rsqrt(max(dot(n,n),1e-8))*sign(n.z);
        float shine=specular*pow(saturate(dot(n,normalize(float3(-.25,.28,1)))),18);
        float3 rgb=v==0?pa.color_rgb:v==1?pb.color_rgb:pc.color_rgb;
        float3 corner=v==0?pa.pos:v==1?pb.pos:pc.pos;
        o.normal=n*float3(-1,1,1);
        o.distanceZ=max(1e-4,planeDepth+corner.z*unitsPerPixel);
        o.position=project(corner.xy,o.distanceZ);
        o.color=float4(rgb*(.35+.65*n.z)+shine,faceAlpha*coverage*min(pa.alpha_wt,min(pb.alpha_wt,pc.alpha_wt)));
    } else {
        float2 d=float2(-ab.y,ab.x)/len;
        float2 q=uv.x<0 ? pa.pos.xy : pb.pos.xy;
        o.distanceZ=max(1e-4,planeDepth+(uv.x<0?pa.pos.z:pb.pos.z)*unitsPerPixel);
        o.position=project(q+d*uv.y*(lineWidth*.5+.5),o.distanceZ);
        o.uv=uv;
        o.color=float4(uv.x<0 ? pa.color_rgb : pb.color_rgb,lineAlpha*coverage*min(pa.alpha_wt,pb.alpha_wt));
    }
    return o;
}

float3 environment(float3 r) {
    float3 w=basisX.xyz*r.x+basisY.xyz*r.y+basisZ.xyz*r.z;
    w.xz=turn(w.xz,envYaw);
    float3 radiance=float3(0,0,0);
    if (envSource==1) {
        radiance=envCube.SampleLevel(linearSampler,w,roughness*maxMip).rgb*lightGain;
    } else {
    float lon=atan2(w.x,abs(w.z)+abs(w.x)<1e-6?1e-6:w.z);
    float2 uv=float2(lon/SV_TWO_PI+.5,acos(clamp(w.y,-1,1))*2/SV_TWO_PI);
    float2 d=roughness*roughness*float2(.06,.12);
    float3 s=image.SampleLevel(linearSampler,uv,0).rgb*4;
    [unroll] for (int j=0;j<4;++j) {
        float2 q=uv+float2((j&1)?1:-1,(j&2)?1:-1)*d;
        s+=image.SampleLevel(linearSampler,float2(frac(q.x),q.y),0).rgb;
    }
        radiance=s*.125;
    }
    return radiance;
}

float4 field_ps(FieldVertex i) : SV_Target {
    float4 c=i.color;
    if (depthSource!=0) {
        float d=depthImage.SampleLevel(linearSampler,i.position.xy/canvas,0);
        if (depthSource==2) d=planeDepth*2*(1-saturate(d));
        if (d>0 || depthSource==2) {
            float gap=d+depthBias-i.distanceZ;
            c.a*=softness>0 ? smoothstep(-softness,softness,gap) : step(0,gap);
        }
    }
    if (passId==1) {
        c.a*=saturate((1-abs(i.uv.y))*(lineWidth*.5+.5))*saturate(lineWidth);
    } else if (passId==0) {
        float r2=dot(i.uv,i.uv);
        if (sprite==3) {
            float4 s=image.SampleLevel(linearSampler,.5+.5*i.uv,0);
            c.rgb*=s.rgb/max(s.a,1e-5);
            c.a*=s.a;
        } else if (sprite==1) c.a*=exp2(-5*r2)*saturate(2-2*r2);
        else c.a*=saturate(.5+(1-r2)/max(fwidth(r2),1e-4));
    }
    if (depthMode>=2) clip(c.a-1e-4);
    if (envSource!=0 && reflectivity>0 && passId!=1) {
        float2 uv=i.uv*float2(1,-1);
        float3 n=passId==2 ? i.normal : normalize(float3(uv,sqrt(saturate(1-dot(uv,uv)))));
        float3 v=normalize(float3((.5*canvas-i.position.xy)*float2(1,-1),focalPx));
        float f=reflectivity+(1-reflectivity)*pow(1-saturate(dot(n,v)),5);
        c.rgb=lerp(c.rgb,clamp(environment(reflect(-v,n)),0,256),f);
    }
    return float4(c.rgb*c.a,c.a);
}

// Collision passes read the same projected xyz positions. Each bucket keeps the
// four lowest IDs regardless of insertion order, bounding work in dense stacks.
struct Contact { float3 shift; float3 dv; };
RWStructuredBuffer<uint> buckets : register(u3);
RWStructuredBuffer<Contact> impulses : register(u4);
int3 cellAt(float3 p) { return (int3)floor(p/(2*radiusPx)); }
uint bucket(int3 cell) {
    uint3 c=asuint(cell);
    return (mixBits(c.x*73856093u ^ c.y*19349663u ^ c.z*83492791u)&hashMask)*4;
}

[numthreads(256,1,1)]
void field_hash(uint id:SV_DispatchThreadID) {
    if (id>=count) return;
    GpuParticle p=particles[id];
    if (p.alpha_wt<=0 || p.age<(collisionSteps-iteration-1)*stepSec) return;
    uint start=bucket(cellAt(p.pos));
    uint incoming=id;
    [unroll] for(uint k=0;k<4;++k) {
        uint prior;
        InterlockedMin(buckets[start+k],incoming,prior);
        incoming=max(prior,incoming);
        if(incoming==0xffffffffu) break;
    }
}

[numthreads(256,1,1)]
void field_contact(uint id:SV_DispatchThreadID) {
    if(id>=count) return;
    GpuParticle p=particles[id];
    Contact acc=(Contact)0;
    if (p.alpha_wt<=0 || p.age<(collisionSteps-iteration-1)*stepSec) { impulses[id]=acc; return; }
    int3 home=cellAt(p.pos);
    float diameterContact=2*radiusPx;
    float contacts=0;
    int layers=(depthRange>0 || sourceMode==3 || (sourceMode==0 && lumaZ!=0)) ? 1 : 0;
    [loop] for(int z=-layers;z<=layers;++z)
    [loop] for(int y=-1;y<=1;++y)
    [loop] for(int x=-1;x<=1;++x) {
        int3 cell=home+int3(x,y,z);
        uint start=bucket(cell);
        [loop] for(uint k=0;k<4;++k) {
            uint other=buckets[start+k];
            if(other>=count) break;
            if(other==id) continue;
            GpuParticle b=particles[other];
            float3 d=p.pos-b.pos;
            float d2=dot(d,d);
            if(d2>=diameterContact*diameterContact || any(cellAt(b.pos)!=cell)) continue;
            float len=sqrt(d2);
            float3 n;
            if(len>1e-5) n=d/len;
            else n=float3(turn(float2(id<other?1:-1,0),random01(id^other)*SV_TWO_PI),0);
            float3 rel=p.vel-b.vel;
            float normalV=dot(rel,n);
            float3 tangentV=rel-n*normalV;
            float j=-.5*(1+restitution)*min(normalV,0);
            acc.shift+=.5*(diameterContact-len)*n;
            acc.dv+=j*n-min(.5,friction*j/max(length(tangentV),1e-5))*tangentV;
            contacts+=1;
        }
    }
    float w=rcp(max(contacts,1));
    acc.shift*=w;
    acc.dv*=w;
    impulses[id]=acc;
}

[numthreads(256,1,1)]
void field_advance(uint id:SV_DispatchThreadID) {
    if(id>=count) return;
    GpuParticle p=particles[id];
    Contact a=impulses[id];
    float dt=clamp(p.age-(collisionSteps-iteration-1)*stepSec,0,stepSec);
    p.vel+=a.dv;
    p.pos+=a.shift+p.vel*dt;
    if(iteration+1==collisionSteps) finishParticle(id,p);
    else particles[id]=p;
}
