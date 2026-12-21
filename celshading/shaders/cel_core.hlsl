// ViceCel Core Shader (HLSL SM 5.0) — GTA VI Xbox Series S|X (1.0.2.1) / ViceHook D3D12 Frame Pass
// Implements:
//   1. Cel Shading (Toon / Anime): luminance-preserving stepped diffuse bands, soft/crisp band ramp,
//      anime shadow color shift, specular highlight step, directional edge rim light, and Sobel ink outlines.
//   2. Subsurface Scattering (Skin SSS): skin-chroma bilateral warm hemoglobin scatter across shadow terminators.
//   3. Emissive HDR Glow / Bloom: thresholded radial emissive halo respecting per-character emissive tint & boost.
//   4. Alpha Cutout Edge Refinement: subtle silhouette anti-aliasing on high-contrast hair/cutout cards.

Texture2D<float4> gSceneTex : register(t0);
SamplerState gLinearClamp : register(s0);

struct PedRegionGPU {
    float4 rect;          // uMin, vMin, uMax, vMax
    float4 celParams;     // x=celEnabled, y=celBands, z=celSmoothness, w=celRimStrength
    float4 shadowOutline; // xyz=celShadowTint, w=outlineStrength
    float4 sssParams;     // xyz=sssTint, w=sssStrength
    float4 emissiveParams;// xyz=emissiveTint, w=emissiveBoost
    float4 extraParams;   // x=depthMeters, y=sssRadius, z=alphaMode, w=alphaEdgeSmooth
};

cbuffer ViceCelConstants : register(b0) {
    float4 gScreenSize;      // x=width, y=height, z=1/width, w=1/height
    float4 gGlobalFlags;     // x=enabled, y=globalWorldCel, z=regionCount, w=isLinearTarget
    float4 gCelParams;       // x=bands, y=smoothness, z=rimStrength, w=outlineStrength
    float4 gCelShadowTint;   // xyz=shadowTint, w=outlineThreshold
    float4 gCelRimColor;     // xyz=rimColor, w=sssStrength
    float4 gOutlineColor;    // xyz=outlineColor, w=sssRadius
    float4 gSssTint;         // xyz=sssTint, w=emissiveBoost
    float4 gExtra;           // x=emissiveThreshold, y=alphaEdgeSmooth, z=0, w=0
    PedRegionGPU gRegions[16];
};

struct VSOut {
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

// Fullscreen triangle (no vertex buffer needed).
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

float3 toLinear(float3 c, float isLinear) {
    return isLinear > 0.5 ? c : pow(max(c, 0.0), 2.2);
}

float3 toTargetSpace(float3 c, float isLinear) {
    return isLinear > 0.5 ? c : pow(max(c, 0.0), 1.0 / 2.2);
}

// Smoothly detects warm organic skin tones so screen-space SSS warms skin terminators without smearing clothes/sky.
float skinLikelihood(float3 rgb) {
    float r = rgb.r, g = rgb.g, b = rgb.b;
    float cb = -0.168736 * r - 0.331264 * g + 0.5 * b;
    float cr =  0.5 * r - 0.418688 * g - 0.081312 * b;
    float warm = smoothstep(0.015, 0.085, cr) * (1.0 - smoothstep(0.24, 0.36, cr));
    float coolGuard = smoothstep(-0.18, -0.02, cb) * (1.0 - smoothstep(0.05, 0.14, cb));
    float notDark = smoothstep(0.03, 0.14, luma(rgb));
    float notBlown = 1.0 - smoothstep(0.88, 1.05, luma(rgb));
    return saturate(warm * coolGuard * notDark * notBlown);
}

// Smooth rounded-ellipse mask inside a projected ped screen rect [u0,v0,u1,v1] so custom ped shading has zero hard box edges.
float pedMask(float2 uv, float4 rect) {
    float2 center = 0.5 * (rect.xy + rect.zw);
    float2 halfExt = max(0.5 * (rect.zw - rect.xy), float2(1e-4, 1e-4));
    float2 d = abs(uv - center) / halfExt;
    float dist = length(max(d - float2(0.55, 0.65), 0.0)) / 0.45;
    float inside = step(rect.x, uv.x) * step(uv.x, rect.z) * step(rect.y, uv.y) * step(uv.y, rect.w);
    return inside * (1.0 - smoothstep(0.65, 1.05, dist));
}

// Smooth stepped toon/anime quantization preserving hue while shifting dark bands toward anime shadow tint.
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
    float brightNeighbor
) {
    float y = max(luma(col), 1e-4);
    float3 chroma = col / y;

    // Preserve highlight dynamic range while stepping mid/shadow diffuse luminance into crisp anime bands.
    float yClamped = saturate(y);
    float scaled = yClamped * bands;
    float bandIdx = floor(scaled);
    float bandFrac = frac(scaled);
    float soft = clamp(smoothness, 0.01, 0.45);
    float stepped = (bandIdx + smoothstep(0.5 - soft, 0.5 + soft, bandFrac)) / bands;
    // Gently lift lowest band so shadows stay stylized and readable (classic anime look).
    float toonY = lerp(stepped, yClamped, 0.14);
    if (y > 1.0) toonY += (y - 1.0); // keep HDR specular/emissive intact

    // Anime shadow tinting: shift shadow bands subtly toward shadowTint while keeping lit bands pure.
    float shadowWeight = 1.0 - smoothstep(0.18, 0.62, toonY);
    float3 tintedChroma = lerp(chroma, chroma * shadowTint, shadowWeight * 0.68);
    // Slight anime saturation boost in midtones.
    float3 toonCol = tintedChroma * toonY;
    float midMask = smoothstep(0.12, 0.35, toonY) * (1.0 - smoothstep(0.75, 0.98, toonY));
    toonCol = lerp(float3(toonY, toonY, toonY), toonCol, 1.0 + 0.14 * midMask);

    // Stylized anime specular pop on bright surfaces.
    float specStep = smoothstep(0.78, 0.86, yClamped) * 0.12;
    toonCol += specStep * lerp(float3(1.0, 1.0, 1.0), chroma, 0.35);

    // Anime rim light along bright silhouette edges.
    float rimFactor = saturate((brightNeighbor - y) * 3.5) * smoothstep(0.06, 0.28, edgeMag) * rimStrength;
    toonCol += rimColor * rimFactor * 0.45;

    // Sobel anime ink outlines.
    float ink = smoothstep(outlineThresh, outlineThresh + 0.14, edgeMag) * saturate(outlineStrength);
    toonCol = lerp(toonCol, outlineColor * (0.35 + 0.65 * toonY), ink * 0.85);
    return max(toonCol, 0.0);
}

float4 PSMain(VSOut inp) : SV_TARGET {
    float4 raw = gSceneTex.Sample(gLinearClamp, inp.uv);
    if (gGlobalFlags.x < 0.5) return raw;

    float isLinear = gGlobalFlags.w;
    float3 center = toLinear(raw.rgb, isLinear);
    float2 texel = gScreenSize.zw;

    // Resolve effective parameters (global world vs closest/strongest overlapping custom ped region).
    float celWeight = gGlobalFlags.y > 0.5 ? 1.0 : 0.0;
    float bands = gCelParams.x;
    float smoothness = gCelParams.y;
    float rimStrength = gCelParams.z;
    float outlineStrength = gCelParams.w;
    float outlineThresh = gCelShadowTint.w;
    float3 shadowTint = gCelShadowTint.xyz;
    float sssStrength = gGlobalFlags.y > 0.5 ? gCelRimColor.w : 0.0;
    float sssRadius = gOutlineColor.w;
    float3 sssTint = gSssTint.xyz;
    float emissiveBoost = gGlobalFlags.y > 0.5 ? gSssTint.w : 0.0;
    float3 emissiveTint = float3(1.0, 1.0, 1.0);
    float alphaEdge = gExtra.y;
    float pedOverrideWeight = 0.0;

    int count = min((int)gGlobalFlags.z, 16);
    [loop]
    for (int i = 0; i < count; ++i) {
        float m = pedMask(inp.uv, gRegions[i].rect);
        if (m > pedOverrideWeight) {
            pedOverrideWeight = m;
            if (gRegions[i].celParams.x > 0.5) {
                celWeight = max(celWeight, m);
                bands = lerp(bands, gRegions[i].celParams.y, m);
                smoothness = lerp(smoothness, gRegions[i].celParams.z, m);
                rimStrength = lerp(rimStrength, gRegions[i].celParams.w, m);
                shadowTint = lerp(shadowTint, gRegions[i].shadowOutline.xyz, m);
                outlineStrength = lerp(outlineStrength, gRegions[i].shadowOutline.w, m);
            }
            if (gRegions[i].sssParams.w > 0.01) {
                sssStrength = max(sssStrength, gRegions[i].sssParams.w * m);
                sssTint = lerp(sssTint, gRegions[i].sssParams.xyz, m);
                sssRadius = lerp(sssRadius, max(0.8, gRegions[i].extraParams.y * 3.0), m);
            }
            if (gRegions[i].emissiveParams.w > 0.01) {
                emissiveBoost = max(emissiveBoost, gRegions[i].emissiveParams.w * m);
                emissiveTint = lerp(emissiveTint, gRegions[i].emissiveParams.xyz, m);
            }
            if (gRegions[i].extraParams.z >= 0.5) {
                alphaEdge = max(alphaEdge, gRegions[i].extraParams.w * m);
            }
        }
    }

    if (celWeight < 0.005 && sssStrength < 0.005 && emissiveBoost < 0.005 && alphaEdge < 0.005) {
        return raw;
    }

    // 3x3 neighborhood sample for Sobel ink outlines, rim gradient, and alpha cutout edge smoothing.
    float3 sTL = toLinear(gSceneTex.Sample(gLinearClamp, inp.uv + texel * float2(-1, -1)).rgb, isLinear);
    float3 sTC = toLinear(gSceneTex.Sample(gLinearClamp, inp.uv + texel * float2( 0, -1)).rgb, isLinear);
    float3 sTR = toLinear(gSceneTex.Sample(gLinearClamp, inp.uv + texel * float2( 1, -1)).rgb, isLinear);
    float3 sML = toLinear(gSceneTex.Sample(gLinearClamp, inp.uv + texel * float2(-1,  0)).rgb, isLinear);
    float3 sMR = toLinear(gSceneTex.Sample(gLinearClamp, inp.uv + texel * float2( 1,  0)).rgb, isLinear);
    float3 sBL = toLinear(gSceneTex.Sample(gLinearClamp, inp.uv + texel * float2(-1,  1)).rgb, isLinear);
    float3 sBC = toLinear(gSceneTex.Sample(gLinearClamp, inp.uv + texel * float2( 0,  1)).rgb, isLinear);
    float3 sBR = toLinear(gSceneTex.Sample(gLinearClamp, inp.uv + texel * float2( 1,  1)).rgb, isLinear);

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

    // 1. Alpha Cutout Edge Anti-Aliasing (softens aliased alpha-test stair-stepping on hair/lace edges).
    if (alphaEdge > 0.01 && edgeMag > 0.14) {
        float3 avg4 = 0.25 * (sTC + sBC + sML + sMR);
        float blend = saturate((edgeMag - 0.14) * 1.4) * alphaEdge * 0.35;
        result = lerp(result, avg4, blend);
    }

    // 2. Subsurface Scattering (Skin SSS): bilateral warm scatter across skin shadow terminators.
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
                float3 nCol = toLinear(gSceneTex.Sample(gLinearClamp, inp.uv + texel * kOffsets[k] * rad).rgb, isLinear);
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

    // 3. Cel Shading (Toon / Anime): quantized lighting bands + rim light + ink outline.
    if (celWeight > 0.005) {
        float3 celled = applyCelShading(
            result,
            max(2.0, bands),
            smoothness,
            shadowTint,
            rimStrength,
            gCelRimColor.xyz,
            edgeMag,
            outlineStrength,
            outlineThresh,
            gOutlineColor.xyz,
            brightNeighbor
        );
        result = lerp(result, celled, celWeight);
    }

    // 4. Emissive HDR Bloom / Glow pass.
    if (emissiveBoost > 0.01) {
        float thresh = max(0.35, gExtra.x);
        float3 glow = float3(0.0, 0.0, 0.0);
        static const float2 kBloom[8] = {
            float2( 2.0,  0.0), float2(-2.0,  0.0), float2( 0.0,  2.0), float2( 0.0, -2.0),
            float2( 3.0,  3.0), float2(-3.0,  3.0), float2( 3.0, -3.0), float2(-3.0, -3.0)
        };
        [unroll]
        for (int b = 0; b < 8; ++b) {
            float3 tap = toLinear(gSceneTex.Sample(gLinearClamp, inp.uv + texel * kBloom[b]).rgb, isLinear);
            float over = max(luma(tap) - thresh, 0.0);
            glow += tap * over;
        }
        glow *= (0.125 * 0.55 * emissiveBoost);
        result += glow * emissiveTint;
    }

    return float4(toTargetSpace(max(result, 0.0), isLinear), raw.a);
}
