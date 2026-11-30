#include <NRD.hlsli>
#include <Shaders/ViewBindings.hlsli>
#include "DirectLightingSignal.hlsli"

struct ScopeParameters
{
    uint2 inputSize;
    uint viewIndex;
    uint probeBlockSize;
};

#include <Shaders/ScopeBindings.hlsli>

Texture2D<float4> g_RawDiffuse : register(t0, space2);
Texture2D<float4> g_RawSpecular : register(t1, space2);
Texture2D<float4> g_RawNormalRoughness : register(t2, space2);
Texture2D<float2> g_RawMotion : register(t3, space2);
Texture2D<float> g_RawViewZ : register(t4, space2);
Texture2D<float4> g_LightGradient : register(t5, space2);

RWTexture2D<float4> g_Diffuse : register(u0, space2);
RWTexture2D<float4> g_Specular : register(u1, space2);
RWTexture2D<float4> g_NormalRoughness : register(u2, space2);
RWTexture2D<float4> g_Motion : register(u3, space2);
RWTexture2D<float> g_DiffConfidence : register(u4, space2);
RWTexture2D<float> g_SpecConfidence : register(u5, space2);
RWTexture2D<uint> g_PackedPreviousConfidence : register(u6, space2);

float2 FilterLightConfidence(uint2 pixel)
{
    // Direct lighting marks sky and unsupported shading models as outside the denoising range.
    if (g_Scope.probeBlockSize == 0u || g_RawViewZ.Load(int3(pixel, 0)) >= 1e30)
    {
        return 1.0;
    }

    const ViewData view = GetView(g_Scope.viewIndex);
    const int2 viewMin = int2(view.viewRectMin.xy);
    const int2 viewEnd = min(viewMin + int2(view.viewSizeAndInvSize.xy), int2(g_Scope.inputSize));
    const int2 localPixel = int2(pixel) - viewMin;
    if (any(localPixel < 0) || any(int2(pixel) >= viewEnd))
    {
        return 1.0;
    }

    const int blockSize = int(g_Scope.probeBlockSize);
    const int2 center = localPixel / blockSize;
    const int2 lastProbe = (viewEnd - viewMin - 1) / blockSize;
    float4 filtered = 0.0;
    [unroll]
    for (int y = -1; y <= 1; ++y)
    {
        [unroll]
        for (int x = -1; x <= 1; ++x)
        {
            const int2 probe = center + int2(x, y);
            if (all(probe >= 0) && all(probe <= lastProbe))
            {
                const float weight = float((2 - abs(x)) * (2 - abs(y)));
                filtered += weight * g_LightGradient.Load(int3(probe, 0));
            }
        }
    }
    // Filter the absolute change and its reference separately before normalization.
    const float2 relativeChange = saturate(filtered.xy / max(filtered.zw, 1e-6));
    return pow(1.0 - relativeChange, 4.0);
}

[numthreads(8, 8, 1)]
void CSMain(uint3 dispatchThread : SV_DispatchThreadID)
{
    const uint2 pixel = dispatchThread.xy;
    if (any(pixel >= g_Scope.inputSize))
    {
        return;
    }

    const float2 confidence = FilterLightConfidence(pixel);
    g_DiffConfidence[pixel] = confidence.x;
    g_SpecConfidence[pixel] = confidence.y;
    // Zero encodes full confidence until a current pixel is reprojected here.
    g_PackedPreviousConfidence[pixel] = 0u;

    const float4 diffuse = g_RawDiffuse[pixel];
    const float4 specular = g_RawSpecular[pixel];
    const float4 normalRoughness = g_RawNormalRoughness[pixel];
    const float perceptualRoughness = normalRoughness.w;

    // RELAX expects hit distance in scene units.
    g_Diffuse[pixel] = RELAX_FrontEnd_PackRadianceAndHitDist(diffuse.rgb, diffuse.w, true);
    g_Specular[pixel] = RELAX_FrontEnd_PackRadianceAndHitDist(specular.rgb, specular.w, true);
    g_NormalRoughness[pixel] = NRD_FrontEnd_PackNormalAndRoughness(normalRoughness.xyz, perceptualRoughness, 0.0);

    float2 motion = g_RawMotion[pixel];
    if (!all(isfinite(motion)) || all(motion == kDirectLightingInvalidMotion))
    {
        motion = 0.0;
    }
    g_Motion[pixel] = float4(motion, 0.0, 0.0);
}
