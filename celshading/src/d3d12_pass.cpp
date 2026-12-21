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

bool isLinearFormat(DXGI_FORMAT fmt) {
    switch (fmt) {
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
    case DXGI_FORMAT_R16G16B16A16_FLOAT:
        return true;
    default:
        return false;
    }
}

DXGI_FORMAT srvFormatFor(DXGI_FORMAT fmt) {
    switch (fmt) {
    case DXGI_FORMAT_R8G8B8A8_TYPELESS: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_TYPELESS: return DXGI_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_R10G10B10A2_TYPELESS: return DXGI_FORMAT_R10G10B10A2_UNORM;
    case DXGI_FORMAT_R16G16B16A16_TYPELESS: return DXGI_FORMAT_R16G16B16A16_FLOAT;
    default: return fmt;
    }
}

// Split into two string literals to stay well below MSVC's 16,380-byte literal cap (C2026).
const char* kEmbeddedHlslPart1 = R"HLSL(
Texture2D<float4> gSceneTex : register(t0);
SamplerState gLinearClamp : register(s0);

struct PedRegionGPU {
    float4 rect;
    float4 celParams;
    float4 shadowOutline;
    float4 sssParams;
    float4 emissiveParams;
    float4 extraParams;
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
float3 toLinear(float3 c, float isLinear) { return isLinear > 0.5 ? c : pow(max(c, 0.0), 2.2); }
float3 toTargetSpace(float3 c, float isLinear) { return isLinear > 0.5 ? c : pow(max(c, 0.0), 1.0 / 2.2); }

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
    float outlineStrength, float outlineThresh, float3 outlineColor, float brightNeighbor
) {
    float y = max(luma(col), 1e-4);
    float3 chroma = col / y;
    float yClamped = saturate(y);
    float scaled = yClamped * bands;
    float bandIdx = floor(scaled);
    float bandFrac = frac(scaled);
    float soft = clamp(smoothness, 0.01, 0.45);
    float stepped = (bandIdx + smoothstep(0.5 - soft, 0.5 + soft, bandFrac)) / bands;
    float toonY = lerp(stepped, yClamped, 0.14);
    if (y > 1.0) toonY += (y - 1.0);
    float shadowWeight = 1.0 - smoothstep(0.18, 0.62, toonY);
    float3 tintedChroma = lerp(chroma, chroma * shadowTint, shadowWeight * 0.68);
    float3 toonCol = tintedChroma * toonY;
    float midMask = smoothstep(0.12, 0.35, toonY) * (1.0 - smoothstep(0.75, 0.98, toonY));
    toonCol = lerp(float3(toonY, toonY, toonY), toonCol, 1.0 + 0.14 * midMask);
    float specStep = smoothstep(0.78, 0.86, yClamped) * 0.12;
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

    float isLinear = gGlobalFlags.w;
    float3 center = toLinear(raw.rgb, isLinear);
    float2 texel = gScreenSize.zw;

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

    if (celWeight < 0.005 && sssStrength < 0.005 && emissiveBoost < 0.005 && alphaEdge < 0.005) return raw;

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

    if (alphaEdge > 0.01 && edgeMag > 0.14) {
        float3 avg4 = 0.25 * (sTC + sBC + sML + sMR);
        float blend = saturate((edgeMag - 0.14) * 1.4) * alphaEdge * 0.35;
        result = lerp(result, avg4, blend);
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

    if (celWeight > 0.005) {
        float3 celled = applyCelShading(
            result, max(2.0, bands), smoothness, shadowTint,
            rimStrength, gCelRimColor.xyz, edgeMag,
            outlineStrength, outlineThresh, gOutlineColor.xyz, brightNeighbor);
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
            float3 tap = toLinear(gSceneTex.Sample(gLinearClamp, inp.uv + texel * kBloom[b]).rgb, isLinear);
            float over = max(luma(tap) - thresh, 0.0);
            glow += tap * over;
        }
        glow *= (0.125 * 0.55 * emissiveBoost);
        result += glow * emissiveTint;
    }

    return float4(toTargetSpace(max(result, 0.0), isLinear), raw.a);
}
)HLSL";

std::string loadHlslSource(const std::wstring& shaderDir) {
    if (!shaderDir.empty()) {
        std::ifstream f(shaderDir + L"\\cel_core.hlsl", std::ios::binary);
        if (f) {
            std::ostringstream ss;
            ss << f.rdbuf();
            if (!ss.str().empty()) return ss.str();
        }
    }
    return std::string(kEmbeddedHlslPart1) + kEmbeddedHlslPart2;
}

}  // namespace

struct D3D12Pass::Impl {
    static constexpr uint32_t kRingSlots = 4;
    static constexpr uint32_t kAlignedCbSize = (sizeof(ConstantsGPU) + 255u) & ~255u;

    ID3D12Device* dev = nullptr;  // borrowed identity from VhPresent
    int width = 0;
    int height = 0;
    DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;

    ID3D12RootSignature* rootSig = nullptr;
    ID3D12PipelineState* pso = nullptr;
    ID3D12DescriptorHeap* srvHeap = nullptr;
    ID3D12Resource* sceneCopy = nullptr;
    ID3D12Resource* cbUpload = nullptr;
    uint8_t* cbMapped = nullptr;
    uint32_t ringIdx = 0;
    bool broken = false;
};

D3D12Pass::D3D12Pass() : impl_(new Impl()), cfg_(defaultConfig(VICECEL_PRESET_CUSTOM_PEDS)) {}

D3D12Pass::~D3D12Pass() {
    shutdown();
    delete impl_;
    impl_ = nullptr;
}

void D3D12Pass::setShaderDir(const std::wstring& dir) {
    std::lock_guard<std::mutex> lock(mu_);
    shaderDir_ = dir;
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

void D3D12Pass::recordError(const std::string& msg) {
    {
        std::lock_guard<std::mutex> lock(mu_);
        lastError_ = msg;
    }
    logLine(("ViceCel: " + msg).c_str());
}

void D3D12Pass::releaseGpuResources() {
    if (!impl_) return;
    if (impl_->cbUpload && impl_->cbMapped) {
        impl_->cbUpload->Unmap(0, nullptr);
        impl_->cbMapped = nullptr;
    }
    safeRelease(impl_->cbUpload);
    safeRelease(impl_->sceneCopy);
    safeRelease(impl_->srvHeap);
    safeRelease(impl_->pso);
    safeRelease(impl_->rootSig);
    impl_->dev = nullptr;
    impl_->width = 0;
    impl_->height = 0;
    impl_->format = DXGI_FORMAT_UNKNOWN;
    shaderReady_.store(false, std::memory_order_release);
}

void D3D12Pass::shutdown() {
    releaseGpuResources();
}

bool D3D12Pass::ensureResources(const VhPresent* info) {
    if (!impl_ || impl_->broken || !info || !info->device || !info->backBuffer) return false;
    auto* dev = static_cast<ID3D12Device*>(info->device);
    auto* bb = static_cast<ID3D12Resource*>(info->backBuffer);
    const D3D12_RESOURCE_DESC bbDesc = bb->GetDesc();
    const DXGI_FORMAT fmt = static_cast<DXGI_FORMAT>(info->format ? info->format : static_cast<uint32_t>(bbDesc.Format));

    if (impl_->pso && impl_->dev == dev && impl_->width == info->width && impl_->height == info->height && impl_->format == fmt) {
        return true;
    }
    releaseGpuResources();

    const D3DCompileFn compile = loadD3DCompile();
    if (!compile) {
        impl_->broken = true;
        recordError("d3dcompiler_47.dll unavailable; D3D12 cel shader disabled");
        return false;
    }

    std::wstring dir;
    {
        std::lock_guard<std::mutex> lock(mu_);
        dir = shaderDir_;
    }
    const std::string hlsl = loadHlslSource(dir);
    ID3DBlob* vsBlob = nullptr;
    ID3DBlob* psBlob = nullptr;
    ID3DBlob* errBlob = nullptr;
    const UINT flags = D3DCOMPILE_OPTIMIZATION_LEVEL3;

    if (FAILED(compile(hlsl.data(), hlsl.size(), "cel_core.hlsl", nullptr, nullptr, "VSMain", "vs_5_0", flags, 0, &vsBlob, &errBlob))) {
        const std::string e = errBlob ? std::string(static_cast<const char*>(errBlob->GetBufferPointer()), errBlob->GetBufferSize()) : "VS compile failed";
        safeRelease(errBlob);
        impl_->broken = true;
        recordError("HLSL VS compile error: " + e);
        return false;
    }
    safeRelease(errBlob);
    if (FAILED(compile(hlsl.data(), hlsl.size(), "cel_core.hlsl", nullptr, nullptr, "PSMain", "ps_5_0", flags, 0, &psBlob, &errBlob))) {
        const std::string e = errBlob ? std::string(static_cast<const char*>(errBlob->GetBufferPointer()), errBlob->GetBufferSize()) : "PS compile failed";
        safeRelease(errBlob);
        safeRelease(vsBlob);
        impl_->broken = true;
        recordError("HLSL PS compile error: " + e);
        return false;
    }
    safeRelease(errBlob);

    // Root Signature: [0] SRV descriptor table (t0), [1] root CBV (b0), static linear-clamp sampler (s0).
    D3D12_DESCRIPTOR_RANGE srvRange{};
    srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    srvRange.NumDescriptors = 1;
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
        impl_->broken = true;
        recordError("CreateRootSignature failed");
        return false;
    }

    D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc{};
    psoDesc.pRootSignature = impl_->rootSig;
    psoDesc.VS = {vsBlob->GetBufferPointer(), vsBlob->GetBufferSize()};
    psoDesc.PS = {psBlob->GetBufferPointer(), psBlob->GetBufferSize()};
    psoDesc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    psoDesc.SampleMask = 0xFFFFFFFFu;
    psoDesc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    psoDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    psoDesc.RasterizerState.DepthClipEnable = FALSE;
    psoDesc.DepthStencilState.DepthEnable = FALSE;
    psoDesc.DepthStencilState.StencilEnable = FALSE;
    psoDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    psoDesc.NumRenderTargets = 1;
    psoDesc.RTVFormats[0] = fmt;
    psoDesc.SampleDesc.Count = 1;

    hr = dev->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&impl_->pso));
    safeRelease(vsBlob);
    safeRelease(psBlob);
    if (FAILED(hr)) {
        releaseGpuResources();
        impl_->broken = true;
        recordError("CreateGraphicsPipelineState failed for swapchain format");
        return false;
    }

    // Shader-visible SRV heap for sceneCopy.
    D3D12_DESCRIPTOR_HEAP_DESC hd{};
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    hd.NumDescriptors = 1;
    hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&impl_->srvHeap)))) {
        releaseGpuResources();
        impl_->broken = true;
        recordError("CreateDescriptorHeap(SRV) failed");
        return false;
    }

    // Scene copy texture matching back buffer dimensions & format.
    D3D12_HEAP_PROPERTIES defHeap{};
    defHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC texDesc = bbDesc;
    texDesc.Flags = D3D12_RESOURCE_FLAG_NONE;
    if (FAILED(dev->CreateCommittedResource(
            &defHeap, D3D12_HEAP_FLAG_NONE, &texDesc,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, nullptr, IID_PPV_ARGS(&impl_->sceneCopy)))) {
        releaseGpuResources();
        impl_->broken = true;
        recordError("CreateCommittedResource(sceneCopy) failed");
        return false;
    }

    D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
    srvDesc.Format = srvFormatFor(fmt);
    srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srvDesc.Texture2D.MipLevels = 1;
    dev->CreateShaderResourceView(impl_->sceneCopy, &srvDesc, impl_->srvHeap->GetCPUDescriptorHandleForHeapStart());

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
    if (FAILED(dev->CreateCommittedResource(
            &upHeap, D3D12_HEAP_FLAG_NONE, &cbDesc,
            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&impl_->cbUpload)))) {
        releaseGpuResources();
        impl_->broken = true;
        recordError("CreateCommittedResource(cbUpload) failed");
        return false;
    }
    const D3D12_RANGE noRead{0, 0};
    if (FAILED(impl_->cbUpload->Map(0, &noRead, reinterpret_cast<void**>(&impl_->cbMapped)))) {
        releaseGpuResources();
        impl_->broken = true;
        recordError("Map(cbUpload) failed");
        return false;
    }

    impl_->dev = dev;
    impl_->width = info->width;
    impl_->height = info->height;
    impl_->format = fmt;
    shaderReady_.store(true, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(mu_);
        lastError_.clear();
    }
    char buf[160];
    std::snprintf(buf, sizeof(buf), "ViceCel: D3D12 cel/SSS/emissive/alpha pipeline ready (%dx%d, fmt=%u)",
                  info->width, info->height, static_cast<unsigned>(fmt));
    logLine(buf);
    return true;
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

    auto* list = static_cast<ID3D12GraphicsCommandList*>(info->commandList);
    auto* bb = static_cast<ID3D12Resource*>(info->backBuffer);

    const ConstantsGPU gpu = packConstants(cfg, regions, info->width, info->height, isLinearFormat(impl_->format));
    const uint32_t slot = impl_->ringIdx++ % Impl::kRingSlots;
    const size_t offset = static_cast<size_t>(slot) * Impl::kAlignedCbSize;
    std::memcpy(impl_->cbMapped + offset, &gpu, sizeof(gpu));

    // 1. Copy current back buffer (which arrives in RENDER_TARGET state) into sceneCopy.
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
