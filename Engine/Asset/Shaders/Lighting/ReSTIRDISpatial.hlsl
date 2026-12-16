#include <Shaders/ViewBindings.hlsli>
#include <Shaders/Lib/Color.hlsli>
#include <Shaders/Lib/Sample/MurmurHash3.hlsli>
#include <Shaders/Lib/Sample/SobolBurley.hlsli>
#include "DirectLightingCommon.hlsli"

struct ScopeParameters
{
    uint viewIndex;
    uint lightsReady;
    uint useRayTracedCorrection;
};
#include <Shaders/ScopeBindings.hlsli>

Texture2D<uint4>  g_TemporalSample     : register(t0, space2);
Texture2D<uint4>  g_TemporalWeights    : register(t1, space2);
Texture2D<float>  g_Depth              : register(t2, space2);
Texture2D<float4> g_Normal             : register(t3, space2);
Texture2D<float4> g_Surface            : register(t4, space2);
Texture2D<float4> g_BaseColor          : register(t5, space2);
Texture2D<float4> g_GeometricNormal    : register(t6, space2);
Texture2D<float4> g_ShadowOriginOffset : register(t7, space2);
SamplerState g_MaterialSampler : register(s0, space2);

RWTexture2D<uint4> g_FinalSample  : register(u0, space2);
RWTexture2D<uint4> g_FinalWeights : register(u1, space2);

// The boost count sizes the arrays. Keep regular <= boost <= 32 (accepted mask).
static const uint kSpatialSamples = 2u;
static const uint kDisocclusionBoostSamples = 8u;
static const float kTargetHistoryLength = 0.0; // Disable disocclusion boost.
static const float kSpatialRadius = 32.0;

// Interleave four phase-shifted R2 sequences, one per quadrant. Generate offsets
// directly on the disk instead of fetching a quantized neighbor offset table.
int2 SpatialOffset(uint index)
{
    const uint quadrant = index & 3u;
    const float2 phase = float2(MurmurHash3Random(0x243f6a88u, quadrant * 2u),
        MurmurHash3Random(0x243f6a88u, quadrant * 2u + 1u));
    const float2 uv = frac(phase + float((index >> 2u) + 1u) * float2(0.754877666, 0.569840291));
    const float angle = (float(quadrant) + uv.y) * 1.570796327;
    return int2(round(kSpatialRadius * sqrt(uv.x) * float2(cos(angle), sin(angle))));
}

GBufferData LoadSpatialGBuffer(int2 pixel)
{
    GBufferData surface = DecodeGBufferData(g_Normal, g_Surface, g_BaseColor, pixel);
    surface.Depth = g_Depth.Load(int3(pixel, 0));
    return surface;
}

bool IsSpatialMaterialSimilar(GBufferData a, GBufferData b)
{
    return abs(a.Roughness - b.Roughness) <= 0.5 * max(a.Roughness, b.Roughness)
        && abs(LuminanceRec709(a.SpecularColor - b.SpecularColor)) <= 0.25
        && abs(LuminanceRec709(a.DiffuseColor - b.DiffuseColor)) <= 0.25;
}

bool IsSpatialSurfaceSimilar(ViewData view, GBufferData center, GBufferData neighbor)
{
    if (neighbor.Depth <= 0.0 || neighbor.ShadingModelID != center.ShadingModelID)
    {
        return false;
    }
    const float a = ConvertFromDeviceZ(view, center.Depth);
    const float b = ConvertFromDeviceZ(view, neighbor.Depth);
    return abs(a - b) <= 0.1 * max(a, b)
        && dot(normalize(center.WorldNormal), normalize(neighbor.WorldNormal)) >= 0.5;
}

DirectLightingSurface SpatialSurface(ViewData view, int2 pixel, GBufferData gbuffer)
{
    return MakeDirectLightingSurface(gbuffer,
        SvPositionToWorld(view, float4(float2(pixel) + 0.5, gbuffer.Depth, 1.0)),
        DecodeNormal(g_GeometricNormal.Load(int3(pixel, 0)).xyz),
        g_ShadowOriginOffset.Load(int3(pixel, 0)).xyz,
        mul(view.invView, float4(0.0, 0.0, 0.0, 1.0)).xyz);
}

float EvaluateSpatialSource(ViewData view, int2 pixel, ReSTIRDIReservoir winner, LightData data)
{
    const DirectLightingSurface surface = SpatialSurface(view, pixel, LoadSpatialGBuffer(pixel));
    LightSample light;
    const float q = EvaluateReservoirTarget(surface, winner, data, g_MaterialSampler, light);
    if (g_Scope.useRayTracedCorrection != 0u && q > 0.0)
    {
        if (!TestDirectLightVisibility(g_RayTracingScene, surface, light,
                MakeDirectLightingSettings(surface.Geometry.WorldPosition), false))
        {
            return 0.0;
        }
    }
    return q;
}

ReSTIRDIReservoir ResampleSpatialPixel(ViewData view, int2 pixel, int2 minPx, int2 maxPx)
{
    const GBufferData center = LoadSpatialGBuffer(pixel);
    if (center.Depth <= 0.0 || center.ShadingModelID != SHADINGMODELID_DEFAULT_LIT)
    {
        return EmptyReSTIRDIReservoir();
    }

    // A valid surface can have M=0 after boiling rejection and still receive a neighbor.
    const DirectLightingSurface receiver = SpatialSurface(view, pixel, center);
    const ReSTIRDIReservoir initial = LoadReSTIRDIReservoir(g_TemporalSample, g_TemporalWeights, pixel);
    // Decide before spatial reuse adds any neighbor counts to M.
    const uint sampleCount = initial.M < kTargetHistoryLength
        ? kDisocclusionBoostSamples : kSpatialSamples;
    ReSTIRDIReservoir winner = initial;
    float totalM = initial.M;
    float weightSum = initial.targetPdf * initial.weight * initial.M;
    uint winnerIndex = sampleCount; // center
    uint accepted = 0u;
    int2 positions[kDisocclusionBoostSamples];
    float counts[kDisocclusionBoostSamples];

    const uint seed = MakeSobolBurleyPixelSeed(uint2(pixel - minPx), g_Scope.viewIndex)
        ^ SobolBurleyHash(view.frameNumber) ^ 0x9e3779b9u;
    const uint start = uint(MurmurHash3Random(seed, 0u) * 8192.0);
    [loop]
    for (uint i = 0u; i < sampleCount; ++i)
    {
        const int2 p = pixel + SpatialOffset(start + i);
        if (any(p < minPx) || any(p > maxPx) || all(p == pixel))
        {
            continue;
        }
        const GBufferData neighbor = LoadSpatialGBuffer(p);
        if (!IsSpatialSurfaceSimilar(view, center, neighbor) || !IsSpatialMaterialSimilar(center, neighbor))
        {
            continue;
        }

        const ReSTIRDIReservoir candidate = LoadReSTIRDIReservoir(g_TemporalSample, g_TemporalWeights, p);
        if (candidate.M <= 0.0)
        {
            continue;
        }
        // M-only sources still score the winner during bias correction.
        accepted |= 1u << i;
        positions[i] = p;
        counts[i] = candidate.M;
        totalM += candidate.M;
        if (!IsValidReSTIRDIReservoir(candidate))
        {
            continue;
        }

        LightSample light;
        const float q = EvaluateReservoirTarget(receiver, candidate,
            GetLight(GetReSTIRDIReservoirLightSlot(candidate)), g_MaterialSampler, light);
        const float weight = q * candidate.weight * candidate.M;
        if (UpdateWeightedReservoir(weightSum, weight, MurmurHash3Random(seed, i + 1u)))
        {
            winner = candidate;
            winnerIndex = i;
            winner.targetPdf = q;
            winner.sourcePdf = light.Pdf;
            winner.lightData &= ~kReSTIRDIReservoirFoundByBrdfBit;
            winner.visibility = 0u;
            winner.hitT = 0.0;
        }
    }

    if (accepted == 0u)
    {
        return initial;
    }
    if (!(weightSum > 0.0) || !isfinite(weightSum))
    {
        return EmptyReSTIRDIReservoir(totalM);
    }

    // Re-evaluate the same winner at every accepted source, including the center.
    const LightData data = GetLight(GetReSTIRDIReservoirLightSlot(winner));
    float selectedQ = winner.targetPdf;
    float mass = initial.M * winner.targetPdf;
    [loop]
    for (uint j = 0u; j < sampleCount; ++j)
    {
        if ((accepted & (1u << j)) != 0u)
        {
            const float q = EvaluateSpatialSource(view, positions[j], winner, data);
            mass += counts[j] * q;
            if (winnerIndex == j)
            {
                selectedQ = q;
            }
        }
    }

    winner.M = totalM;
    winner.weight = mass > 0.0 ? weightSum * (selectedQ / mass) / winner.targetPdf : 0.0;
    if (!(winner.weight > 0.0) || !isfinite(winner.weight))
    {
        return EmptyReSTIRDIReservoir(totalM);
    }
    return winner;
}

[numthreads(8, 8, 1)]
void CSMain(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    const ViewData view = GetView(g_Scope.viewIndex);
    const int2 minPx = int2(view.viewRectMin.xy);
    const int2 maxPx = minPx + int2(view.viewSizeAndInvSize.xy) - 1;
    const int2 pixel = int2(dispatchThreadId.xy);
    if (any(pixel < minPx) || any(pixel > maxPx))
    {
        return;
    }
    ReSTIRDIReservoir result = EmptyReSTIRDIReservoir();
    if (g_Scope.lightsReady != 0u)
    {
        result = ResampleSpatialPixel(view, pixel, minPx, maxPx);
    }
    StoreReSTIRDIReservoir(g_FinalSample, g_FinalWeights, pixel, result);
}
