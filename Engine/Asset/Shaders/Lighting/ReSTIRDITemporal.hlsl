#include <Shaders/Lib/Temporal/TemporalHistoryValidation.hlsli>
#include "DirectLightingCommon.hlsli"
#include <Shaders/Lib/Sample/SobolBurley.hlsli>

// Set to 0 to compare against RTXDI DI's winner-only bias correction.
#ifndef RESTIR_DI_TEMPORAL_TALBOT_MIS
#define RESTIR_DI_TEMPORAL_TALBOT_MIS 1
#endif

// Only affects the confidence propagated by the Talbot path.
#ifndef RESTIR_DI_TEMPORAL_M_FACTOR
#define RESTIR_DI_TEMPORAL_M_FACTOR 1
#endif

struct ScopeParameters
{
    uint viewIndex;
    uint previousSampleValid;
    uint previousWeightsValid;
    uint previousDepthValid;
    uint previousNormalValid;
    uint previousSurfaceValid;
    uint previousBaseColorValid;
    uint previousGeometricNormalValid;
    uint previousShadowOriginOffsetValid;
    uint lightsReady;
    uint useRayTracedCorrection;
    uint recordWinner;
};
#include <Shaders/ScopeBindings.hlsli>

Texture2D<uint4>  g_InitialSample    : register(t0, space2);
Texture2D<uint4>  g_InitialWeights   : register(t1, space2);
Texture2D<uint4>  g_PreviousSample   : register(t2, space2);
Texture2D<uint4>  g_PreviousWeights  : register(t3, space2);
Texture2D<float>  g_Depth            : register(t4, space2);
Texture2D<float4> g_Normal           : register(t5, space2);
Texture2D<float4> g_Velocity         : register(t6, space2);
Texture2D<float>  g_PreviousDepth    : register(t7, space2);
Texture2D<float4> g_PreviousNormal   : register(t8, space2);
Texture2D<float4> g_PreviousSurface  : register(t9, space2);

Texture2D<float4> g_Surface                    : register(t10, space2);
Texture2D<float4> g_BaseColor                  : register(t11, space2);
Texture2D<float4> g_GeometricNormal            : register(t12, space2);
Texture2D<float4> g_ShadowOriginOffset         : register(t13, space2);
Texture2D<float4> g_PreviousBaseColor          : register(t14, space2);
Texture2D<float4> g_PreviousGeometricNormal    : register(t15, space2);
Texture2D<float4> g_PreviousShadowOriginOffset : register(t16, space2);
RaytracingAccelerationStructure g_PreviousScene : register(t17, space2);
SamplerState g_MaterialSampler : register(s0, space2);

RWTexture2D<uint4> g_FinalSample             : register(u0, space2);
RWTexture2D<uint4> g_FinalWeights            : register(u1, space2);
RWTexture2D<int2>  g_TemporalSamplePositions : register(u2, space2);
RWTexture2D<uint>  g_TemporalWinner          : register(u3, space2);

// Capture the gradient source before mapping the light into the current scene. The
// returned reservoir is the input to temporal combination, including any M-only history.
ReSTIRDIReservoir LoadTemporalReservoir(TemporalSurfaceMatch match, out int2 gradientPixel)
{
    gradientPixel = int2(-1, -1);
    ReSTIRDIReservoir history = LoadReSTIRDIReservoir(g_PreviousSample, g_PreviousWeights, match.Pixel);
    if (!IsValidReSTIRDIReservoir(history))
    {
        return history;
    }

    const uint slot = GetReSTIRDIReservoirLightSlot(history);
    const LightData previous = GetLightBySlot(slot, true);
    if (!match.Fallback && previous.type != LIGHT_TYPE_INVALID && history.weight > 0.0)
    {
        gradientPixel = match.Pixel;
    }
    if (!IsReSTIRDILightMappingValid(previous, GetLightBySlot(slot, false), history.primitiveIndex))
    {
        history = EmptyReSTIRDIReservoir(history.M);
    }
    return history;
}

// Reconstruct the same light coordinates at the destination receiver, including moving lights.
float EvaluateTemporalTarget(DirectLightingSurface surface, ReSTIRDIReservoir reservoir,
    LightData data, out LightSample light)
{
    if (!ReconstructLightSample(MakeDirectLightingSamplingContext(surface.Geometry.WorldPosition),
            MakeReSTIRDIReservoirLocation(reservoir), data, g_MaterialSampler, light)
        || !(light.Pdf > 0.0) || !isfinite(light.Pdf))
    {
        return 0.0;
    }
    BRDFResult brdf;
    const float target = EvaluateDirectLightTarget(surface, light, !any(surface.ShadowOriginOffset != 0.0), brdf);
    const float q = target / light.Pdf;
    return q > 0.0 && isfinite(q) ? q : 0.0;
}

float EvaluatePreviousTarget(DirectLightingSurface previous, ReSTIRDIReservoir candidate,
    out float unoccludedQ)
{
    unoccludedQ = 0.0;
    const uint slot = GetReSTIRDIReservoirLightSlot(candidate);
    const LightData data = GetLightBySlot(slot, true);
    if (!IsReSTIRDILightMappingValid(GetLight(slot), data, candidate.primitiveIndex))
    {
        return 0.0;
    }

    LightSample light;
    const float q = EvaluateTemporalTarget(previous, candidate, data, light);
    unoccludedQ = q;
    if (g_Scope.useRayTracedCorrection != 0u && q > 0.0)
    {
        const RayTracingLightingSettings settings = MakeDirectLightingSettings(previous.Geometry.WorldPosition);
        if (!TestDirectLightVisibility(g_PreviousScene, previous, light, settings, false))
        {
            return 0.0;
        }
    }
    return q;
}

// RTXDI fused Pairwise MIS, adapted to the two temporal representatives.
// https://github.com/NVIDIA-RTX/RTXDI-Library/blob/main/Include/Rtxdi/DI/PairwiseStreaming.hlsli#L55-L58
// https://github.com/NVIDIA-RTX/RTXDI-Library/blob/main/Include/Rtxdi/Utils/Math.hlsli#L106-L112
float TemporalMFactor(float previousQ, float currentQ)
{
    if (previousQ <= 0.0 || currentQ >= previousQ)
    {
        return 1.0;
    }
    const float ratio = currentQ / previousQ;
    const float square = ratio * ratio;
    const float fourth = square * square;
    return fourth * fourth;
}

// Lin et al., "Generalized Resampled Importance Sampling: Foundations of ReSTIR"
// (SIGGRAPH 2022), Eq. (36) and Sec. 6.2 on confidence-weighted reservoir merging.
// https://graphics.cs.utah.edu/research/projects/gris/sig22_GRIS.pdf
float TemporalCandidateWeight(DirectLightingSurface previous, ReSTIRDIReservoir candidate,
    float qCurrent, float currentM, float historyM, bool fromHistory, out float mFactor)
{
    mFactor = 1.0;
    if (!IsValidReSTIRDIReservoir(candidate) || !(candidate.weight > 0.0))
    {
        return 0.0;
    }
    if (!(qCurrent > 0.0))
    {
#if RESTIR_DI_TEMPORAL_TALBOT_MIS && RESTIR_DI_TEMPORAL_M_FACTOR
        // A valid history sample lost all support. Its stored target is the
        // unoccluded score at the source, so no visibility ray is needed.
        if (fromHistory)
        {
            mFactor = TemporalMFactor(candidate.targetPdf, 0.0);
        }
#endif
        return 0.0;
    }

#if RESTIR_DI_TEMPORAL_TALBOT_MIS
    // Evaluate both source densities at this same candidate, even if the other
    // reservoir only carries M. Previous-frame visibility follows the correction mode.
    float unoccludedQ;
    const float qPrevious = EvaluatePreviousTarget(previous, candidate, unoccludedQ);
#if RESTIR_DI_TEMPORAL_M_FACTOR
    mFactor = TemporalMFactor(unoccludedQ, qCurrent);
#endif
    const float currentMass = currentM * qCurrent;
    const float historyMass = historyM * qPrevious;
    const float denominator = currentMass + historyMass;
    const float mis = denominator > 0.0 ? (fromHistory ? historyMass : currentMass) / denominator : 0.0;
    return qCurrent * candidate.weight * mis;
#else
    return qCurrent * candidate.weight * (fromHistory ? historyM : currentM);
#endif
}

ReSTIRDIReservoir CombineTemporalReservoirs(DirectLightingSurface current, DirectLightingSurface previous,
    ReSTIRDIReservoir initial, ReSTIRDIReservoir history, float randomSample, out bool selectedPrevious)
{
    const float maxHistoryLength = 20.0;
    const float currentM = initial.M;
    const float historyM = min(history.M, maxHistoryLength * currentM);
    ReSTIRDIReservoir winner = initial;

    // Stream both representatives using the current receiver's target. Clamping M leaves W intact.
    float currentFactor;
    float historyFactor = 1.0;
    float weightSum = TemporalCandidateWeight(previous, initial, initial.targetPdf,
        currentM, historyM, false, currentFactor);
    selectedPrevious = false;
    if (IsValidReSTIRDIReservoir(history))
    {
        LightSample light;
        const float q = EvaluateTemporalTarget(current, history,
            GetLight(GetReSTIRDIReservoirLightSlot(history)), light);
        const float historyWeight = TemporalCandidateWeight(previous, history, q,
            currentM, historyM, true, historyFactor);
        selectedPrevious = UpdateWeightedReservoir(weightSum, historyWeight, randomSample);
        if (selectedPrevious)
        {
            winner = history;
            winner.targetPdf = q;
            winner.sourcePdf = light.Pdf;
            // A BRDF hit and visibility only apply at the original receiver.
            winner.lightData &= ~kReSTIRDIReservoirFoundByBrdfBit;
            winner.visibility = 0u;
            winner.hitT = 0.0;
        }
    }
    // Both candidates constrain future confidence, regardless of which won.
    // This draw and its normalization use the original capped historyM.
    const float totalM = currentM + historyM * min(currentFactor, historyFactor);
    if (!(weightSum > 0.0) || !isfinite(weightSum))
    {
        return EmptyReSTIRDIReservoir(totalM);
    }

    const float qCurrent = winner.targetPdf;
    winner.M = totalM;
#if RESTIR_DI_TEMPORAL_TALBOT_MIS
    // Each candidate already includes its confidence-weighted MIS factor.
    winner.weight = weightSum / qCurrent;
#else
    // Both sources score the same winner, even when history contributed only its count.
    float unoccludedQ;
    const float qPrevious = EvaluatePreviousTarget(previous, winner, unoccludedQ);
    const float pi = selectedPrevious ? qPrevious : qCurrent;
    const float piSum = currentM * qCurrent + historyM * qPrevious;
    winner.weight = piSum > 0.0 ? (weightSum * (pi / piSum)) / qCurrent : 0.0;
#endif
    if (!(winner.weight > 0.0) || !isfinite(winner.weight))
    {
        return EmptyReSTIRDIReservoir(totalM);
    }
    return winner;
}

ReSTIRDIReservoir ResampleTemporalPixel(ViewData view, int2 pixel, int2 minPx,
    out int2 gradientPixel, out bool selectedPrevious)
{
    ReSTIRDIReservoir result = LoadReSTIRDIReservoir(g_InitialSample, g_InitialWeights, pixel);
    gradientPixel = int2(-1, -1);
    selectedPrevious = false;
    const bool historyReady = view.temporalHistoryValid != 0 && g_Scope.previousSampleValid != 0
        && g_Scope.previousWeightsValid != 0 && g_Scope.previousDepthValid != 0
        && g_Scope.previousNormalValid != 0 && g_Scope.previousSurfaceValid != 0
        && g_Scope.previousBaseColorValid != 0 && g_Scope.previousGeometricNormalValid != 0
        && g_Scope.previousShadowOriginOffsetValid != 0;
    if (historyReady && g_Scope.lightsReady != 0u && result.M > 0.0)
    {
        const TemporalSurface center = LoadTemporalSurface(g_Depth, g_Velocity, pixel);
        const float3 normal = normalize(DecodeNormal(g_Normal.Load(int3(pixel, 0)).xyz));
        TemporalSurfaceSearchSettings settings = (TemporalSurfaceSearchSettings)0;
        settings.NormalThreshold = 0.5;
        settings.DepthThreshold = 0.1;
        settings.EnableFallback = false;
        settings.EnablePermutation = CanPermuteTemporalHistory(view, center, normal, g_Depth, g_Normal, settings);

        const uint frameRandom = SobolBurleyHash(view.frameNumber);
        const uint seed = MakeSobolBurleyPixelSeed(uint2(pixel - minPx), g_Scope.viewIndex) ^ frameRandom;
        const TemporalSurfaceMatch match = FindTemporalSurface(view, center, normal,
            g_PreviousDepth, g_PreviousNormal, g_PreviousSurface, SHADINGMODELID_DEFAULT_LIT,
            settings, frameRandom, seed);
        if (match.Pixel.x >= 0)
        {
            const ReSTIRDIReservoir history = LoadTemporalReservoir(match, gradientPixel);
            if (history.M > 0.0)
            {
                const DirectLightingSurface current = MakeDirectLightingSurface(
                    DecodeGBufferData(g_Normal, g_Surface, g_BaseColor, pixel),
                    SvPositionToWorld(view, float4(float2(pixel) + 0.5, center.DeviceZ, 1.0)),
                    DecodeNormal(g_GeometricNormal.Load(int3(pixel, 0)).xyz),
                    g_ShadowOriginOffset.Load(int3(pixel, 0)).xyz,
                    mul(view.invView, float4(0.0, 0.0, 0.0, 1.0)).xyz);
                const int2 p = match.Pixel;
                const DirectLightingSurface previous = MakeDirectLightingSurface(
                    DecodeGBufferData(g_PreviousNormal, g_PreviousSurface, g_PreviousBaseColor, p),
                    PreviousSurfaceWorldPosition(view, p, g_PreviousDepth.Load(int3(p, 0))),
                    DecodeNormal(g_PreviousGeometricNormal.Load(int3(p, 0)).xyz),
                    g_PreviousShadowOriginOffset.Load(int3(p, 0)).xyz,
                    mul(view.prevInvView, float4(0.0, 0.0, 0.0, 1.0)).xyz);
                // Keep the replacement draw independent of the history search offsets.
                result = CombineTemporalReservoirs(current, previous, result, history,
                    MurmurHash3Random(seed, 20u), selectedPrevious);
            }
        }
    }
    return result;
}

// TODO: Benchmark a wave reduction against this two-stage 8x8 group reduction.
groupshared float2 s_BoilingWeights[64];
groupshared float2 s_BoilingColumns[8];

bool IsBoilingOutlier(uint groupIndex, float weight)
{
    const float strength = 0.2;
    const float thresholdScale = 10.0 / max(strength, 1e-6) - 9.0;

    // Only positive normalized weights contribute to the sum and count.
    s_BoilingWeights[groupIndex] = weight > 0.0 ? float2(weight, 1.0) : float2(0.0, 0.0);
    GroupMemoryBarrierWithGroupSync();

    if (groupIndex < 8u)
    {
        float2 column = 0.0;
        [unroll]
        for (uint row = 0u; row < 8u; ++row)
        {
            column += s_BoilingWeights[row * 8u + groupIndex];
        }
        s_BoilingColumns[groupIndex] = column;
    }
    GroupMemoryBarrierWithGroupSync();

    float2 total = 0.0;
    [unroll]
    for (uint i = 0u; i < 8u; ++i)
    {
        total += s_BoilingColumns[i];
    }
    if (total.y == 0.0)
    {
        return false;
    }
    return weight > (total.x / total.y) * thresholdScale;
}

[numthreads(8, 8, 1)]
void CSMain(uint3 dispatchThreadId : SV_DispatchThreadID, uint groupIndex : SV_GroupIndex)
{
    const ViewData view = GetView(g_Scope.viewIndex);
    int2 minPx, maxPx;
    TemporalViewPixelBounds(view, minPx, maxPx);
    const int2 pixel = int2(dispatchThreadId.xy);
    const bool inBounds = all(pixel >= minPx) && all(pixel <= maxPx);

    ReSTIRDIReservoir result = EmptyReSTIRDIReservoir();
    int2 gradientPixel = int2(-1, -1);
    bool selectedPrevious = false;
    if (inBounds)
    {
        result = ResampleTemporalPixel(view, pixel, minPx, gradientPixel, selectedPrevious);
    }

    // Out-of-view threads contribute zero and must reach both group barriers.
    if (IsBoilingOutlier(groupIndex, result.weight))
    {
        // Discard M as well, but keep the matched pixel for gradients.
        result = EmptyReSTIRDIReservoir();
    }
    if (!inBounds)
    {
        return;
    }

    StoreReSTIRDIReservoir(g_FinalSample, g_FinalWeights, pixel, result);
    g_TemporalSamplePositions[pixel] = gradientPixel;
    [branch]
    if (g_Scope.recordWinner != 0u)
    {
        // Empty estimates can carry M even when no representative survived normalization.
        g_TemporalWinner[pixel] = IsValidReSTIRDIReservoir(result) ? (selectedPrevious ? 2u : 1u) : 0u;
    }
}
