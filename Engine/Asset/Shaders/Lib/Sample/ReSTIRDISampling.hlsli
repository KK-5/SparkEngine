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

// Reference: draw an independent BRDF direction per selected extended analytic light.
#ifndef RESTIR_DI_ANALYTIC_BRDF_PER_LIGHT
#define RESTIR_DI_ANALYTIC_BRDF_PER_LIGHT 0
#endif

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

// Only mesh emitters can be discovered by the global BRDF ray through the TLAS.
bool SupportSampleDirectLightWithBrdf(LightSample light, RayTracingLightingSettings settings)
{
    return light.Type == LIGHT_TYPE_EMISSIVE_MESH
        && light.Distance >= settings.RayBias && light.Distance <= settings.MaxDistance;
}

// Select the source before proposing any points on it. Outside ReGIR, triangle
// selection is still part of the mesh's conditional PDF.
ReGIRLightSlot SelectDirectLocalLight(int cellIndex, float randomSample,
    StructuredBuffer<ReGIRLightSlot> lightSlots, uint slotsPerCell)
{
    if (cellIndex < 0)
    {
        const uint index = min(uint(randomSample * g_ActiveLocalLightCount), g_ActiveLocalLightCount - 1u);
        ReGIRLightSlot slot;
        slot.lightSlotId = g_ActiveLocalLightSlots[index];
        slot.primitiveIndex = 0u;
        slot.weight = float(g_ActiveLocalLightCount);
        return slot;
    }
    const uint index = min(uint(randomSample * slotsPerCell), slotsPerCell - 1u);
    return lightSlots[uint(cellIndex) * slotsPerCell + index];
}

float2 DirectLightBrdfMisWeights(LightSample light, float brdfPdf)
{
    // Use the same uniform reference density on both sides. The local estimator
    // still uses the actual sampling weight from its ReGIR slot.
    const uint count = light.IsInfinite ? g_DirectionalLightCount : g_ActiveLocalLightCount;
    const uint attempts = light.IsInfinite ? kDirectInfiniteLightSamples : kDirectLocalLightSamples;
    const float lightPdf = light.Location.LightSlotId != INVALID_LIGHT_SLOT && count > 0u
        ? light.Pdf / float(count) : 0.0;
    const float2 densities = float2(attempts * lightPdf, kDirectBrdfSamples * brdfPdf);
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

// Light proposals compete with the single global BRDF technique.
void StreamDirectLightCandidate(DirectLightingSurface surface, LightSample light,
    float sourceScale, float lightRandom, bool competeWithBrdf, bool testGeometricNormal,
    inout float weightSum, inout WeightedDirectLightSample selected)
{
    float misWeight = 1.0;
    if (competeWithBrdf)
    {
        const float brdfPdf = EvaluateRayTracingBRDFPdf(surface.Material, surface.ViewDirection, light.Direction);
        misWeight = DirectLightBrdfMisWeights(light, brdfPdf).x;
    }
    StreamRISCandidate(surface, light, sourceScale * misWeight / light.Pdf, lightRandom,
        testGeometricNormal, false, weightSum, selected);
}

#if RESTIR_DI_ANALYTIC_BRDF_PER_LIGHT
// Reference only. Both proposals are conditional on the same light, so their
// balance denominator excludes the selection PMF. Either proposal can miss independently.
void StreamReferenceAnalyticPair(DirectLightingSurface surface, LightSamplingContext context,
    LightSampleLocation location, AnalyticLightData data, float sourceScale, float lightRandom,
    SobolSampleSequence sequence, uint attempt, bool testGeometricNormal,
    inout float weightSum, inout WeightedDirectLightSample selected)
{
    LightSample light;
    if (ReconstructAnalyticLightSample(context, location, data, light) && light.Pdf > 0.0)
    {
        const float brdfPdf = EvaluateRayTracingBRDFPdf(surface.Material, surface.ViewDirection, light.Direction);
        StreamRISCandidate(surface, light, sourceScale / (light.Pdf + brdfPdf), lightRandom,
            testGeometricNormal, false, weightSum, selected);
    }

    const float4 randomSample = SobolBurley4D(sequence.FrameNumber, kReGIRJitterDimension + 1u + attempt, sequence.Seed);
    BRDFSample brdf;
    if (!SampleRayTracingBRDF(surface.Material, surface.ViewDirection, randomSample.xyz, brdf))
    {
        return;
    }
    LightSample hit;
    if (SampleAnalyticLightFromDirection(context, location.LightSlotId, data, brdf.Direction, hit) && hit.Pdf > 0.0)
    {
        // Keep the conditional light PDF for reservoir reconstruction. Analytic
        // intersection does not bypass the winner's initial visibility test.
        StreamRISCandidate(surface, hit, sourceScale / (hit.Pdf + brdf.Pdf), randomSample.w,
            testGeometricNormal, false, weightSum, selected);
    }
}
#endif

void StreamAnalyticLightCandidates(DirectLightingSurface surface, LightSamplingContext context,
    uint slot, AnalyticLightData data, float2 coordinates, float sourceScale, float lightRandom,
    SobolSampleSequence sequence, uint attempt, bool testGeometricNormal,
    inout float weightSum, inout WeightedDirectLightSample selected)
{
    LightSampleLocation location = (LightSampleLocation)0;
    location.LightSlotId = slot;
    location.Coordinates = coordinates;
#if RESTIR_DI_ANALYTIC_BRDF_PER_LIGHT
    if (data.type == LIGHT_TYPE_RECT
        || (data.type == LIGHT_TYPE_DIRECTIONAL && data.directionalConeHeight > kDeltaConeHeight))
    {
        StreamReferenceAnalyticPair(surface, context, location, data, sourceScale, lightRandom,
            sequence, attempt, testGeometricNormal, weightSum, selected);
        return;
    }
#endif
    LightSample light;
    if (ReconstructAnalyticLightSample(context, location, data, light) && light.Pdf > 0.0)
    {
        StreamDirectLightCandidate(surface, light, sourceScale, lightRandom,
            !light.IsDelta, testGeometricNormal, weightSum, selected);
    }
}

void StreamAnalyticBrdfHits(DirectLightingSurface surface, LightSamplingContext context,
    BRDFSample brdf, uint seed, uint attempt, bool testGeometricNormal,
    inout float weightSum, inout WeightedDirectLightSample selected)
{
    // Virtual lights do not occlude one another. Keep every hit, even when the
    // same direction also hits an emissive triangle. Visibility is tested on the winner.
    // TODO: Replace the local light scan with a light BVH.
    const uint count = g_ActiveLocalLightCount + g_DirectionalLightCount;
    const uint randomBase = 1u + 5u * kDirectLocalLightSamples + attempt * count;
    [loop]
    for (uint i = 0u; i < count; ++i)
    {
        uint slot;
        if (i < g_ActiveLocalLightCount)
        {
            slot = g_ActiveLocalLightSlots[i];
        }
        else
        {
            slot = g_DirectionalLightSlots[i - g_ActiveLocalLightCount];
        }
        const LightData data = GetLight(slot);
        if (data.type != LIGHT_TYPE_RECT && data.type != LIGHT_TYPE_DIRECTIONAL)
        {
            continue;
        }
        const AnalyticLightData analytic = DecodeAnalyticLight(data);
        LightSample light;
        if (!SampleAnalyticLightFromDirection(context, slot, analytic, brdf.Direction, light) || !(light.Pdf > 0.0))
        {
            continue;
        }
        const float misWeight = DirectLightBrdfMisWeights(light, brdf.Pdf).y;
        const float scale = misWeight / (float(kDirectBrdfSamples) * brdf.Pdf);
        StreamRISCandidate(surface, light, scale, MurmurHash3Random(seed, randomBase + i),
            testGeometricNormal, false, weightSum, selected);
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
            const ReGIRLightSlot slot = SelectDirectLocalLight(cellIndex, randomSample.x, lightSlots, slotsPerCell);
            if (slot.lightSlotId == INVALID_LIGHT_SLOT || !(slot.weight > 0.0))
            {
                continue;
            }
            const float reservoirRandom = MurmurHash3Random(localRandomSeed, randomIndex + 4u);
            const LightData data = GetLight(slot.lightSlotId);
            if (data.type != LIGHT_TYPE_EMISSIVE_MESH)
            {
                StreamAnalyticLightCandidates(surface, context, slot.lightSlotId, DecodeAnalyticLight(data),
                    randomSample.zw, slot.weight / float(kDirectLocalLightSamples), reservoirRandom,
                    sequence, i, testGeometricNormal, weightSum, selected);
                continue;
            }

            const EmissiveLightData mesh = DecodeEmissiveLight(data);
            const uint triangleCount = mesh.geometry.TriangleCount;
            if (triangleCount == 0u)
            {
                continue;
            }
            LightSampleLocation location;
            location.LightSlotId = slot.lightSlotId;
            location.PrimitiveIndex = cellIndex < 0
                ? min(uint(randomSample.y * float(triangleCount)), triangleCount - 1u) : slot.primitiveIndex;
            location.Coordinates = SampleUniformTriangle(randomSample.zw);
            LightSample light;
            if (!ReconstructEmissiveMeshSample(context, location, mesh, materialSampler, light) || !(light.Pdf > 0.0))
            {
                continue;
            }
            // ReGIR already selected the triangle. Cancel the mesh PDF's 1/T only in that case.
            const float sourceWeight = cellIndex < 0 ? slot.weight : slot.weight / float(triangleCount);

            StreamDirectLightCandidate(surface, light, sourceWeight / float(kDirectLocalLightSamples),
                reservoirRandom, SupportSampleDirectLightWithBrdf(light, settings),
                testGeometricNormal, weightSum, selected);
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
            const uint slot = g_DirectionalLightSlots[index];
            const float sourceScale = float(g_DirectionalLightCount) / float(kDirectInfiniteLightSamples);
            const float reservoirRandom = SobolBurley1D(sequence.FrameNumber, dimension, sequence.Seed);
            StreamAnalyticLightCandidates(surface, context, slot, DecodeAnalyticLight(GetLight(slot)),
                randomSample.zw, sourceScale, reservoirRandom, sequence, dimension,
                testGeometricNormal, weightSum, selected);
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

#if !RESTIR_DI_ANALYTIC_BRDF_PER_LIGHT
        StreamAnalyticBrdfHits(surface, context, brdfSample, sequence.Seed + sequence.FrameNumber,
            i, testGeometricNormal, weightSum, selected);
#endif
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
