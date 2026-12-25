// ViceCel Core Shader v2.1 (HLSL SM 5.0) — GTA VI Xbox Series S|X (1.0.2.1) / ViceHook D3D12 Frame Pass
// Implements:
//   1. Cel Shading (Toon / Anime) & Hybrid PBR+Cel: 256x4 Toon Ramp LUT (t1) + analytic fallback,
//      per-ped anime shadow tint, specular step, custom Rim Light color, and depth-attenuated Ink Outlines.
//   2. PBR Clearcoat & Specular Micro-Contrast: energy-conserving grazing Fresnel sheen & specular lift.
//   3. Subsurface Scattering (Skin SSS): skin-chroma bilateral warm hemoglobin scatter across terminators.
//   4. Emissive HDR Glow / Bloom: thresholded radial emissive halo respecting per-character tint & boost.
//   5. Alpha Cutout Edge Refinement: gated silhouette anti-aliasing (zero HUD/world blur in Custom Peds mode).
//   6. Full SDR (sRGB), Linear RTV, HDR10 (ST.2084 PQ), and scRGB (FP16) swapchain color-space fidelity.

Texture2D<float4> gSceneTex : register(t0);
Texture2D<float4> gToonRampTex : register(t1);
SamplerState gLinearClamp : register(s0);

struct PedRegionGPU {
    float4 rect;           // uMin, vMin, uMax, vMax
    float4 celParams;      // x=celMode (0=PBR,1=Cel,2=Hybrid), y=celBands, z=celSmoothness, w=celRimStrength
    float4 shadowOutline;  // xyz=celShadowTint, w=outlineStrength
    float4 sssParams;      // xyz=sssTint, w=sssStrength
    float4 emissiveParams; // xyz=emissiveTint, w=emissiveBoost
    float4 extraParams;    // x=depthMeters, y=sssRadius, z=alphaMode, w=alphaEdgeSmooth
    float4 rimAndSpec;     // xyz=rimColor, w=pbrSpecular
    float4 outlineAndCoat; // xyz=outlineColor, w=clearcoat
};

cbuffer ViceCelConstants : register(b0) {
    float4 gScreenSize;      // x=width, y=height, z=1/width, w=1/height
    float4 gGlobalFlags;     // x=enabled, y=globalWorldCel, z=regionCount, w=colorSpace (0=sRGB,1=Linear,2=HDR10,3=scRGB)
    float4 gCelParams;       // x=bands, y=smoothness, z=rimStrength, w=outlineStrength
    float4 gCelShadowTint;   // xyz=shadowTint, w=outlineThreshold
    float4 gCelRimColor;     // xyz=rimColor, w=sssStrength
    float4 gOutlineColor;    // xyz=outlineColor, w=sssRadius
    float4 gSssTint;         // xyz=sssTint, w=emissiveBoost
    float4 gExtra;           // x=emissiveThreshold, y=alphaEdgeSmooth, z=useToonRampLut, w=timeSec
    PedRegionGPU gRegions[16];
};

struct VSOut {
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

VSOut VSMain(uint vid : SV_VertexID) {
    VSOut o;
    float2 p = float2((vid << 1) & 2, vid & 2);
    o.pos = float4(p * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    o.uv = p;
    return o;
}

float luma(float3 c) {
    return dot(c, float3(0.2126, 0.7152, 0.0722));
}

// ST.2084 PQ EOTF / OETF for HDR10 R10G10B10A2_UNORM backbuffers (normalized to SDR-equivalent 200-nit white).
float3 pqToLinear(float3 pq) {
    const float m1 = 0.1593017578125;
    const float m2 = 78.84375;
    const float c1 = 0.8359375;
    const float c2 = 18.8515625;
    const float c3 = 18.6875;
    float3 p = pow(max(pq, 0.0), 1.0 / m2);
    float3 num = max(p - c1, 0.0);
    float3 den = max(c2 - c3 * p, 1e-5);
    return pow(num / den, 1.0 / m1) * 50.0; // 10000 nits / 200 nit paper white
}

float3 linearToPq(float3 lin) {
    const float m1 = 0.1593017578125;
    const float m2 = 78.84375;
    const float c1 = 0.8359375;
    const float c2 = 18.8515625;
    const float c3 = 18.6875;
    float3 y = pow(max(lin / 50.0, 0.0), m1);
    return pow((c1 + c2 * y) / (1.0 + c3 * y), m2);
}

float3 toLinear(float3 c, float colorSpace) {
    if (colorSpace > 2.5) return c;                    // scRGB FP16 (already linear, preserve extended gamut)
    if (colorSpace > 1.5) return pqToLinear(c);        // HDR10 PQ
    if (colorSpace > 0.5) return c;                    // Hardware sRGB RTV (already linear)
    return pow(max(c, 0.0), 2.2);                      // 8-bit UNORM sRGB
}

float3 toTargetSpace(float3 c, float colorSpace) {
    if (colorSpace > 2.5) return c;                    // scRGB FP16 (do NOT clip wide gamut)
    if (colorSpace > 1.5) return linearToPq(max(c, 0.0));
    if (colorSpace > 0.5) return max(c, 0.0);
    return pow(max(c, 0.0), 1.0 / 2.2);
}

float skinLikelihood(float3 rgb) {
    float3 c = saturate(rgb);
    float r = c.r, g = c.g, b = c.b;
    float cb = -0.168736 * r - 0.331264 * g + 0.5 * b;
    float cr =  0.5 * r - 0.418688 * g - 0.081312 * b;
    float warm = smoothstep(0.015, 0.085, cr) * (1.0 - smoothstep(0.24, 0.36, cr));
    float coolGuard = smoothstep(-0.18, -0.02, cb) * (1.0 - smoothstep(0.05, 0.14, cb));
    float notDark = smoothstep(0.03, 0.14, luma(c));
    float notBlown = 1.0 - smoothstep(0.88, 1.05, luma(c));
    return saturate(warm * coolGuard * notDark * notBlown);
}

float pedMask(float2 uv, float4 rect) {
    float2 center = 0.5 * (rect.xy + rect.zw);
    float2 halfExt = max(0.5 * (rect.zw - rect.xy), float2(1e-4, 1e-4));
    float2 d = abs(uv - center) / halfExt;
    float dist = length(max(d - float2(0.55, 0.65), 0.0)) / 0.45;
    float inside = step(rect.x, uv.x) * step(uv.x, rect.z) * step(rect.y, uv.y) * step(uv.y, rect.w);
    return inside * (1.0 - smoothstep(0.65, 1.05, dist));
}

float3 applyCelShading(
    float3 col,
    float bands,
    float smoothness,
    float3 shadowTint,
    float rimStrength,
    float3 rimColor,
    float edgeMag,
    float outlineStrength,
    float outlineThresh,
    float3 outlineColor,
    float brightNeighbor,
    float useLut
) {
    float y = max(luma(col), 1e-4);
    float3 chroma = col / y;
    float yClamped = saturate(y);

    float toonY;
    float shadowWeight;
    float specStep;

    if (useLut > 0.5) {
        // Sample 256x4 Toon Ramp LUT (row 0=2 bands, row 1=3 bands, row 2=4 bands, row 3=5 bands).
        float rowV = saturate((clamp(bands, 2.0, 5.0) - 2.0) / 3.0);
        rowV = (rowV * 3.0 + 0.5) / 4.0;
        float4 ramp = gToonRampTex.SampleLevel(gLinearClamp, float2(yClamped, rowV), 0.0);
        // Blend LUT curve gently with analytic smoothness so F3 smoothness sliders remain responsive.
        float scaled = yClamped * bands;
        float soft = clamp(smoothness, 0.01, 0.45);
        float analytic = lerp((floor(scaled) + smoothstep(0.5 - soft, 0.5 + soft, frac(scaled))) / bands, yClamped, 0.14);
        toonY = lerp(ramp.r, analytic, 0.25);
        shadowWeight = ramp.g;
        specStep = ramp.b * 0.12;
    } else {
        float scaled = yClamped * bands;
        float soft = clamp(smoothness, 0.01, 0.45);
        float stepped = (floor(scaled) + smoothstep(0.5 - soft, 0.5 + soft, frac(scaled))) / bands;
        toonY = lerp(stepped, yClamped, 0.14);
        shadowWeight = 1.0 - smoothstep(0.18, 0.62, toonY);
        specStep = smoothstep(0.78, 0.86, yClamped) * 0.12;
    }
    if (y > 1.0) toonY += (y - 1.0); // preserve HDR highlights & emissive

    float3 tintedChroma = lerp(chroma, chroma * shadowTint, shadowWeight * 0.68);
    float3 toonCol = tintedChroma * toonY;
    float midMask = smoothstep(0.12, 0.35, toonY) * (1.0 - smoothstep(0.75, 0.98, toonY));
    toonCol = lerp(float3(toonY, toonY, toonY), toonCol, 1.0 + 0.14 * midMask);
    toonCol += specStep * lerp(float3(1.0, 1.0, 1.0), chroma, 0.35);

    float rimFactor = saturate((brightNeighbor - y) * 3.5) * smoothstep(0.06, 0.28, edgeMag) * rimStrength;
    toonCol += rimColor * rimFactor * 0.45;

    float ink = smoothstep(outlineThresh, outlineThresh + 0.14, edgeMag) * saturate(outlineStrength);
    toonCol = lerp(toonCol, outlineColor * (0.35 + 0.65 * toonY), ink * 0.85);
    return max(toonCol, 0.0);
}

float4 PSMain(VSOut inp) : SV_TARGET {
    float4 raw = gSceneTex.Sample(gLinearClamp, inp.uv);
    if (gGlobalFlags.x < 0.5) return raw;

    float colorSpace = gGlobalFlags.w;
    float2 texel = gScreenSize.zw;
    bool globalOn = gGlobalFlags.y > 0.5;

    float celWeight = globalOn ? 1.0 : 0.0;
    float bands = gCelParams.x;
    float smoothness = gCelParams.y;
    float rimStrength = gCelParams.z;
    float outlineStrength = gCelParams.w;
    float outlineThresh = gCelShadowTint.w;
    float3 shadowTint = gCelShadowTint.xyz;
    float3 rimColor = gCelRimColor.xyz;
    float3 outlineColor = gOutlineColor.xyz;
    float sssStrength = globalOn ? gCelRimColor.w : 0.0;
    float sssRadius = gOutlineColor.w;
    float3 sssTint = gSssTint.xyz;
    float emissiveBoost = globalOn ? gSssTint.w : 0.0;
    float3 emissiveTint = float3(1.0, 1.0, 1.0);
    // Gate alphaEdge by globalOn so Custom Peds mode never blurs the world or HUD!
    float alphaEdge = globalOn ? gExtra.y : 0.0;
    float pbrSpec = 0.0;
    float clearcoat = 0.0;

    // Pick the single strongest / nearest overlapping ped region to prevent cross-ped parameter bleed.
    int bestIdx = -1;
    float bestWeight = 0.0;
    float bestDepth = 1e6;
    int count = min((int)gGlobalFlags.z, 16);
    [loop]
    for (int i = 0; i < count; ++i) {
        float m = pedMask(inp.uv, gRegions[i].rect);
        if (m > 0.005) {
            float d = gRegions[i].extraParams.x;
            if (m > bestWeight + 0.05 || (abs(m - bestWeight) <= 0.05 && d < bestDepth)) {
                bestWeight = m;
                bestDepth = d;
                bestIdx = i;
            }
        }
    }

    if (bestIdx >= 0) {
        PedRegionGPU reg = gRegions[bestIdx];
        float m = bestWeight;
        // Attenuate outline strength gently at far camera distances so distant peds stay clean.
        float distFade = saturate(1.18 - reg.extraParams.x * 0.025);
        if (reg.celParams.x > 0.5) {
            // celParams.x == 2.0 denotes Hybrid PBR + Cel (blend 62% anime cel with 38% realistic PBR)
            float hybridBlend = (reg.celParams.x > 1.5) ? 0.62 : 1.0;
            celWeight = max(celWeight, m * hybridBlend);
            bands = lerp(bands, reg.celParams.y, m);
            smoothness = lerp(smoothness, reg.celParams.z, m);
            rimStrength = lerp(rimStrength, reg.celParams.w, m);
            shadowTint = lerp(shadowTint, reg.shadowOutline.xyz, m);
            outlineStrength = lerp(outlineStrength, reg.shadowOutline.w * distFade, m);
            rimColor = lerp(rimColor, reg.rimAndSpec.xyz, m);
            outlineColor = lerp(outlineColor, reg.outlineAndCoat.xyz, m);
        }
        if (reg.sssParams.w > 0.01) {
            sssStrength = max(sssStrength, reg.sssParams.w * m);
            sssTint = lerp(sssTint, reg.sssParams.xyz, m);
            sssRadius = lerp(sssRadius, max(0.8, reg.extraParams.y * 3.0), m);
        }
        if (reg.emissiveParams.w > 0.01) {
            emissiveBoost = max(emissiveBoost, reg.emissiveParams.w * m);
            emissiveTint = lerp(emissiveTint, reg.emissiveParams.xyz, m);
        }
        if (reg.extraParams.z >= 0.5) {
            alphaEdge = max(alphaEdge, reg.extraParams.w * m);
        }
        pbrSpec = max(pbrSpec, reg.rimAndSpec.w * m);
        clearcoat = max(clearcoat, reg.outlineAndCoat.w * m);
    }

    // Exact zero-overhead passthrough for all untouched world & HUD pixels in Custom Peds mode.
    if (celWeight < 0.005 && sssStrength < 0.005 && emissiveBoost < 0.005 && alphaEdge < 0.005 &&
        clearcoat < 0.02 && pbrSpec < 0.45) {
        return raw;
    }

    float3 center = toLinear(raw.rgb, colorSpace);
    float3 sTL = toLinear(gSceneTex.Sample(gLinearClamp, inp.uv + texel * float2(-1, -1)).rgb, colorSpace);
    float3 sTC = toLinear(gSceneTex.Sample(gLinearClamp, inp.uv + texel * float2( 0, -1)).rgb, colorSpace);
    float3 sTR = toLinear(gSceneTex.Sample(gLinearClamp, inp.uv + texel * float2( 1, -1)).rgb, colorSpace);
    float3 sML = toLinear(gSceneTex.Sample(gLinearClamp, inp.uv + texel * float2(-1,  0)).rgb, colorSpace);
    float3 sMR = toLinear(gSceneTex.Sample(gLinearClamp, inp.uv + texel * float2( 1,  0)).rgb, colorSpace);
    float3 sBL = toLinear(gSceneTex.Sample(gLinearClamp, inp.uv + texel * float2(-1,  1)).rgb, colorSpace);
    float3 sBC = toLinear(gSceneTex.Sample(gLinearClamp, inp.uv + texel * float2( 0,  1)).rgb, colorSpace);
    float3 sBR = toLinear(gSceneTex.Sample(gLinearClamp, inp.uv + texel * float2( 1,  1)).rgb, colorSpace);

    float lTL = luma(sTL), lTC = luma(sTC), lTR = luma(sTR);
    float lML = luma(sML), lMC = luma(center), lMR = luma(sMR);
    float lBL = luma(sBL), lBC = luma(sBC), lBR = luma(sBR);

    float gx = -lTL - 2.0 * lML - lBL + lTR + 2.0 * lMR + lBR;
    float gy = -lTL - 2.0 * lTC - lTR + lBL + 2.0 * lBC + lBR;
    float3 cgx = -sML + sMR;
    float3 cgy = -sTC + sBC;
    float edgeMag = sqrt(gx * gx + gy * gy) * 0.55 + (length(cgx) + length(cgy)) * 0.25;
    float brightNeighbor = max(max(max(lTC, lBC), max(lML, lMR)), lMC);

    float3 result = center;

    if (alphaEdge > 0.01 && edgeMag > 0.14) {
        float3 avg4 = 0.25 * (sTC + sBC + sML + sMR);
        float blend = saturate((edgeMag - 0.14) * 1.4) * alphaEdge * 0.35;
        result = lerp(result, avg4, blend);
    }

    // PBR Clearcoat grazing sheen & specular micro-contrast (active for glossy/metallic/clearcoat & Hybrid peds).
    if (clearcoat > 0.02 || pbrSpec > 0.45) {
        float specPeak = smoothstep(0.42, 0.92, lMC) * max(0.0, pbrSpec - 0.35);
        result += result * specPeak * 0.24;
        if (clearcoat > 0.02) {
            float coatSheen = smoothstep(0.04, 0.24, edgeMag) * (0.35 + 0.65 * smoothstep(0.25, 0.85, brightNeighbor)) * clearcoat;
            result += float3(1.0, 0.99, 0.98) * coatSheen * 0.28;
        }
    }

    if (sssStrength > 0.01) {
        float skin = skinLikelihood(result);
        if (skin > 0.02) {
            float rad = clamp(sssRadius, 0.5, 4.0);
            float3 acc = result;
            float wSum = 1.0;
            static const float2 kOffsets[4] = {
                float2( 1.0,  0.5), float2(-1.0, -0.5),
                float2(-0.5,  1.0), float2( 0.5, -1.0)
            };
            [unroll]
            for (int k = 0; k < 4; ++k) {
                float3 nCol = toLinear(gSceneTex.Sample(gLinearClamp, inp.uv + texel * kOffsets[k] * rad).rgb, colorSpace);
                float diff = length(nCol - result);
                float w = exp(-diff * 6.5) * (0.4 + 0.6 * skinLikelihood(nCol));
                acc += nCol * w;
                wSum += w;
            }
            float3 blurred = acc / wSum;
            float terminator = smoothstep(0.06, 0.48, luma(blurred)) * (1.0 - smoothstep(0.45, 0.85, luma(result)));
            float3 warmScatter = max(blurred - result * 0.72, 0.0) * sssTint;
            result = lerp(result, blurred * lerp(float3(1, 1, 1), sssTint, 0.18), skin * saturate(sssStrength) * 0.35);
            result += warmScatter * (0.55 + 0.85 * terminator) * skin * saturate(sssStrength) * 0.55;
        }
    }

    if (celWeight > 0.005) {
        float3 celled = applyCelShading(
            result, max(2.0, bands), smoothness, shadowTint,
            rimStrength, rimColor, edgeMag,
            outlineStrength, outlineThresh, outlineColor, brightNeighbor, gExtra.z);
        result = lerp(result, celled, celWeight);
    }

    if (emissiveBoost > 0.01) {
        float thresh = max(0.35, gExtra.x);
        float3 glow = float3(0.0, 0.0, 0.0);
        static const float2 kBloom[8] = {
            float2( 2.0,  0.0), float2(-2.0,  0.0), float2( 0.0,  2.0), float2( 0.0, -2.0),
            float2( 3.0,  3.0), float2(-3.0,  3.0), float2( 3.0, -3.0), float2(-3.0, -3.0)
        };
        [unroll]
        for (int b = 0; b < 8; ++b) {
            float3 tap = toLinear(gSceneTex.Sample(gLinearClamp, inp.uv + texel * kBloom[b]).rgb, colorSpace);
            float over = max(luma(tap) - thresh, 0.0);
            glow += tap * over;
        }
        glow *= (0.125 * 0.55 * emissiveBoost);
        result += glow * emissiveTint;
    }

    return float4(toTargetSpace(result, colorSpace), raw.a);
}
