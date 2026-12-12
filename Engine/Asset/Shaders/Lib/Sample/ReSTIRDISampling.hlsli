#ifndef SPARK_LIB_RESTIR_DI_SAMPLING_HLSLI
#define SPARK_LIB_RESTIR_DI_SAMPLING_HLSLI

#include <Shaders/Lib/Color.hlsli>
#include <Shaders/Lib/RayTracing/RayTracingLighting.hlsli>
#include <Shaders/Lib/Sample/MIS.hlsli>
#include <Shaders/Lib/Sample/MurmurHash3.hlsli>
#include <Shaders/Lib/Sample/ReGIROnion.hlsli>
#include <Shaders/Lib/Sample/SobolBurley.hlsli>
#include <Shaders/Lib/Sample/WeightedReservoir.hlsli>

static const uint kDirectLocalLightSamples = 8u;
static const uint kDirectInfiniteLightSamples = 1u;
static const uint kDirectBrdfSamples = 1u;
static const uint kReGIRJitterDimension = kDirectLocalLightSamples + kDirectInfiniteLightSamples + kDirectBrdfSamples;

struct DirectLightingSurface
{
    GeometrySurface Geometry;
    RayTracingMaterial Material;
    float3 ViewDirection;
    float3 ShadowOriginOffset;
};

struct SobolSampleSequence
{
    uint FrameNumber;
    uint Seed;
};

struct WeightedDirectLightSample
{
    LightSample Light;
    BRDFResult Brdf;
    float Weight;
    // Unoccluded target score of the selected sample: the luminance of its BRDF applied to
    // the incident radiance. The reservoir record stores it beside the weight.
    float Target;
    bool FoundByBrdf;
};

LightSamplingContext MakeDirectLightingSamplingContext(float3 worldPosition)
{
    LightSamplingContext context;
    context.WorldPosition = worldPosition;
    context.MaterialMipLevel = 0.0;
    context.TwoSidedEmission = true; // Matches ray-hit emission.
    return context;
}

bool SupportSampleDirectLightWithBrdf(LightSample light, RayTracingLightingSettings settings)
{
    return light.Type == LIGHT_TYPE_EMISSIVE_MESH
        && light.Distance >= settings.RayBias && light.Distance <= settings.MaxDistance;
}

// Return the multiplier to use with the sample's conditional PDF.
float SampleDirectLocalLight(LightSamplingContext context, int cellIndex, float4 randomSample,
    StructuredBuffer<ReGIRLightSlot> lightSlots, uint slotsPerCell, SamplerState materialSampler,
    out LightSample light)
{
    if (cellIndex < 0)
    {
        const uint index = min(uint(randomSample.x * g_ActiveLocalLightCount), g_ActiveLocalLightCount - 1u);
        return SampleSelectedLight(context, g_ActiveLocalLightSlots[index], randomSample.yzw, materialSampler, light)
            ? float(g_ActiveLocalLightCount) : 0.0;
    }

    const uint index = min(uint(randomSample.x * slotsPerCell), slotsPerCell - 1u);
    const ReGIRLightSlot slot = lightSlots[uint(cellIndex) * slotsPerCell + index];
    if (slot.lightSlotId == INVALID_LIGHT_SLOT)
    {
        light = (LightSample)0;
        return 0.0;
    }

    LightSampleLocation location;
    location.LightSlotId = slot.lightSlotId;
    location.PrimitiveIndex = slot.primitiveIndex;
    location.Coordinates = randomSample.zw;
    const LightData data = GetLight(slot.lightSlotId);
    if (data.type == LIGHT_TYPE_EMISSIVE_MESH)
    {
        const EmissiveLightData mesh = DecodeEmissiveLight(data);
        location.Coordinates = SampleUniformTriangle(randomSample.zw);
        // ReGIR has already resampled the triangle. Cancel 1/T in the mesh PDF.
        return ReconstructEmissiveMeshSample(context, location, mesh, materialSampler, light)
            ? slot.weight / float(mesh.geometry.TriangleCount) : 0.0;
    }
    return ReconstructAnalyticLightSample(context, location, DecodeAnalyticLight(data), light) ? slot.weight : 0.0;
}

float2 DirectLightBrdfMisWeights(LightSample light, float brdfPdf)
{
    // Both techniques can evaluate the same reference light density at a mesh
    // point. The local estimator still uses the sampling weight from its ReGIR slot.
    const float localPdf = light.Location.LightSlotId != INVALID_LIGHT_SLOT
        ? light.Pdf / float(g_ActiveLocalLightCount) : 0.0;
    const float2 densities = float2(kDirectLocalLightSamples * localPdf, kDirectBrdfSamples * brdfPdf);
    return MISBalanceHeuristic(densities);
}

float EvaluateDirectLightTarget(DirectLightingSurface surface, LightSample candidate,
    bool testGeometricNormal, out BRDFResult brdf)
{
    brdf = (BRDFResult)0;
    if (!any(candidate.Radiance > 0.0)
        || (testGeometricNormal && dot(surface.Geometry.WorldGeometricNormal, candidate.Direction) <= 0.0))
    {
        return 0.0;
    }

    brdf = EvaluateRayTracingBRDF(surface.Material, surface.ViewDirection, candidate.Direction);
    return LuminanceRec709((brdf.Diffuse + brdf.Specular) * max(candidate.Radiance, 0.0));
}

void StreamRISCandidate(DirectLightingSurface surface, LightSample candidate,
    float contributionScale, float randomSample, bool testGeometricNormal, bool foundByBrdf,
    inout float weightSum, inout WeightedDirectLightSample selected)
{
    if (!(contributionScale > 0.0))
    {
        return;
    }
    BRDFResult brdf;
    const float target = EvaluateDirectLightTarget(surface, candidate, testGeometricNormal, brdf);
    const float weight = contributionScale * target;
    if (!(weight > 0.0) || !isfinite(weight))
    {
        return;
    }

    if (UpdateWeightedReservoir(weightSum, weight, randomSample))
    {
        selected.Light = candidate;
        selected.Brdf = brdf;
        selected.FoundByBrdf = foundByBrdf;
        selected.Target = target;
    }
}

WeightedDirectLightSample SampleReSTIRDI(DirectLightingSurface surface, RayTracingLightingSettings settings,
    StructuredBuffer<ReGIRLightSlot> lightSlots, uint slotsPerCell, SamplerState materialSampler,
    SobolSampleSequence sequence)
{
    WeightedDirectLightSample selected = (WeightedDirectLightSample)0;
    const LightSamplingContext context = MakeDirectLightingSamplingContext(surface.Geometry.WorldPosition);
    float weightSum = 0.0;
    const bool testGeometricNormal = !any(surface.ShadowOriginOffset != 0.0);

    // Each technique averages over its own attempts, including misses. Apply
    // that denominator before streaming so the reservoir sums all techniques.
    if (g_ActiveLocalLightCount > 0u)
    {
        const float3 jitter = SobolBurley3D(sequence.FrameNumber, kReGIRJitterDimension, sequence.Seed) - 0.5;
        const float3 lookupPosition = context.WorldPosition + jitter * ReGIRGetJitterScale(context.WorldPosition);
        const int cellIndex = ReGIRWorldToCell(lookupPosition);
        const uint localRandomSeed = sequence.Seed + sequence.FrameNumber;
        [loop]
        for (uint i = 0u; i < kDirectLocalLightSamples; ++i)
        {
            // Reserve an index for triangle selection even when the cell has already chosen it.
            const uint randomIndex = 1u + 5u * i;
            const float4 randomSample = float4(
                MurmurHash3Random(localRandomSeed, randomIndex),
                cellIndex < 0 ? MurmurHash3Random(localRandomSeed, randomIndex + 1u) : 0.0,
                MurmurHash3Random(localRandomSeed, randomIndex + 2u),
                MurmurHash3Random(localRandomSeed, randomIndex + 3u));
            LightSample light;
            const float sourceWeight = SampleDirectLocalLight(context, cellIndex, randomSample,
                lightSlots, slotsPerCell, materialSampler, light);
            if (!(sourceWeight > 0.0 && light.Pdf > 0.0))
            {
                continue;
            }

            float misWeight = 1.0;
            if (SupportSampleDirectLightWithBrdf(light, settings))
            {
                const float brdfPdf = EvaluateRayTracingBRDFPdf(surface.Material, surface.ViewDirection, light.Direction);
                misWeight = DirectLightBrdfMisWeights(light, brdfPdf).x;
            }
            const float scale = (sourceWeight / float(kDirectLocalLightSamples)) * misWeight / light.Pdf;
            const float reservoirRandom = MurmurHash3Random(localRandomSeed, randomIndex + 4u);
            StreamRISCandidate(surface, light, scale, reservoirRandom,
                testGeometricNormal, false, weightSum, selected);
        }
    }

    if (g_DirectionalLightCount > 0u)
    {
        [loop]
        for (uint i = 0u; i < kDirectInfiniteLightSamples; ++i)
        {
            const uint dimension = kDirectLocalLightSamples + i;
            const float4 randomSample = SobolBurley4D(sequence.FrameNumber, dimension, sequence.Seed);
            const uint index = min(uint(randomSample.x * g_DirectionalLightCount), g_DirectionalLightCount - 1u);
            LightSample light;
            if (!SampleSelectedLight(context, g_DirectionalLightSlots[index], randomSample.yzw, materialSampler, light)
                || !(light.Pdf > 0.0))
            {
                continue;
            }
            const float scale = (float(g_DirectionalLightCount) / float(kDirectInfiniteLightSamples)) / light.Pdf;
            const float reservoirRandom = SobolBurley1D(sequence.FrameNumber, dimension, sequence.Seed);
            StreamRISCandidate(surface, light, scale, reservoirRandom,
                testGeometricNormal, false, weightSum, selected);
        }
    }

    [loop]
    for (uint i = 0u; i < kDirectBrdfSamples; ++i)
    {
        const uint dimension = kDirectLocalLightSamples + kDirectInfiniteLightSamples + i;
        const float3 randomSample = SobolBurley3D(sequence.FrameNumber, dimension, sequence.Seed);
        BRDFSample brdfSample;
        if (!SampleRayTracingBRDF(surface.Material, surface.ViewDirection, randomSample, brdfSample)
            || (testGeometricNormal && dot(surface.Geometry.WorldGeometricNormal, brdfSample.Direction) <= 0.0))
        {
            continue;
        }

        const RayDesc ray = MakeDirectLightingReceiverRay(surface.Geometry, brdfSample.Direction, settings);
        RayTracingHit hit;
        if (!TraceClosestOpaqueTriangle(ray, settings.InstanceMask, hit))
        {
            continue;
        }

        LightSample light;
        if (!ReconstructEmissiveLightSample(context, hit, materialSampler, light) || !(light.Pdf > 0.0))
        {
            continue;
        }
        const float misWeight = DirectLightBrdfMisWeights(light, brdfSample.Pdf).y;
        const float scale = misWeight / (float(kDirectBrdfSamples) * brdfSample.Pdf);
        const float reservoirRandom = SobolBurley1D(sequence.FrameNumber, dimension, sequence.Seed);
        StreamRISCandidate(surface, light, scale, reservoirRandom,
            testGeometricNormal, true, weightSum, selected);
    }

    const float weight = selected.Target > 0.0 ? weightSum / selected.Target : 0.0;
    selected.Weight = isfinite(weight) ? weight : 0.0;
    return selected;
}

#endif // SPARK_LIB_RESTIR_DI_SAMPLING_HLSLI
