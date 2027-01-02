// GfxCore Cinema Optical Flares Pixel Shader (ps_5_0)
// Upgrades:
//  1. Continuous 7-tap / 5-tap CIE-normalized multi-wavelength spectral dispersion (zero RGB banding)
//  2. Organic asymmetric starburst & diffraction spikes (dual-frequency harmonics + micro-ray jitter + chromatic tip falloff)
//  3. Built-in procedural Lens Dirt / Micro-Dust scattering overlay (multi-scale Voronoi bokeh specks + smudge + micro-scratches)
//  4. Dynamic Edge Triggering (C2 quintic Hermite OFP triggers + cinema vignette edge flare boost & streak stretch)
//  5. Filmic HDR Highlight Rolloff (soft-knee luminous white-gold core desaturation & energy conservation, 0 NaN/Inf)
#include "gfxcore_common.hlsli"

cbuffer constant0 : register(b0) {
    float4 viewport; // xy = resolution, zw = light source offset from screen center (px)
    float4 optics;   // xy = optical axis center (px), z = gain, w = global scale
    float4 tint;     // rgb = global tint, a = layer count (<= 24)
    float4 state;    // x = continuation (>0), y = last batch (>0.5), z = time, w = global rotation (rad)
    float4 stack[192];
};

Texture2D<float4>      previous    : register(t0);
Texture2DArray<float4> lensImages  : register(t1);
SamplerState           lensSampler : register(s0);

// 7-wavelength CIE-inspired spectral weights summing strictly to (1.0, 1.0, 1.0)
static const float kSpecU7[7] = {
    -1.000, -0.667, -0.333, 0.000, 0.333, 0.667, 1.000
};
static const float3 kSpecW7[7] = {
    float3(0.055, 0.015, 0.250), // 430nm violet-blue
    float3(0.015, 0.115, 0.350), // 470nm blue-cyan
    float3(0.020, 0.250, 0.240), // 505nm cyan-green
    float3(0.110, 0.300, 0.110), // 545nm emerald green
    float3(0.240, 0.210, 0.035), // 585nm amber-gold
    float3(0.310, 0.090, 0.010), // 620nm orange-red
    float3(0.250, 0.020, 0.005)  // 665nm deep red
};

// 5-wavelength CIE-inspired spectral weights summing strictly to (1.0, 1.0, 1.0)
static const float kSpecU5[5] = {
    -1.00, -0.50, 0.00, 0.50, 1.00
};
static const float3 kSpecW5[5] = {
    float3(0.070, 0.060, 0.430), // violet-blue
    float3(0.030, 0.280, 0.380), // cyan-green
    float3(0.180, 0.360, 0.145), // green-gold
    float3(0.370, 0.240, 0.035), // orange
    float3(0.350, 0.060, 0.010)  // deep red
};

float smoother01(float x) {
    x = saturate(x);
    return x * x * x * (x * (x * 6.0 - 15.0) + 10.0);
}

float3 lensSpectrum(float t) {
    float3 ph = float3(0.0, 0.33, 0.67);
    float3 s = 0.5 + 0.5 * cos(AU2_TWO_PI * (t - ph));
    return saturate(lerp(float3(0.5, 0.5, 0.5), s, 1.15));
}

float3 colorMix(float3 c1, float3 c2, float hue, bool spectrumMode) {
    float3 baseCol = lerp(c1, c2, smoothstep(0.0, 1.0, saturate(hue)));
    if (!spectrumMode) return baseCol;
    float3 spec = lensSpectrum(hue * 0.85 + 0.08);
    return baseCol * lerp(float3(1.0, 1.0, 1.0), spec * 1.48, 0.86);
}

float3 safePow3(float3 v, float e) {
    float3 av = max(float3(0.0, 0.0, 0.0), v);
    return pow(max(float3(1e-6, 1e-6, 1e-6), av), float3(e, e, e)) * step(1e-6, av);
}

float randlens(float s) {
    float3 v = frac((s + 1.0) * float3(0.1031, 0.1030, 0.0973));
    v += dot(v, v.yzx + 33.33);
    return frac((v.x + v.y) * v.z);
}

float hash12(float2 p) {
    float3 p3 = frac(float3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return frac((p3.x + p3.y) * p3.z);
}

float2 hash22(float2 p) {
    float3 p3 = frac(float3(p.xyx) * float3(0.1031, 0.1030, 0.0973));
    p3 += dot(p3, p3.yzx + 33.33);
    return frac((p3.xx + p3.yz) * p3.zy);
}

float valueNoise2D(float2 p) {
    float2 i = floor(p);
    float2 f = frac(p);
    float2 u = f * f * (3.0 - 2.0 * f);
    float a = hash12(i);
    float b = hash12(i + float2(1.0, 0.0));
    float c = hash12(i + float2(0.0, 1.0));
    float d = hash12(i + float2(1.0, 1.0));
    return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

float2 turn(float2 p, float a) {
    float s, c;
    sincos(a, s, c);
    return float2(c * p.x + s * p.y, c * p.y - s * p.x);
}

float safe_atan2(float y, float x) {
    return (abs(x) + abs(y) > 1e-7) ? atan2(y, x) : 0.0;
}

float aperture(float2 p, float blades, float rounding) {
    float radius = length(p);
    if (blades < 3.0) return radius;
    float stepAngle = AU2_TWO_PI / min(blades, 64.0);
    float theta = safe_atan2(p.y, p.x);
    float edge = cos(theta - stepAngle * round(theta / stepAngle)) / max(0.05, cos(stepAngle * 0.5));
    return radius * lerp(edge, 1.0, saturate(rounding * 0.01));
}

float evalIrisChan(float2 p, float blades, float rounding, float aa) {
    float d = aperture(p, blades, rounding);
    float body = 1.0 - smoothstep(max(0.0, 0.92 - aa * 0.6), 1.0 + aa * 1.15, d);
    float rimWidth = max(0.045, aa * 2.4);
    float diffRim = (d - 0.92) / rimWidth;
    float rim = exp2(-diffRim * diffRim);
    float fill = 0.44 + 0.34 * d * d + 0.32 * rim;
    if (blades >= 3.0) {
        float stepAngle = AU2_TWO_PI / min(blades, 64.0);
        float theta = safe_atan2(p.y, p.x);
        float corner = abs(frac(theta / stepAngle + 0.5) - 0.5) * 2.0;
        fill *= 0.92 + 0.14 * corner * saturate(d);
    }
    return body * fill;
}

// 7-tap continuous spectral sampling for single Iris texture
float3 sampleIrisSpectral7(float2 p, uint slice, float disp) {
    uint idx = slice - 1u;
    float3 acc = float3(0.0, 0.0, 0.0);
    [unroll] for (int t = 0; t < 7; ++t) {
        float2 pk = p * (1.0 - disp * kSpecU7[t]);
        float m = 1.0 - smoothstep(0.95, 1.02, max(abs(pk.x), abs(pk.y)));
        float3 s = lensImages.SampleLevel(lensSampler, float3(saturate(0.5 + 0.5 * pk), idx), 0.0).rgb;
        float lum = dot(s, float3(0.28, 0.44, 0.28));
        acc += lerp(float3(lum, lum, lum), s, 0.45) * kSpecW7[t] * m;
    }
    return acc;
}

// 5-tap continuous spectral sampling for Multi-Iris / Lens Orbs texture
float3 sampleIrisSpectral5(float2 p, uint slice, float disp) {
    uint idx = slice - 1u;
    float3 acc = float3(0.0, 0.0, 0.0);
    [unroll] for (int t = 0; t < 5; ++t) {
        float2 pk = p * (1.0 - disp * kSpecU5[t]);
        float m = 1.0 - smoothstep(0.95, 1.02, max(abs(pk.x), abs(pk.y)));
        float3 s = lensImages.SampleLevel(lensSampler, float3(saturate(0.5 + 0.5 * pk), idx), 0.0).rgb;
        float lum = dot(s, float3(0.28, 0.44, 0.28));
        acc += lerp(float3(lum, lum, lum), s, 0.45) * kSpecW5[t] * m;
    }
    return acc;
}

// 7-tap continuous spectral procedural Iris
float3 evalIrisSpectral7(float2 p, float blades, float rounding, float aa, float disp) {
    float3 acc = float3(0.0, 0.0, 0.0);
    [unroll] for (int t = 0; t < 7; ++t) {
        float sc = 1.0 - disp * kSpecU7[t];
        acc += evalIrisChan(p * sc, blades, rounding, aa) * kSpecW7[t];
    }
    return acc;
}

// 5-tap continuous spectral procedural Iris (Multi-Iris / Orbs)
float3 evalIrisSpectral5(float2 p, float blades, float rounding, float aa, float disp) {
    float3 acc = float3(0.0, 0.0, 0.0);
    [unroll] for (int t = 0; t < 5; ++t) {
        float sc = 1.0 - disp * kSpecU5[t];
        acc += evalIrisChan(p * sc, blades, rounding, aa) * kSpecW5[t];
    }
    return acc;
}

// Voronoi bokeh dust speck layer (out-of-focus aperture discs with bright diffraction rims)
float evalBokehDustLayer(float2 q, float gridScale, float densityThresh, float minRad, float maxRad, float seedOffset) {
    float2 g = q * gridScale;
    float2 baseCell = floor(g);
    float2 fracPos = frac(g);
    float acc = 0.0;
    [unroll] for (int dy = -1; dy <= 1; ++dy) {
        [unroll] for (int dx = -1; dx <= 1; ++dx) {
            float2 cell = baseCell + float2(float(dx), float(dy));
            float h = hash12(cell + seedOffset);
            if (h > densityThresh) {
                float2 jitter = hash22(cell + seedOffset + 19.37);
                float2 center = float2(float(dx), float(dy)) + 0.16 + 0.68 * jitter;
                float2 dvec = fracPos - center;
                float d = length(dvec);
                float u = saturate((h - densityThresh) / max(1e-4, 1.0 - densityThresh));
                float rad = lerp(minRad, maxRad, frac(u * 7.31));
                if (d < rad * 1.35) {
                    float disc = 1.0 - smoothstep(rad * 0.65, rad * 1.12, d);
                    float rimDelta = (d - rad * 0.84) / max(0.015, rad * 0.22);
                    float rim = exp2(-rimDelta * rimDelta);
                    float brt = 0.35 + 0.65 * frac(u * 13.7);
                    acc += (0.58 * disc + 0.52 * rim * disc) * brt;
                }
            }
        }
    }
    return min(acc, 1.6);
}

// Deterministic cinema procedural lens dirt: multi-scale bokeh dust + fingerprint smudge + micro-scratches
float3 evalProceduralLensDirt(float2 uv, float aspect, float2 chromaOff) {
    float2 aspectVec = float2(aspect, 1.0);
    float2 q = (uv - 0.5) * aspectVec;

    // 1. Large soft bokeh dust discs + fine crisp micro-dust specks
    float macroDust = evalBokehDustLayer(q, 5.5, 0.56, 0.10, 0.28, 11.7);
    float microDust = evalBokehDustLayer(q + float2(0.37, -0.21), 19.0, 0.70, 0.045, 0.13, 73.1);

    // 2. Subtle fingerprint / lens-coating smudge via domain-warped 2-octave fBM
    float2 swirl = q * 3.1;
    float w1 = valueNoise2D(swirl + float2(4.2, 1.7));
    float w2 = valueNoise2D(swirl * 2.15 + float2(w1 * 1.4, -w1 * 1.1));
    float smudge = smoothstep(0.42, 0.88, 0.62 * w1 + 0.38 * w2);

    // 3. Sparse micro-scratches (anisotropic oriented hairlines)
    float2 sc1 = turn(q, 0.62) * float2(18.0, 1.8);
    float2 sc2 = turn(q, -0.94) * float2(22.0, 2.1);
    float scratch1 = pow(max(1e-6, valueNoise2D(sc1 + float2(9.1, 3.3))), 6.0);
    float scratch2 = pow(max(1e-6, valueNoise2D(sc2 + float2(-5.4, 7.2))), 6.5);
    float scratches = (scratch1 + scratch2) * 0.42;

    // Chromatic fringe across fine dust/smudge using radial chromaOff
    float2 qR = ((uv - chromaOff) - 0.5) * aspectVec;
    float2 qB = ((uv + chromaOff) - 0.5) * aspectVec;
    float fineR = evalBokehDustLayer(qR + float2(0.37, -0.21), 19.0, 0.70, 0.045, 0.13, 73.1);
    float fineB = evalBokehDustLayer(qB + float2(0.37, -0.21), 19.0, 0.70, 0.045, 0.13, 73.1);

    float baseField = macroDust * 0.58 + smudge * 0.24 + scratches;
    float3 dirt = float3(
        baseField + fineR * 0.62,
        baseField + microDust * 0.62,
        baseField + fineB * 0.62
    );
    // Warm-neutral cinema glass dust tint
    return dirt * float3(1.03, 1.00, 0.96);
}

float4 aul2_lens_stack(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target {
    float2 res = max(float2(1.0, 1.0), viewport.xy);
    float2 halfRes = res * 0.5;
    float aspect = res.x / res.y;
    float2 pix = pos.xy - halfRes;
    float2 axis = optics.xy - viewport.zw;
    float axisAngle = safe_atan2(axis.y, axis.x);

    float2 normSrc = viewport.zw / halfRes;
    float2 absNorm = abs(normSrc);
    float ovalDist = length(normSrc);
    float p8 = pow(pow(max(1e-6, absNorm.x), 8.0) + pow(max(1e-6, absNorm.y), 8.0) + 1e-12, 0.125);
    float rectSmoothDist = lerp(max(absNorm.x, absNorm.y), p8, 0.45);
    float eccentricity = saturate(ovalDist);

    // Cinema Dynamic Edge Triggering metrics (smooth C2 ramp near frame border & off-axis)
    float edgeProx = smoother01((rectSmoothDist - 0.55) / 0.48);
    float axisOff = smoother01((ovalDist - 0.38) / 0.68);
    float2 deltaLight = (pix - viewport.zw) / res.y;
    float dLight2 = dot(deltaLight, deltaLight);

    uint tw = 0u, th = 0u, layers = 0u;
    lensImages.GetDimensions(tw, th, layers);

    uint glass = 0u;
    bool disableProceduralDirt = false;
    float3 sum = float3(0.0, 0.0, 0.0);
    float broadGlow = 0.0;
    if (state.x > 0.0) {
        float4 prev = au2_sanitize_hdr(previous.Load(int3(int2(pos.xy), 0)));
        sum = prev.rgb;
        broadGlow = max(0.0, prev.a);
    }

    uint count = min(24u, (uint)max(0.0, floor(tint.a + 0.5)));
    [loop] for (uint i = 0u; i < count; ++i) {
        uint k = 8u * i;
        float4 head   = stack[k];
        float4 xy     = stack[k + 1u];
        float4 shape  = stack[k + 2u];
        float4 c      = stack[k + 3u];
        float4 c2     = stack[k + 4u];
        float4 arc    = stack[k + 5u];
        float4 detail = stack[k + 6u];
        float4 dyn    = stack[k + 7u];

        int kind = (int)head.x;
        uint key = (c.w >= 0.0 && c.w <= 65535.0) ? (uint)c.w : 0u;
        uint slot = key & 255u;
        glass = max(glass, key >> 8u);
        bool textured = slot > 0u && slot <= layers;

        // Decode packed optical flags in c2.w while preserving continuous [0,1] follow-axis values.
        float followAxis = saturate(c2.w);
        bool spectrumMode = false;
        bool ovalTrigger = false;
        bool steepTrigger = false;
        float trigOffset = 0.0;
        if (c2.w >= 1.5) {
            uint flags = (uint)floor(c2.w + 0.5);
            followAxis = float(flags & 1u);
            spectrumMode = (flags & 2u) != 0u;
            ovalTrigger = (flags & 4u) != 0u;
            steepTrigger = (flags & 8u) != 0u;
            if ((flags & 2048u) != 0u) disableProceduralDirt = true;
            uint encOff = (flags >> 4u) & 127u;
            if (encOff > 0u) {
                trigOffset = (encOff <= 60u) ? (float(encOff) * 0.01) : (-float(encOff - 64u) * 0.01);
            }
        }

        // Physically smooth C2 quintic Hermite dynamic trigger response across center / border bands.
        float trigRange = max(0.01, abs(dyn.w) * 0.01);
        float trigger = 0.0;
        if (dyn.w < 0.0) {
            float plateau = max(0.0, trigOffset);
            float outerR = max(plateau + 0.01, trigRange);
            float u = saturate((ovalDist - plateau) / max(0.01, outerR - plateau));
            trigger = 1.0 - smoother01(u);
        } else {
            float edgeMetric = ovalTrigger ? ovalDist : rectSmoothDist;
            float targetEdge = 1.0 - trigOffset;
            float bandWidth = (edgeMetric > targetEdge) ? (trigRange * 0.92) : trigRange;
            float u = saturate(abs(edgeMetric - targetEdge) / max(0.01, bandWidth));
            trigger = 1.0 - smoother01(u);
        }
        if (steepTrigger) trigger *= trigger;

        float rawPower = head.y + dyn.x * trigger;
        float power = ((head.y < 0.0 && dyn.x == 0.0) ? head.y : max(0.0, rawPower)) * 0.01;
        float size = max(0.0, head.z + dyn.y * trigger) * 0.01 * optics.w * res.y * 0.14;
        if (size < 0.01 || power == 0.0 || arc.x <= 0.0) continue;

        // Smooth cinema vignette edge flare boost (zero when power == 0, flicker-free)
        float edgeIntensityBoost = 1.0 + edgeProx * ((kind == 2 || kind == 6 || kind == 7 || kind == 12) ? 0.24 : 0.12);
        power *= edgeIntensityBoost;

        float trigActivity = trigger * saturate((abs(dyn.x) + abs(dyn.y)) * 0.01);
        float dispBoost = (1.0 + 0.65 * trigActivity) * (1.0 + 0.42 * edgeProx + 0.18 * axisOff);

        float2 center = viewport.zw + axis * head.w * 0.01 + float2(-axis.y, axis.x) * xy.x * 0.01 + xy.yz * res * 0.01;
        float rot = radians(xy.w + dyn.z * trigger) + state.w + followAxis * axisAngle;
        float2 stretch = abs(shape.xy) * 0.01;
        if (kind == 2) {
            // Anamorphic edge streak stretch near frame border
            stretch.x *= 1.0 + 0.22 * edgeProx + 0.12 * trigActivity;
        } else if (dyn.w >= 0.0 && (kind == 6 || kind == 7 || kind == 15)) {
            stretch.x *= 1.0 + 0.12 * trigActivity + 0.08 * edgeProx;
        }

        float2 span = max(float2(0.35, 0.35), size * stretch);
        float2 p = turn(pix - center, rot) / span;
        float aa = min(1.0, 1.0 / max(0.35, min(span.x, span.y)));
        float r = length(p);
        float a = safe_atan2(p.y, p.x);
        float t = max(0.01, abs(detail.x) * 0.01);
        float width = clamp(abs(detail.y) * 0.01, 0.005, 5.0);
        float n = clamp(round(detail.z), 1.0, 256.0);
        float invGamma = 1.0 / clamp(shape.z, 0.15, 5.0);

        float3 v = float3(0.0, 0.0, 0.0);
        float hue = saturate(r);
        bool preColored = false;

        [branch] if (kind == 1) {
            // Glow with 5-tap continuous spectral halo + subtle organic micro-diffraction corona
            float rr = max(0.0, r - 0.42 * aa);
            float gDisp = (0.018 + 0.024 * eccentricity) * dispBoost;
            float microRays = 0.92
                            + 0.045 * cos(a * 12.0 + 0.5 * sin(a * 5.0 + state.z * 0.3))
                            + 0.035 * cos(a * 29.0 - 0.9 + detail.w);
            float coronaMask = smoothstep(0.08, 0.45, rr) * exp2(-1.6 * rr);
            float angularMod = lerp(1.0, microRays, coronaMask);

            [unroll] for (int st = 0; st < 5; ++st) {
                float rk = rr * (1.0 - gDisp * kSpecU5[st]);
                float hotCore = 0.54 * exp2(-13.5 * rk * rk - 4.2 * rk);
                float mainBody = 0.54 * exp2(-3.7 * rk) / (1.0 + 1.75 * rk * rk);
                float wideHalo = 0.17 * exp2(-1.35 * rk) / (1.0 + 0.42 * rk * rk);
                v += (hotCore + mainBody * angularMod + wideHalo) * kSpecW5[st];
            }
            hue = saturate(rr * 0.65);
            broadGlow += max(0.0, power) * (0.36 * exp2(-0.85 * rr * rr) + 0.10 * exp2(-0.22 * dLight2));
        } else if (kind == 2) {
            // Anamorphic Streak with 5-tap longitudinal spectral dispersion & subtle optical coating ripple
            float angle = AUL2_PI / min(n, 16.0);
            float transverse = abs(sin(a - round(a / angle) * angle)) * r;
            float wCore = max(aa * 0.55, 0.020 * width);
            float wHalo = max(aa * 1.40, 0.095 * width);
            float sDisp = (0.018 + 0.024 * eccentricity) * dispBoost;
            float coating = 0.93 + 0.07 * cos(r * 9.5 + detail.w);
            [unroll] for (int st = 0; st < 5; ++st) {
                float rLen = (r / t) * (1.0 + sDisp * 1.65 * kSpecU5[st]);
                float coreBeam = exp2(-transverse / wCore - 1.75 * rLen);
                float haloBeam = 0.38 * exp2(-transverse / wHalo - 1.02 * rLen);
                v += (coreBeam + haloBeam) * coating * kSpecW5[st];
            }
            hue = saturate(r / max(0.25, t) * 0.75);
            broadGlow += max(0.0, power) * (0.20 * exp2(-transverse / max(0.18, wHalo * 2.5) - 0.65 * r / t) + 0.05 * exp2(-0.30 * dLight2));
        } else if (kind == 4 || kind == 14) {
            // Multi-Iris / Lens Orbs with 5-tap continuous spectral dispersion
            float repetitions = min(n, 48.0);
            uint repCount = (uint)clamp(round(repetitions), 1.0, 48.0);
            float2 travel = turn(axis, rot) / span;
            float elemDisp = (0.024 + 0.030 * eccentricity) * dispBoost;
            [loop] for (uint j = 0u; j < repCount; ++j) {
                float seed = detail.w + float(j) * 31.0;
                float f = randlens(seed), g = randlens(seed + 11.0);
                float2 dp = (kind == 4) ? travel * (2.0 * f - 1.0) * t : float2(f - 0.5, g - 0.5) * 6.0 * t;
                float rad = 0.05 + 0.45 * randlens(seed + 5.0);
                float2 pp = p - dp;
                if (max(abs(pp.x), abs(pp.y)) > rad * (1.0 + elemDisp) + aa * 1.5) continue;
                float idxT = (repCount > 1u) ? (float(j) / float(repCount - 1u)) : f;
                float subHue = saturate(lerp(idxT, g, 0.35));
                float3 subCol = colorMix(c.rgb, c2.rgb, subHue, spectrumMode);
                float3 subV;
                if (textured) {
                    subV = sampleIrisSpectral5(pp / rad, slot, elemDisp) * (0.25 + 0.75 * g);
                } else {
                    float2 q = pp / rad;
                    float subAA = min(1.0, aa / max(0.01, rad));
                    subV = evalIrisSpectral5(q, shape.w, arc.w, subAA, elemDisp) * (0.25 + 0.75 * g);
                }
                v += subCol * safePow3(subV, invGamma);
            }
            v *= min(3.0, sqrt(n / repetitions));
            preColored = true;
            broadGlow += max(0.0, power) * 0.06 * exp2(-0.35 * dLight2);
        } else if (kind == 6 || kind == 7 || kind == 12) {
            // Ring (6), Hoop (7), Caustic (12): Full 7-tap CIE continuous spectral dispersion
            float ring = 1.0, modulation = 1.0;
            if (kind == 12) {
                ring += 0.16 * cos(3.0 * a) + 0.075 * cos(5.0 * a + 0.7);
                modulation = 0.55 + 0.45 * sin(3.0 * a);
            } else if (kind == 7) {
                float c3 = abs(cos(3.0 * a));
                modulation = 0.42 + 0.58 * (c3 * c3 * c3 * c3);
                ring += 0.018 * cos(21.0 * a + state.z) + 0.008 * cos(7.0 * a - 0.5);
            }
            float band = max(aa, 0.24 * width);
            float rDisp = (0.026 + 0.034 * eccentricity) * dispBoost * (kind == 7 ? 1.50 : (kind == 12 ? 1.25 : 1.05));
            [unroll] for (int st = 0; st < 7; ++st) {
                float rk = r * (1.0 - rDisp * kSpecU7[st]);
                float dk = abs(rk - ring);
                float prof = exp2(-dk / band) * modulation;
                if (kind == 6) {
                    prof += 0.22 * exp2(-abs(rk - ring * 0.935) / (band * 2.1)) * modulation;
                } else if (kind == 7) {
                    prof += 0.34 * exp2(-abs(rk - 0.915) / max(aa, 0.022));
                    prof += 0.16 * exp2(-dk / (band * 2.6)) * modulation;
                } else {
                    prof += 0.36 * exp2(-abs(rk - ring * 0.955) / max(aa, band * 0.52)) * (0.45 + 0.55 * modulation);
                }
                v += prof * kSpecW7[st];
            }
            hue = saturate(0.5 + (r - ring) * (kind == 7 ? 2.5 : 3.0));
            broadGlow += max(0.0, power) * 0.07 * exp2(-0.30 * dLight2);
        } else if (kind == 15) {
            // Single Iris: Full 7-tap continuous spectral dispersion
            float iDisp = (0.024 + 0.030 * eccentricity) * dispBoost;
            if (textured) {
                if (max(abs(p.x), abs(p.y)) <= (1.0 + iDisp) + aa * 1.5) {
                    v = sampleIrisSpectral7(p, slot, iDisp);
                }
            } else {
                v = evalIrisSpectral7(p, shape.w, arc.w, aa, iDisp);
            }
            hue = saturate(r);
            broadGlow += max(0.0, power) * 0.06 * exp2(-0.35 * dLight2);
        } else {
            // Organic Asymmetric Starburst & Diffraction Spikes:
            // Shimmer (5), Glint (8), Sparkle (9), Spike Ball (11)
            // Dual-frequency angular harmonic modulation + smooth cell micro-ray jitter + chromatic tip falloff
            float phase = (a + AUL2_PI) * n * 0.15915494;
            float cell0 = floor(phase + 0.5);
            float noise0 = randlens(cell0 + detail.w);
            float noise1 = randlens(cell0 + 1.0 + detail.w);
            float cellJitter = randlens(cell0 * 1.6180339 + detail.w + 17.0);
            float pulse = abs(frac(phase + 0.5) - 0.5);

            // Dual-frequency harmonic asymmetry envelope (breaks mechanical radial symmetry)
            float dualHarm = 0.72
                           + 0.18 * cos(a * (n * 0.5 + 1.0) + detail.w * 0.37)
                           + 0.12 * sin(a * (n * 2.0 - 1.0) - state.z * 0.45 + 1.1)
                           + 0.08 * cos(3.0 * a + 0.7) * sin(5.0 * a - 0.4);
            float asymGain = clamp(dualHarm, 0.38, 1.32);

            // Micro-ray jitter in reach and sharpness
            float reach = t * (0.36 + 0.72 * noise0 + 0.18 * cellJitter) * lerp(0.82, 1.18, asymGain);
            float microWidth = width * (0.76 + 0.48 * noise1);
            float rayDisp = (0.022 + 0.028 * eccentricity) * dispBoost;

            // Chromatic tip falloff: warm core transitioning smoothly toward cool diffraction tips
            float tipFactor = saturate(r / max(0.12, reach));
            float3 tipTint = lerp(float3(1.10, 1.02, 0.91), float3(0.84, 0.97, 1.20), smoothstep(0.15, 0.95, tipFactor));

            [unroll] for (int st = 0; st < 5; ++st) {
                float rk = r * (1.0 - rayDisp * kSpecU5[st]);
                float prof = 0.0;
                if (kind == 5) {
                    // Shimmer: dual-frequency animated diffraction veil
                    float wave1 = abs(cos(a * n + noise0 * 7.0 + state.z));
                    float wave2 = abs(cos(a * (n * 1.5 + 2.0) - noise1 * 5.0 - state.z * 0.7));
                    float ray = (0.68 * wave1 * wave1 + 0.32 * wave2 * wave2) * (0.35 + 0.65 * noise0) * asymGain;
                    prof = (exp2(-rk / reach * 2.0) + 0.24 * exp2(-rk / (reach * 1.85))) * ray;
                } else if (kind == 8) {
                    // Glint: asymmetric star needles with soft diffraction sheath & warm nucleus
                    float needle = exp2(-rk * (1.9 / max(0.05, reach) + pulse * 46.0 / microWidth)) * asymGain;
                    float subNeedle = 0.45 * exp2(-rk * (2.6 / max(0.05, reach) + abs(frac(phase * 2.0 + 0.5) - 0.5) * 32.0 / microWidth));
                    float sheath = 0.24 * exp2(-rk * (1.35 / max(0.05, t) + pulse * 14.0 / width)) * asymGain;
                    float starCore = 0.28 * exp2(-7.5 * rk / max(0.08, t));
                    prof = needle + subNeedle + sheath + starCore;
                } else if (kind == 9) {
                    // Sparkle: organic twinkling micro-rays
                    float twinkle = 0.58 + 0.42 * sin(state.z * 3.0 + noise0 * 23.0 + cellJitter * 6.28);
                    prof = (exp2(-rk * (1.95 / max(0.05, reach) + pulse * 26.0 / microWidth))
                          + 0.24 * exp2(-rk * (1.28 / max(0.05, reach) + pulse * 10.0 / width))) * twinkle * asymGain;
                } else {
                    // Spike Ball (kind 11): multi-harmonic organic burst
                    float spikes = exp2(-rk * (1.55 / max(0.05, reach) + pulse * 16.0 / microWidth)) * (0.30 + 0.70 * noise0) * asymGain;
                    float nucleus = 0.30 * exp2(-6.0 * rk / max(0.1, t));
                    prof = spikes + nucleus;
                }
                v += prof * kSpecW5[st];
            }
            v *= tipTint;

            if (kind == 5)      hue = saturate(r / max(0.1, reach) * 0.65 + noise0 * 0.35);
            else if (kind == 8) hue = saturate(r / max(0.15, t) * 0.70);
            else if (kind == 9) hue = frac(noise0 + r * 0.22);
            else                hue = saturate(r / max(0.15, reach) * 0.80);

            broadGlow += max(0.0, power) * (0.14 * exp2(-1.2 * r * r) + 0.06 * exp2(-0.28 * dLight2));
        }

        float arcMask = 1.0;
        if (arc.x < 360.0) {
            float d = abs(frac((a - radians(arc.y)) * 0.15915494 + 0.5) - 0.5) * 360.0;
            float halfArc = max(0.01, arc.x * 0.5);
            float soft = max(1e-3, max(0.0, arc.z) * 0.9);
            float edge0 = max(0.0, halfArc - soft);
            float edge1 = max(edge0 + 1e-4, halfArc);
            arcMask = 1.0 - smoothstep(edge0, edge1, d);
        }

        float pClamped = clamp(power, -50.0, 50.0);
        if (preColored) {
            sum += pClamped * v * arcMask;
        } else {
            sum += pClamped * colorMix(c.rgb, c2.rgb, hue, spectrumMode) * safePow3(v * arcMask, invGamma);
        }
    }

    if (state.y < 0.5) {
        return float4(clamp(sum, -60000.0, 60000.0), clamp(broadGlow, 0.0, 60000.0));
    }

    // Cinema Lens Dirt / Micro-Dust Scattering Overlay (strictly light-driven; zero overhead when inactive)
    float3 posSum = max(float3(0.0, 0.0, 0.0), sum);
    float sumPeak = max(posSum.r, max(posSum.g, posSum.b));
    float dirtGate = max(broadGlow, sumPeak);

    [branch] if (dirtGate > 1e-4) {
        float2 dir = deltaLight * rsqrt(dLight2 + 1e-4);
        float2 chromaOff = dir * (0.0024 * saturate(sqrt(dLight2)));
        float edgeGraze = 1.0 + 0.45 * edgeProx;
        float proxCone = (0.54 * exp2(-2.4 * dLight2) + 0.18 * exp2(-0.55 * dLight2)) * edgeGraze;

        // Preserve local light chroma when dust scatters light
        float3 localTint = (sumPeak > 1e-4) ? (posSum / sumPeak) : float3(1.0, 1.0, 1.0);
        float3 scatterTint = lerp(float3(1.0, 1.0, 1.0), localTint, 0.78);
        float illumStrength = min(broadGlow, 6.0);
        float3 dirtIllum = scatterTint * (proxCone * min(illumStrength * 0.42, 1.45) + illumStrength * 0.12)
                         + posSum * 0.18;

        if (glass > 0u && glass <= layers) {
            uint gIdx = glass - 1u;
            float3 glassDirt;
            glassDirt.r = lensImages.SampleLevel(lensSampler, float3(saturate(uv - chromaOff), gIdx), 0.0).r;
            glassDirt.g = lensImages.SampleLevel(lensSampler, float3(uv, gIdx), 0.0).g;
            glassDirt.b = lensImages.SampleLevel(lensSampler, float3(saturate(uv + chromaOff), gIdx), 0.0).b;
            float3 glassBounce = posSum * 0.20 + scatterTint * (illumStrength * 0.14);
            sum += glassDirt * (proxCone + glassBounce);
            if (!disableProceduralDirt) {
                float3 procMicro = evalProceduralLensDirt(uv, aspect, chromaOff);
                sum += procMicro * dirtIllum * 0.10;
            }
        } else if (!disableProceduralDirt) {
            float3 procDirt = evalProceduralLensDirt(uv, aspect, chromaOff);
            sum += procDirt * dirtIllum * 0.22;
        }
    }

    // Filmic HDR Highlight Rolloff (soft-knee luminous white-gold desaturation & energy conservation)
    float3 hdr = min(float3(60000.0, 60000.0, 60000.0), max(float3(0.0, 0.0, 0.0), sum * tint.rgb * optics.z));
    hdr = au2_isfinite4(float4(hdr, 0.0)).xyz ? hdr : float3(0.0, 0.0, 0.0);

    float peak = max(hdr.r, max(hdr.g, hdr.b));
    float luma = dot(hdr, float3(0.2126, 0.7152, 0.0722));

    // Gentle ACES/AgX-inspired optical crosstalk inset matrix
    float3 inset = float3(
        0.92 * hdr.r + 0.05 * hdr.g + 0.03 * hdr.b,
        0.04 * hdr.r + 0.92 * hdr.g + 0.04 * hdr.b,
        0.02 * hdr.r + 0.05 * hdr.g + 0.93 * hdr.b
    );

    float kneeMix = smoothstep(0.55, 5.5, peak);
    float3 warmWhite = lerp(float3(1.04, 1.00, 0.94), float3(1.00, 1.00, 1.00), smoothstep(4.0, 16.0, peak));
    float3 desat = lerp(inset, warmWhite * peak, kneeMix * 0.72);
    float3 energy = lerp(hdr, desat, saturate(peak * 0.48));

    // Soft-knee Filmic shoulder: exact linear toe f'(0)=1 for delicate halos, smooth asymptotic rolloff < 1.0
    float3 num = energy * (1.0 + 0.22 * energy);
    float3 rgb = num / (1.0 + num);

    float coreWhite = smoothstep(2.2, 16.0, peak + luma * 0.55);
    float rgbLuma = dot(rgb, float3(0.2126, 0.7152, 0.0722));
    float3 finalCore = warmWhite * saturate(rgbLuma + 0.36 * coreWhite);
    rgb = saturate(lerp(rgb, finalCore, coreWhite * 0.58));

    return float4(rgb, max(rgb.x, max(rgb.y, rgb.z)));
}
