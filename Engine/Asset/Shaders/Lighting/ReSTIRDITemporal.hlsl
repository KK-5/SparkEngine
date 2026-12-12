#include <Shaders/Lib/Temporal/TemporalHistoryValidation.hlsli>
#include <Shaders/Lib/Sample/ReSTIRDIReservoir.hlsli>
#include <Shaders/Lib/Sample/SobolBurley.hlsli>

struct ScopeParameters
{
    uint viewIndex;
    uint previousSampleValid;
    uint previousWeightsValid;
    uint previousDepthValid;
    uint previousNormalValid;
    uint previousSurfaceValid;
    uint lightsReady;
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

RWTexture2D<uint4> g_FinalSample             : register(u0, space2);
RWTexture2D<uint4> g_FinalWeights            : register(u1, space2);
RWTexture2D<int2>  g_TemporalSamplePositions : register(u2, space2);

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
        const uint count = history.M;
        history = EmptyReSTIRDIReservoir();
        history.M = count;
    }
    return history;
}

[numthreads(8, 8, 1)]
void CSMain(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    const ViewData view = GetView(g_Scope.viewIndex);
    int2 minPx, maxPx;
    TemporalViewPixelBounds(view, minPx, maxPx);
    const int2 pixel = int2(dispatchThreadId.xy);
    if (any(pixel < minPx) || any(pixel > maxPx))
    {
        return;
    }

    // Until reservoir combination, forward every initial record, including M-only estimates.
    const uint4 initialSample = g_InitialSample.Load(int3(pixel, 0));
    g_FinalSample[pixel] = initialSample;
    g_FinalWeights[pixel] = g_InitialWeights.Load(int3(pixel, 0));
    int2 gradientPixel = int2(-1, -1);
    const bool historyReady = view.temporalHistoryValid != 0 && g_Scope.previousSampleValid != 0
        && g_Scope.previousWeightsValid != 0 && g_Scope.previousDepthValid != 0
        && g_Scope.previousNormalValid != 0 && g_Scope.previousSurfaceValid != 0;
    if (historyReady && g_Scope.lightsReady != 0u && initialSample.w > 0u)
    {
        const TemporalSurface center = LoadTemporalSurface(g_Depth, g_Velocity, pixel);
        const float3 normal = normalize(DecodeNormal(g_Normal.Load(int3(pixel, 0)).xyz));
        TemporalSurfaceSearchSettings settings = (TemporalSurfaceSearchSettings)0;
        settings.NormalThreshold = 0.5;
        settings.DepthThreshold = 0.1;
        settings.EnableFallback = true;
        settings.EnablePermutation = CanPermuteTemporalHistory(view, center, normal, g_Depth, g_Normal, settings);

        const uint frameRandom = SobolBurleyHash(view.frameNumber);
        const uint seed = MakeSobolBurleyPixelSeed(uint2(pixel - minPx), g_Scope.viewIndex) ^ frameRandom;
        const TemporalSurfaceMatch match = FindTemporalSurface(view, center, normal,
            g_PreviousDepth, g_PreviousNormal, g_PreviousSurface, SHADINGMODELID_DEFAULT_LIT,
            settings, frameRandom, seed);
        if (match.Pixel.x >= 0)
        {
            LoadTemporalReservoir(match, gradientPixel);
        }
    }
    g_TemporalSamplePositions[pixel] = gradientPixel;
}
