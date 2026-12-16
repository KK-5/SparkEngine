// DebugDisplay.hlsl — the viewport's debug signals, presented over the tonemapped image.
// A full-screen triangle showing GBuffer normals, denoiser history confidence,
// the direct light gradient, ReGIR cells, or DI reservoirs. DebugDisplayPass draws it after
// TonemapPass and overwrites the tonemapped image inside the view rect.
//
// Nothing here is tonemapped: these are measurements of the frame, not an image of it. The
// pass therefore binds no exposure, no look and no glow, and each mode only carries a display
// encoding (OETF) so a value below 1 does not read as black.
//
// One mode per frame: the pass picks the mode from the viewport settings and declares only
// that mode's inputs, so the branches below keep an unbound texture unread.

#include <Shaders/ViewBindings.hlsli>   // space1: the view rect
#include <Shaders/Lib/Sample/ReGIROnion.hlsli>
#include <Shaders/Lib/Sample/ReSTIRDIReservoir.hlsli>
#include <Shaders/Lib/Sample/SobolBurley.hlsli>

struct ScopeParameters
{
    uint viewIndex;
    uint showNormals;
    uint showConfidence;
    uint showGradient;
    uint gradientBlockSize;
    uint showReGIR;
    uint mainViewIndex;
    uint showReservoirWeight;
    uint showReservoirEnergy;
    uint showTemporalWinner;
};

#include <Shaders/ScopeBindings.hlsli>

// Per-pass inputs (space2 = per-pass tier), declared by DebugDisplayPass's Scope.
Texture2D<float4> g_GBufferNormal : register(t0, space2);
Texture2D<float>  g_SceneDepth    : register(t1, space2);   // R32_FLOAT
// Denoiser history confidence per signal; declared only while the confidence view is up.
Texture2D<float>  g_DiffConfidence : register(t2, space2);
Texture2D<float>  g_SpecConfidence : register(t3, space2);
// Filtered direct light gradient per probe block; declared only in the gradient view.
Texture2D<float4> g_LightGradient : register(t4, space2);
Texture2D<uint4>  g_ReservoirWeights : register(t5, space2);
Texture2D<uint>   g_TemporalWinner : register(t6, space2);
SamplerState      g_GradientSampler : register(s0, space2);

struct VSOutput
{
    float4 position : SV_Position;
    float2 uv       : TEXCOORD0;
};

VSOutput VSMain(uint vertexId : SV_VertexID)
{
    // Full-screen triangle from SV_VertexID: NDC (-1,-1),(3,-1),(-1,3). No depth test,
    // so z is arbitrary (0).
    float2 uv = float2((vertexId << 1) & 2, vertexId & 2);
    VSOutput output;
    output.position = float4(uv * 2.0 - 1.0, 0.0, 1.0);
    output.uv       = uv;
    return output;
}

// Display encoding (OETF): linear -> sRGB-ish. The same one Tonemap.hlsl ends with, so a
// debug signal and the tonemapped image around it are displayed alike.
float3 OETF(float3 linearColor)
{
    return pow(linearColor, 1.0 / 2.2);
}

float3 ShowReGIRCell(float2 viewUV)
{
    const ViewData mainView = GetView(g_Scope.mainViewIndex);
    const int2 extent = int2(mainView.viewSizeAndInvSize.xy);
    const int2 localPixel = clamp(int2(viewUV * float2(extent)), int2(0, 0), extent - 1);
    const int2 pixel = int2(mainView.viewRectMin.xy) + localPixel;
    const float depth = g_SceneDepth.Load(int3(pixel, 0));
    if (depth <= 0.0)
    {
        return 0.0;
    }

    const float3 worldPosition = SvPositionToWorld(mainView, float4(float2(pixel) + 0.5, depth, 1.0));
    const int cellIndex = ReGIRWorldToCell(worldPosition);
    float3 center;
    float radius;
    if (!ReGIRGetCellVolume(cellIndex, center, radius))
    {
        return float3(0.16, 0.16, 0.16); // Outside the Onion's coverage.
    }

    if (ReGIRWorldToCell(center) != cellIndex)
    {
        return float3(1.0, 0.0, 1.0); // The two mappings disagree.
    }

    const uint hash = SobolBurleyHash(uint(cellIndex));
    const float3 color = 0.25 + 0.75 * float3(hash & 255u, (hash >> 8u) & 255u, (hash >> 16u) & 255u) / 255.0;
    const float distanceToCenter = saturate(length(worldPosition - center) / radius);
    return color * lerp(1.0, 0.45, distanceToCenter);
}

float3 ShowReservoirValue(float value)
{
    // Fixed stops across all stages: 0.1, 1, 10, 100, 1000, 10000.
    static const float3 colors[] = {
        float3(0, 0, 1), float3(0, 1, 1), float3(0, 1, 0),
        float3(1, 1, 0), float3(1, 0, 0), float3(1, 1, 1)
    };
    if (value <= 0.0)
    {
        return 0.0;
    }
    const float t = clamp(log10(value) + 1.0, 0.0, 5.0);
    const uint index = min(uint(t), 4u);
    return lerp(colors[index], colors[index + 1u], t - float(index));
}

float4 PSMain(VSOutput input) : SV_Target0
{
    const ViewData view = GetView(g_Scope.viewIndex);
    const float2 outputPosition = input.position.xy - view.viewRectMin.xy;
    const float2 viewUV = outputPosition * view.viewSizeAndInvSize.zw;

    [branch]
    if (g_Scope.showReGIR != 0)
    {
        return float4(ShowReGIRCell(viewUV), 1.0);
    }

    [branch]
    if (g_Scope.showNormals != 0)
    {
        const int3 px = int3(int2(outputPosition + view.inputViewRectMin.xy), 0);
        // The GBuffer already encodes world-space shading normals into [0, 1].
        // Reversed-Z clears to zero, where there is no surface normal to display.
        const float3 normalColor = g_SceneDepth.Load(px) > 0.0 ? g_GBufferNormal.Load(px).rgb : 0.0;
        return float4(normalColor, 1.0);
    }

    [branch]
    if (g_Scope.showConfidence != 0 || g_Scope.showGradient != 0
        || g_Scope.showReservoirWeight != 0 || g_Scope.showReservoirEnergy != 0 || g_Scope.showTemporalWinner != 0)
    {
        const ViewData mainView = GetView(g_Scope.mainViewIndex);
        const int2 extent = int2(mainView.viewSizeAndInvSize.xy);
        const int2 localPixel = clamp(int2(viewUV * float2(extent)), int2(0, 0), extent - 1);
        const int2 pixel = int2(mainView.viewRectMin.xy) + localPixel;

        [branch]
        if (g_Scope.showReservoirWeight != 0 || g_Scope.showReservoirEnergy != 0)
        {
            const ReSTIRDIReservoir reservoir = LoadReSTIRDIReservoirWeights(g_ReservoirWeights, pixel);
            const float value = g_Scope.showReservoirEnergy != 0
                ? GetReSTIRDIReservoirScore(reservoir) : reservoir.weight;
            return float4(ShowReservoirValue(value), 1.0);
        }

        [branch]
        if (g_Scope.showTemporalWinner != 0)
        {
            const uint winner = g_TemporalWinner.Load(int3(pixel, 0));
            return float4(0.0, winner == 1u ? 1.0 : 0.0, winner == 2u ? 1.0 : 0.0, 1.0);
        }

        [branch]
        if (g_Scope.showConfidence != 0)
        {
            // Inverted so the steady state is black: red distrusts diffuse history, green specular.
            const int3 px = int3(pixel, 0);
            const float2 distrusted = 1.0 - float2(g_DiffConfidence.Load(px), g_SpecConfidence.Load(px));
            return float4(OETF(float3(saturate(distrusted), 0.0)), 1.0);
        }

        // Use the same bilinear gradient sample as confidence. Red is diffuse, green specular.
        const uint blockSize = max(g_Scope.gradientBlockSize, 1u);
        uint gradientWidth;
        uint gradientHeight;
        g_LightGradient.GetDimensions(gradientWidth, gradientHeight);
        if (gradientWidth == 0 || gradientHeight == 0)
        {
            return float4(0.0, 0.0, 0.0, 1.0);
        }
        const float2 gradientUV = ((float2(localPixel) + 0.5) / float(blockSize))
            / float2(gradientWidth, gradientHeight);
        const float4 gradient = max(g_LightGradient.SampleLevel(g_GradientSampler, gradientUV, 0), 0.0);
        const float2 relative = gradient.xy / max(gradient.zw, 1e-6);
        return float4(OETF(float3(saturate(relative), 0.0)), 1.0);
    }

    // The pass is skipped in every other mode, so this is only reachable through a stale
    // constant. Black rather than the tonemap: this pass never presents the tonemap.
    return float4(0.0, 0.0, 0.0, 1.0);
}
