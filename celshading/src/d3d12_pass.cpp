#include "d3d12_pass.h"

#ifndef VP_UNIT_TEST
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <d3dcompiler.h>

#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

#include "main.h"

namespace vicecel {

namespace {

template <typename T>
void safeRelease(T*& p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

using D3DCompileFn = HRESULT(WINAPI*)(
    LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*,
    LPCSTR, LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**);

D3DCompileFn loadD3DCompile() {
    static D3DCompileFn fn = nullptr;
    static bool tried = false;
    if (tried) return fn;
    tried = true;
    for (const wchar_t* name : {L"d3dcompiler_47.dll", L"d3dcompiler_46.dll", L"d3dcompiler_43.dll"}) {
        HMODULE m = GetModuleHandleW(name);
        if (!m) m = LoadLibraryW(name);
        if (m) {
            fn = reinterpret_cast<D3DCompileFn>(GetProcAddress(m, "D3DCompile"));
            if (fn) return fn;
        }
    }
    return nullptr;
}

DXGI_FORMAT concreteFormatFor(DXGI_FORMAT fmt) {
    switch (fmt) {
    case DXGI_FORMAT_R8G8B8A8_TYPELESS: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_TYPELESS: return DXGI_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_R10G10B10A2_TYPELESS: return DXGI_FORMAT_R10G10B10A2_UNORM;
    case DXGI_FORMAT_R16G16B16A16_TYPELESS: return DXGI_FORMAT_R16G16B16A16_FLOAT;
    default: return fmt;
    }
}

// Split into two string literals well below MSVC's 16,380-byte literal cap (C2026).
const char* kEmbeddedHlslPart1 = R"HLSL(
Texture2D<float4> gSceneTex : register(t0);
Texture2D<float4> gToonRampTex : register(t1);
SamplerState gLinearClamp : register(s0);

struct PedRegionGPU {
    float4 rect;
    float4 celParams;
    float4 shadowOutline;
    float4 sssParams;
    float4 emissiveParams;
    float4 extraParams;
    float4 rimAndSpec;
    float4 outlineAndCoat;
};

cbuffer ViceCelConstants : register(b0) {
    float4 gScreenSize;
    float4 gGlobalFlags;
    float4 gCelParams;
    float4 gCelShadowTint;
    float4 gCelRimColor;
    float4 gOutlineColor;
    float4 gSssTint;
    float4 gExtra;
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

float luma(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }

float3 pqToLinear(float3 pq) {
    const float m1 = 0.1593017578125;
    const float m2 = 78.84375;
    const float c1 = 0.8359375;
    const float c2 = 18.8515625;
    const float c3 = 18.6875;
    float3 p = pow(max(pq, 0.0), 1.0 / m2);
    float3 num = max(p - c1, 0.0);
    float3 den = max(c2 - c3 * p, 1e-5);
    return pow(num / den, 1.0 / m1) * 50.0;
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
    if (colorSpace > 2.5) return c;
    if (colorSpace > 1.5) return pqToLinear(c);
    if (colorSpace > 0.5) return c;
    return pow(max(c, 0.0), 2.2);
}

float3 toTargetSpace(float3 c, float colorSpace) {
    if (colorSpace > 2.5) return c;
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
    float3 col, float bands, float smoothness, float3 shadowTint,
    float rimStrength, float3 rimColor, float edgeMag,
    float outlineStrength, float outlineThresh, float3 outlineColor,
    float brightNeighbor, float useLut
) {
    float y = max(luma(col), 1e-4);
    float3 chroma = col / y;
    float yClamped = saturate(y);
    float toonY;
    float shadowWeight;
    float specStep;
    if (useLut > 0.5) {
        float rowV = saturate((clamp(bands, 2.0, 5.0) - 2.0) / 3.0);
        rowV = (rowV * 3.0 + 0.5) / 4.0;
        float4 ramp = gToonRampTex.SampleLevel(gLinearClamp, float2(yClamped, rowV), 0.0);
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
    if (y > 1.0) toonY += (y - 1.0);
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
)HLSL";

const char* kEmbeddedHlslPart2 = R"HLSL(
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
    float alphaEdge = globalOn ? gExtra.y : 0.0;
    float pbrSpec = 0.0;
    float clearcoat = 0.0;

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
        float distFade = saturate(1.18 - reg.extraParams.x * 0.025);
        if (reg.celParams.x > 0.5) {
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

    if (celWeight < 0.005 && sssStrength < 0.005 && emissiveBoost < 0.005 && alphaEdge < 0.005 &&
        clearcoat < 0.02 && pbrSpec < 0.45) return raw;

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
)HLSL";

std::string loadHlslSource(const std::wstring& shaderDir, bool& outFromDisk) {
    outFromDisk = false;
    if (!shaderDir.empty()) {
        std::ifstream f(shaderDir + L"\\cel_core.hlsl", std::ios::binary);
        if (f) {
            std::ostringstream ss;
            ss << f.rdbuf();
            if (!ss.str().empty()) {
                outFromDisk = true;
                return ss.str();
            }
        }
    }
    return std::string(kEmbeddedHlslPart1) + kEmbeddedHlslPart2;
}

}  // namespace

struct D3D12Pass::Impl {
    static constexpr uint32_t kRingSlots = 4;
    static constexpr uint32_t kAlignedCbSize = (sizeof(ConstantsGPU) + 255u) & ~255u;
    static constexpr int kMaxRetries = 8;

    ID3D12Device* dev = nullptr;          // borrowed identity from VhPresent
    ID3D12CommandQueue* queue = nullptr;  // AddRef'd for fenced GPU teardown
    ID3D12Fence* fence = nullptr;
    UINT64 fenceVal = 0;
    HANDLE fenceEvent = nullptr;

    int width = 0;
    int height = 0;
    DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
    DXGI_FORMAT bbRawFormat = DXGI_FORMAT_UNKNOWN;
    UINT srvStep = 0;

    ID3D12RootSignature* rootSig = nullptr;
    ID3D12PipelineState* pso = nullptr;
    ID3D12DescriptorHeap* srvHeap = nullptr;
    ID3D12Resource* sceneCopy = nullptr;
    ID3D12Resource* toonRampTex = nullptr;
    ID3D12Resource* toonRampUpload = nullptr;
    uint64_t uploadedLutRev = 0;
    ID3D12Resource* cbUpload = nullptr;
    uint8_t* cbMapped = nullptr;
    uint32_t ringIdx = 0;

    int retryCount = 0;
    ULONGLONG nextRetryMs = 0;
    ULONGLONG startMs = 0;
};

D3D12Pass::D3D12Pass() : impl_(new Impl()), cfg_(defaultConfig(VICECEL_PRESET_CUSTOM_PEDS)) {
    impl_->startMs = GetTickCount64();
}

D3D12Pass::~D3D12Pass() {
    shutdown();
    delete impl_;
    impl_ = nullptr;
}

void D3D12Pass::setShaderDir(const std::wstring& dir) {
    std::lock_guard<std::mutex> lock(mu_);
    shaderDir_ = dir;
}

void D3D12Pass::setMaterialLoader(MaterialLoader* loader) {
    std::lock_guard<std::mutex> lock(mu_);
    loader_ = loader;
}

void D3D12Pass::setConfig(const ViceCelConfig& cfg) {
    std::lock_guard<std::mutex> lock(mu_);
    cfg_ = cfg;
    sanitizeConfig(cfg_);
}

ViceCelConfig D3D12Pass::config() const {
    std::lock_guard<std::mutex> lock(mu_);
    return cfg_;
}

void D3D12Pass::requestReload() {
    reloadRequested_.store(true, std::memory_order_release);
}

void D3D12Pass::beginPedFrame() {
    std::lock_guard<std::mutex> lock(mu_);
    stagingRegions_.clear();
}

void D3D12Pass::submitPedRegion(const ViceCelPedRegion& region) {
    std::lock_guard<std::mutex> lock(mu_);
    if (stagingRegions_.size() < VICECEL_MAX_PED_REGIONS) stagingRegions_.push_back(region);
}

void D3D12Pass::endPedFrame() {
    std::lock_guard<std::mutex> lock(mu_);
    activeRegions_ = stagingRegions_;
}

int D3D12Pass::activeRegions() const {
    std::lock_guard<std::mutex> lock(mu_);
    return static_cast<int>(activeRegions_.size());
}

std::string D3D12Pass::lastError() const {
    std::lock_guard<std::mutex> lock(mu_);
    return lastError_;
}

void D3D12Pass::fillDiagnostics(ViceCelDiagnostics& outDiag) const {
    std::lock_guard<std::mutex> lock(mu_);
    outDiag.shaderReady = shaderReady_.load(std::memory_order_acquire) ? 1 : 0;
    outDiag.lutActive = lutReady_.load(std::memory_order_acquire) ? 1 : 0;
    outDiag.framesRendered = framesRendered_.load(std::memory_order_relaxed);
    outDiag.activeRegions = static_cast<int32_t>(activeRegions_.size());
    if (impl_) {
        outDiag.dxgiFormat = static_cast<uint32_t>(impl_->format);
        outDiag.width = impl_->width;
        outDiag.height = impl_->height;
        outDiag.retryCount = impl_->retryCount;
    }
    if (loader_) {
        const MaterialLoaderStats st = loader_->stats();
        outDiag.loadedProfiles = st.loadedProfiles;
        outDiag.loadedTextures = st.verifiedTextures;
    }
    std::snprintf(outDiag.lastError, sizeof(outDiag.lastError), "%s", lastError_.c_str());
}

void D3D12Pass::recordError(const std::string& msg) {
    {
        std::lock_guard<std::mutex> lock(mu_);
        lastError_ = msg;
    }
    logLine(("ViceCel: " + msg).c_str());
}

void D3D12Pass::waitGpuIdle() {
    if (!impl_ || !impl_->queue || !impl_->fence || !impl_->fenceEvent) return;
    const UINT64 target = ++impl_->fenceVal;
    if (FAILED(impl_->queue->Signal(impl_->fence, target))) return;
    if (impl_->fence->GetCompletedValue() < target) {
        if (SUCCEEDED(impl_->fence->SetEventOnCompletion(target, impl_->fenceEvent))) {
            WaitForSingleObject(impl_->fenceEvent, 2000);
        }
    }
}

void D3D12Pass::releaseGpuResources() {
    if (!impl_) return;
    waitGpuIdle();

    if (impl_->cbUpload && impl_->cbMapped) {
        impl_->cbUpload->Unmap(0, nullptr);
        impl_->cbMapped = nullptr;
    }
    safeRelease(impl_->cbUpload);
    safeRelease(impl_->toonRampUpload);
    safeRelease(impl_->toonRampTex);
    safeRelease(impl_->sceneCopy);
    safeRelease(impl_->srvHeap);
    safeRelease(impl_->pso);
    safeRelease(impl_->rootSig);
    safeRelease(impl_->fence);
    if (impl_->fenceEvent) {
        CloseHandle(impl_->fenceEvent);
        impl_->fenceEvent = nullptr;
    }
    safeRelease(impl_->queue);
    impl_->dev = nullptr;
    impl_->width = 0;
    impl_->height = 0;
    impl_->format = DXGI_FORMAT_UNKNOWN;
    impl_->bbRawFormat = DXGI_FORMAT_UNKNOWN;
    impl_->uploadedLutRev = 0;
    shaderReady_.store(false, std::memory_order_release);
    lutReady_.store(false, std::memory_order_release);
}

void D3D12Pass::shutdown() {
    releaseGpuResources();
}

bool D3D12Pass::ensureResources(const VhPresent* info) {
    if (!impl_ || !info || !info->device || !info->backBuffer) return false;
    auto* dev = static_cast<ID3D12Device*>(info->device);
    auto* bb = static_cast<ID3D12Resource*>(info->backBuffer);
    const D3D12_RESOURCE_DESC bbDesc = bb->GetDesc();
    if (bbDesc.SampleDesc.Count > 1 || bbDesc.Width == 0 || bbDesc.Height == 0) {
        return false;
    }

    // ViceHook creates its RTV with nullptr desc -> RTV format ALWAYS matches bbDesc.Format (concrete).
    const DXGI_FORMAT rawFmt = bbDesc.Format != DXGI_FORMAT_UNKNOWN
        ? bbDesc.Format
        : static_cast<DXGI_FORMAT>(info->format);
    const DXGI_FORMAT fmt = concreteFormatFor(rawFmt);

    const bool wantReload = reloadRequested_.exchange(false, std::memory_order_acq_rel);
    const bool geometryChanged = (impl_->dev != dev || impl_->width != info->width ||
                                  impl_->height != info->height || impl_->format != fmt ||
                                  impl_->bbRawFormat != rawFmt);

    if (impl_->pso && !geometryChanged && !wantReload) {
        return true;
    }

    if (geometryChanged || wantReload) {
        // Fresh swapchain geometry or explicit reload resets retry backoff cleanly.
        impl_->retryCount = 0;
        impl_->nextRetryMs = 0;
    } else if (impl_->retryCount >= Impl::kMaxRetries) {
        return false;
    } else if (impl_->nextRetryMs != 0 && GetTickCount64() < impl_->nextRetryMs) {
        return false;
    }

    auto failRetry = [&](const std::string& msg, HRESULT hr = S_OK) -> bool {
        releaseGpuResources();
        ++impl_->retryCount;
        impl_->nextRetryMs = GetTickCount64() + 3000ull;
        char full[256];
        if (FAILED(hr)) {
            std::snprintf(full, sizeof(full), "%s (hr=0x%08X, retry %d/%d)",
                          msg.c_str(), static_cast<unsigned>(hr), impl_->retryCount, Impl::kMaxRetries);
        } else {
            std::snprintf(full, sizeof(full), "%s (retry %d/%d)",
                          msg.c_str(), impl_->retryCount, Impl::kMaxRetries);
        }
        recordError(full);
        return false;
    };

    releaseGpuResources();

    const D3DCompileFn compile = loadD3DCompile();
    if (!compile) {
        return failRetry("d3dcompiler_47.dll unavailable; D3D12 cel shader disabled");
    }

    std::wstring dir;
    {
        std::lock_guard<std::mutex> lock(mu_);
        dir = shaderDir_;
    }
    bool fromDisk = false;
    std::string hlsl = loadHlslSource(dir, fromDisk);

    ID3DBlob* vsBlob = nullptr;
    ID3DBlob* psBlob = nullptr;
    ID3DBlob* errBlob = nullptr;
    const UINT flags = D3DCOMPILE_OPTIMIZATION_LEVEL3;

    auto compilePair = [&](const std::string& src, std::string& outErr) -> bool {
        safeRelease(vsBlob);
        safeRelease(psBlob);
        safeRelease(errBlob);
        if (FAILED(compile(src.data(), src.size(), "cel_core.hlsl", nullptr, nullptr, "VSMain", "vs_5_0", flags, 0, &vsBlob, &errBlob))) {
            outErr = errBlob ? std::string(static_cast<const char*>(errBlob->GetBufferPointer()), errBlob->GetBufferSize()) : "VS compile failed";
            safeRelease(errBlob);
            return false;
        }
        safeRelease(errBlob);
        if (FAILED(compile(src.data(), src.size(), "cel_core.hlsl", nullptr, nullptr, "PSMain", "ps_5_0", flags, 0, &psBlob, &errBlob))) {
            outErr = errBlob ? std::string(static_cast<const char*>(errBlob->GetBufferPointer()), errBlob->GetBufferSize()) : "PS compile failed";
            safeRelease(errBlob);
            safeRelease(vsBlob);
            return false;
        }
        safeRelease(errBlob);
        return true;
    };

    std::string compileErr;
    if (!compilePair(hlsl, compileErr)) {
        if (fromDisk) {
            logLine(("ViceCel: disk cel_core.hlsl failed to compile, falling back to embedded shader: " + compileErr).c_str());
            const std::string fallback = std::string(kEmbeddedHlslPart1) + kEmbeddedHlslPart2;
            if (!compilePair(fallback, compileErr)) {
                return failRetry("Embedded HLSL compile error: " + compileErr);
            }
        } else {
            return failRetry("HLSL compile error: " + compileErr);
        }
    }

    // Root Signature: [0] SRV table (t0=gSceneTex, t1=gToonRampTex), [1] root CBV (b0), static linear-clamp sampler (s0).
    D3D12_DESCRIPTOR_RANGE srvRange{};
    srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    srvRange.NumDescriptors = 2;
    srvRange.BaseShaderRegister = 0;
    srvRange.RegisterSpace = 0;
    srvRange.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

    D3D12_ROOT_PARAMETER params[2]{};
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[0].DescriptorTable.NumDescriptorRanges = 1;
    params[0].DescriptorTable.pDescriptorRanges = &srvRange;
    params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    params[1].Descriptor.ShaderRegister = 0;
    params[1].Descriptor.RegisterSpace = 0;
    params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_STATIC_SAMPLER_DESC sampler{};
    sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
    sampler.MaxLOD = D3D12_FLOAT32_MAX;
    sampler.ShaderRegister = 0;
    sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_ROOT_SIGNATURE_DESC rsDesc{};
    rsDesc.NumParameters = 2;
    rsDesc.pParameters = params;
    rsDesc.NumStaticSamplers = 1;
    rsDesc.pStaticSamplers = &sampler;
    rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;

    ID3DBlob* rsBlob = nullptr;
    HRESULT hr = D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &rsBlob, &errBlob);
    if (SUCCEEDED(hr)) {
        hr = dev->CreateRootSignature(0, rsBlob->GetBufferPointer(), rsBlob->GetBufferSize(), IID_PPV_ARGS(&impl_->rootSig));
    }
    safeRelease(rsBlob);
    safeRelease(errBlob);
    if (FAILED(hr)) {
        safeRelease(vsBlob);
        safeRelease(psBlob);
        return failRetry("CreateRootSignature failed", hr);
    }

    // Explicitly initialize EVERY D3D12 BlendState and DepthStencilState enum to valid non-zero values!
    // Zero-initialized SrcBlend/DestBlend/BlendOp/DepthFunc/StencilOp cause E_INVALIDARG in D3D12.
    const PsoInitSpec spec = defaultPsoSpec();
    D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc{};
    psoDesc.pRootSignature = impl_->rootSig;
    psoDesc.VS = {vsBlob->GetBufferPointer(), vsBlob->GetBufferSize()};
    psoDesc.PS = {psBlob->GetBufferPointer(), psBlob->GetBufferSize()};

    psoDesc.BlendState.AlphaToCoverageEnable = FALSE;
    psoDesc.BlendState.IndependentBlendEnable = FALSE;
    for (int i = 0; i < 8; ++i) {
        auto& rt = psoDesc.BlendState.RenderTarget[i];
        rt.BlendEnable = FALSE;
        rt.LogicOpEnable = FALSE;
        rt.SrcBlend = static_cast<D3D12_BLEND>(spec.srcBlend);
        rt.DestBlend = static_cast<D3D12_BLEND>(spec.destBlend);
        rt.BlendOp = static_cast<D3D12_BLEND_OP>(spec.blendOp);
        rt.SrcBlendAlpha = static_cast<D3D12_BLEND>(spec.srcBlendAlpha);
        rt.DestBlendAlpha = static_cast<D3D12_BLEND>(spec.destBlendAlpha);
        rt.BlendOpAlpha = static_cast<D3D12_BLEND_OP>(spec.blendOpAlpha);
        rt.LogicOp = static_cast<D3D12_LOGIC_OP>(spec.logicOp);
        rt.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    }
    psoDesc.SampleMask = 0xFFFFFFFFu;

    psoDesc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    psoDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    psoDesc.RasterizerState.FrontCounterClockwise = FALSE;
    psoDesc.RasterizerState.DepthBias = 0;
    psoDesc.RasterizerState.DepthBiasClamp = 0.0f;
    psoDesc.RasterizerState.SlopeScaledDepthBias = 0.0f;
    psoDesc.RasterizerState.DepthClipEnable = FALSE;
    psoDesc.RasterizerState.MultisampleEnable = FALSE;
    psoDesc.RasterizerState.AntialiasedLineEnable = FALSE;
    psoDesc.RasterizerState.ForcedSampleCount = 0;
    psoDesc.RasterizerState.ConservativeRaster = D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF;

    psoDesc.DepthStencilState.DepthEnable = FALSE;
    psoDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    psoDesc.DepthStencilState.DepthFunc = static_cast<D3D12_COMPARISON_FUNC>(spec.depthFunc);
    psoDesc.DepthStencilState.StencilEnable = FALSE;
    psoDesc.DepthStencilState.StencilReadMask = D3D12_DEFAULT_STENCIL_READ_MASK;
    psoDesc.DepthStencilState.StencilWriteMask = D3D12_DEFAULT_STENCIL_WRITE_MASK;
    psoDesc.DepthStencilState.FrontFace.StencilFailOp = static_cast<D3D12_STENCIL_OP>(spec.stencilOp);
    psoDesc.DepthStencilState.FrontFace.StencilDepthFailOp = static_cast<D3D12_STENCIL_OP>(spec.stencilOp);
    psoDesc.DepthStencilState.FrontFace.StencilPassOp = static_cast<D3D12_STENCIL_OP>(spec.stencilOp);
    psoDesc.DepthStencilState.FrontFace.StencilFunc = static_cast<D3D12_COMPARISON_FUNC>(spec.stencilFunc);
    psoDesc.DepthStencilState.BackFace = psoDesc.DepthStencilState.FrontFace;

    psoDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    psoDesc.NumRenderTargets = 1;
    psoDesc.RTVFormats[0] = fmt;
    psoDesc.SampleDesc.Count = 1;
    psoDesc.SampleDesc.Quality = 0;

    hr = dev->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&impl_->pso));
    safeRelease(vsBlob);
    safeRelease(psBlob);
    if (FAILED(hr)) {
        return failRetry("CreateGraphicsPipelineState failed for swapchain format", hr);
    }

    // Fence for safe GPU idle waits on resize / hot-reload / unload.
    if (info->queue) {
        impl_->queue = static_cast<ID3D12CommandQueue*>(info->queue);
        impl_->queue->AddRef();
        if (SUCCEEDED(dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&impl_->fence)))) {
            impl_->fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            impl_->fenceVal = 0;
        }
    }

    // Shader-visible SRV heap: [0] = gSceneTex (t0), [1] = gToonRampTex (t1).
    D3D12_DESCRIPTOR_HEAP_DESC hd{};
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    hd.NumDescriptors = 2;
    hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    hr = dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&impl_->srvHeap));
    if (FAILED(hr)) {
        return failRetry("CreateDescriptorHeap(SRV) failed", hr);
    }
    impl_->srvStep = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

    // Scene copy texture matching backbuffer dimensions & raw format with Alignment=0 and Flags=NONE.
    D3D12_HEAP_PROPERTIES defHeap{};
    defHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC texDesc{};
    texDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    texDesc.Alignment = 0;
    texDesc.Width = bbDesc.Width;
    texDesc.Height = bbDesc.Height;
    texDesc.DepthOrArraySize = 1;
    texDesc.MipLevels = 1;
    texDesc.Format = rawFmt;
    texDesc.SampleDesc.Count = 1;
    texDesc.SampleDesc.Quality = 0;
    texDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    texDesc.Flags = D3D12_RESOURCE_FLAG_NONE;
    hr = dev->CreateCommittedResource(
        &defHeap, D3D12_HEAP_FLAG_NONE, &texDesc,
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, nullptr, IID_PPV_ARGS(&impl_->sceneCopy));
    if (FAILED(hr)) {
        return failRetry("CreateCommittedResource(sceneCopy) failed", hr);
    }

    D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
    srvDesc.Format = fmt;
    srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srvDesc.Texture2D.MipLevels = 1;
    const D3D12_CPU_DESCRIPTOR_HANDLE heapStart = impl_->srvHeap->GetCPUDescriptorHandleForHeapStart();
    dev->CreateShaderResourceView(impl_->sceneCopy, &srvDesc, heapStart);

    // Initialize t1 with a valid null SRV until Toon Ramp LUT uploads on first draw.
    D3D12_SHADER_RESOURCE_VIEW_DESC nullLutSrv{};
    nullLutSrv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    nullLutSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    nullLutSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    nullLutSrv.Texture2D.MipLevels = 1;
    D3D12_CPU_DESCRIPTOR_HANDLE lutHandle = heapStart;
    lutHandle.ptr += impl_->srvStep;
    dev->CreateShaderResourceView(nullptr, &nullLutSrv, lutHandle);

    // Ring-buffered upload constant buffer.
    D3D12_HEAP_PROPERTIES upHeap{};
    upHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC cbDesc{};
    cbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    cbDesc.Width = static_cast<UINT64>(Impl::kAlignedCbSize) * Impl::kRingSlots;
    cbDesc.Height = 1;
    cbDesc.DepthOrArraySize = 1;
    cbDesc.MipLevels = 1;
    cbDesc.SampleDesc.Count = 1;
    cbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    hr = dev->CreateCommittedResource(
        &upHeap, D3D12_HEAP_FLAG_NONE, &cbDesc,
        D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&impl_->cbUpload));
    if (FAILED(hr)) {
        return failRetry("CreateCommittedResource(cbUpload) failed", hr);
    }
    const D3D12_RANGE noRead{0, 0};
    hr = impl_->cbUpload->Map(0, &noRead, reinterpret_cast<void**>(&impl_->cbMapped));
    if (FAILED(hr)) {
        return failRetry("Map(cbUpload) failed", hr);
    }

    impl_->dev = dev;
    impl_->width = info->width;
    impl_->height = info->height;
    impl_->format = fmt;
    impl_->bbRawFormat = rawFmt;
    impl_->uploadedLutRev = 0;
    impl_->retryCount = 0;
    impl_->nextRetryMs = 0;
    shaderReady_.store(true, std::memory_order_release);
    lutReady_.store(false, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(mu_);
        lastError_.clear();
    }
    char buf[192];
    std::snprintf(buf, sizeof(buf),
                  "ViceCel: D3D12 cel/SSS/emissive/alpha pipeline ready (%dx%d, fmt=%u, cs=%d, shader=%s)",
                  info->width, info->height, static_cast<unsigned>(fmt),
                  static_cast<int>(classifyDxgiColorSpace(static_cast<uint32_t>(fmt))),
                  fromDisk ? "disk" : "embedded");
    logLine(buf);
    return true;
}

void D3D12Pass::uploadToonRampIfNeeded(const VhPresent* info) {
    if (!impl_ || !impl_->dev || !impl_->srvHeap || !info || !info->commandList) return;
    MaterialLoader* loader = nullptr;
    {
        std::lock_guard<std::mutex> lock(mu_);
        loader = loader_;
    }
    if (!loader) return;

    uint64_t rev = 0;
    const LoadedImageRGBA img = loader->copyToonRamp(&rev);
    if (!img.valid() || rev == impl_->uploadedLutRev) return;

    // Safely fence before replacing any previously bound GPU LUT resources.
    if (impl_->toonRampTex || impl_->toonRampUpload) {
        waitGpuIdle();
        safeRelease(impl_->toonRampUpload);
        safeRelease(impl_->toonRampTex);
        lutReady_.store(false, std::memory_order_release);
    }

    auto* dev = impl_->dev;
    auto* list = static_cast<ID3D12GraphicsCommandList*>(info->commandList);

    D3D12_HEAP_PROPERTIES defHeap{};
    defHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC texDesc{};
    texDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    texDesc.Alignment = 0;
    texDesc.Width = img.width;
    texDesc.Height = img.height;
    texDesc.DepthOrArraySize = 1;
    texDesc.MipLevels = 1;
    texDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    texDesc.SampleDesc.Count = 1;
    texDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    texDesc.Flags = D3D12_RESOURCE_FLAG_NONE;

    if (FAILED(dev->CreateCommittedResource(
            &defHeap, D3D12_HEAP_FLAG_NONE, &texDesc,
            D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&impl_->toonRampTex)))) {
        return;
    }

    const UINT srcRowBytes = img.width * 4u;
    const UINT alignedPitch = (srcRowBytes + D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1u) & ~(D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1u);
    const UINT64 uploadBytes = static_cast<UINT64>(alignedPitch) * img.height;

    D3D12_HEAP_PROPERTIES upHeap{};
    upHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC upDesc{};
    upDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    upDesc.Width = uploadBytes;
    upDesc.Height = 1;
    upDesc.DepthOrArraySize = 1;
    upDesc.MipLevels = 1;
    upDesc.SampleDesc.Count = 1;
    upDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    if (FAILED(dev->CreateCommittedResource(
            &upHeap, D3D12_HEAP_FLAG_NONE, &upDesc,
            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&impl_->toonRampUpload)))) {
        safeRelease(impl_->toonRampTex);
        return;
    }

    uint8_t* mapped = nullptr;
    const D3D12_RANGE noRead{0, 0};
    if (FAILED(impl_->toonRampUpload->Map(0, &noRead, reinterpret_cast<void**>(&mapped)))) {
        safeRelease(impl_->toonRampUpload);
        safeRelease(impl_->toonRampTex);
        return;
    }
    for (uint32_t row = 0; row < img.height; ++row) {
        std::memcpy(mapped + static_cast<size_t>(row) * alignedPitch,
                    img.rgba.data() + static_cast<size_t>(row) * srcRowBytes,
                    srcRowBytes);
    }
    impl_->toonRampUpload->Unmap(0, nullptr);

    D3D12_TEXTURE_COPY_LOCATION dstLoc{};
    dstLoc.pResource = impl_->toonRampTex;
    dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dstLoc.SubresourceIndex = 0;

    D3D12_TEXTURE_COPY_LOCATION srcLoc{};
    srcLoc.pResource = impl_->toonRampUpload;
    srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    srcLoc.PlacedFootprint.Offset = 0;
    srcLoc.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    srcLoc.PlacedFootprint.Footprint.Width = img.width;
    srcLoc.PlacedFootprint.Footprint.Height = img.height;
    srcLoc.PlacedFootprint.Footprint.Depth = 1;
    srcLoc.PlacedFootprint.Footprint.RowPitch = alignedPitch;

    list->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);

    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition = {
        impl_->toonRampTex, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
        D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
    list->ResourceBarrier(1, &barrier);

    D3D12_SHADER_RESOURCE_VIEW_DESC lutSrv{};
    lutSrv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    lutSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    lutSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    lutSrv.Texture2D.MipLevels = 1;
    D3D12_CPU_DESCRIPTOR_HANDLE lutHandle = impl_->srvHeap->GetCPUDescriptorHandleForHeapStart();
    lutHandle.ptr += impl_->srvStep;
    dev->CreateShaderResourceView(impl_->toonRampTex, &lutSrv, lutHandle);

    impl_->uploadedLutRev = rev;
    lutReady_.store(true, std::memory_order_release);
}

void D3D12Pass::onPresent(const VhPresent* info) {
    if (!info || !info->commandList || !info->backBuffer || info->width <= 0 || info->height <= 0) return;

    ViceCelConfig cfg{};
    std::vector<ViceCelPedRegion> regions;
    {
        std::lock_guard<std::mutex> lock(mu_);
        cfg = cfg_;
        regions = activeRegions_;
    }

    // Fast bypass when disabled or when in custom-ped mode with no active custom characters on screen.
    if (!cfg.enabled || (!cfg.globalWorldCel && regions.empty())) return;
    if (!ensureResources(info)) return;

    uploadToonRampIfNeeded(info);

    auto* list = static_cast<ID3D12GraphicsCommandList*>(info->commandList);
    auto* bb = static_cast<ID3D12Resource*>(info->backBuffer);

    const ColorSpaceMode cs = classifyDxgiColorSpace(static_cast<uint32_t>(impl_->format));
    const bool useLut = lutReady_.load(std::memory_order_acquire);
    const float timeSec = static_cast<float>(GetTickCount64() - impl_->startMs) * 0.001f;
    const ConstantsGPU gpu = packConstantsEx(cfg, regions, info->width, info->height, cs, useLut, timeSec);

    const uint32_t slot = impl_->ringIdx++ % Impl::kRingSlots;
    const size_t offset = static_cast<size_t>(slot) * Impl::kAlignedCbSize;
    std::memcpy(impl_->cbMapped + offset, &gpu, sizeof(gpu));

    // 1. Copy current back buffer (arrives in RENDER_TARGET state per ViceHook contract) into sceneCopy.
    D3D12_RESOURCE_BARRIER pre[2]{};
    pre[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    pre[0].Transition = {bb, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE};
    pre[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    pre[1].Transition = {impl_->sceneCopy, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST};
    list->ResourceBarrier(2, pre);

    list->CopyResource(impl_->sceneCopy, bb);

    // 2. Restore back buffer to RENDER_TARGET and sceneCopy to PIXEL_SHADER_RESOURCE.
    D3D12_RESOURCE_BARRIER post[2]{};
    post[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    post[0].Transition = {bb, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET};
    post[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    post[1].Transition = {impl_->sceneCopy, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
    list->ResourceBarrier(2, post);

    // 3. Draw fullscreen Cel Shading / Skin SSS / Emissive / Alpha-Edge pass into back buffer.
    D3D12_CPU_DESCRIPTOR_HANDLE rtv{static_cast<SIZE_T>(info->rtv)};
    const D3D12_VIEWPORT vp{0.0f, 0.0f, static_cast<float>(info->width), static_cast<float>(info->height), 0.0f, 1.0f};
    const D3D12_RECT sr{0, 0, static_cast<LONG>(info->width), static_cast<LONG>(info->height)};
    list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    list->RSSetViewports(1, &vp);
    list->RSSetScissorRects(1, &sr);

    ID3D12DescriptorHeap* heaps[] = {impl_->srvHeap};
    list->SetDescriptorHeaps(1, heaps);
    list->SetGraphicsRootSignature(impl_->rootSig);
    list->SetPipelineState(impl_->pso);
    list->SetGraphicsRootDescriptorTable(0, impl_->srvHeap->GetGPUDescriptorHandleForHeapStart());
    list->SetGraphicsRootConstantBufferView(1, impl_->cbUpload->GetGPUVirtualAddress() + offset);
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    list->DrawInstanced(3, 1, 0, 0);

    framesRendered_.fetch_add(1, std::memory_order_relaxed);
}

}  // namespace vicecel
#endif
