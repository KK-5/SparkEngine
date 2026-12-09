#ifndef SPARK_LIB_RAY_TRACING_NEE_HLSLI
#define SPARK_LIB_RAY_TRACING_NEE_HLSLI

#include <Shaders/Lib/RayTracing/RayTracingLighting.hlsli>
#include <Shaders/Lib/Sample/LightWeightTreeSampling.hlsli>
#include <Shaders/Lib/Sample/MIS.hlsli>

// Actual technique allocations at a vertex, not material capabilities. A missing
// technique has count zero. With more than one sample, the caller must average
// each technique's contributions over its own sample count.
struct LightingSampleCounts
{
    uint LightSampleCount;
    uint BRDFSampleCount;
};

// One next-event-estimation sample. context.WorldPosition must be the receiver's
// original surface position; ray offsets affect visibility only. randomSample is
// supplied by the caller, independently of BRDF samples, and uniform in [0,1)^4.
DirectLightingSample EvaluateDirectLightingSample(GeometrySurface surface, RayTracingMaterial material,
    float3 V, LightSamplingContext context, StructuredBuffer<float> weightTree, uint leafBase,
    float4 randomSample, SamplerState materialSampler, RayTracingLightingSettings settings,
    LightingSampleCounts sampleCounts, float3 shadowOriginOffset)
{
    DirectLightingSample result = (DirectLightingSample)0;
    if (sampleCounts.LightSampleCount == 0u)
    {
        return result;
    }
    LightSample lightSample;
    float selectionPmf;
    if (!SampleLight(context, weightTree, leafBase, randomSample, materialSampler, lightSample, selectionPmf))
    {
        return result;
    }
    // A corrected ray origin approximates the smooth vertex-normal surface. The
    // original triangle's hemisphere must not reject it before tracing visibility.
    // Uncorrected surfaces retain the geometric check, including reference paths.
    if (!any(shadowOriginOffset != 0.0) && dot(surface.WorldGeometricNormal, lightSample.Direction) <= 0.0)
    {
        return result;
    }
    const BRDFResult brdf = EvaluateRayTracingBRDF(material, V, lightSample.Direction);
    if (!any(brdf.Diffuse + brdf.Specular > 0.0) || !any(lightSample.Radiance > 0.0))
    {
        return result;
    }
    result.HitDistance = lightSample.IsInfinite ? settings.MaxDistance : lightSample.Distance;
    if (!TraceSampledLightVisibility(surface, lightSample, settings, shadowOriginOffset))
    {
        return result;
    }

    const float lightPdf = selectionPmf * lightSample.Pdf;
    float brdfPdf = 0.0;
    // A competing technique needs both an allocated sample and support for the
    // same emitter event. Continuous BRDF sampling cannot generate delta lights.
    if (sampleCounts.BRDFSampleCount > 0u && lightSample.SupportsBSDFSampling && !lightSample.IsDelta)
    {
        brdfPdf = EvaluateRayTracingBRDFPdf(material, V, lightSample.Direction);
    }
    const float weight = MISPowerHeuristic(
        float(sampleCounts.LightSampleCount) * lightPdf,
        float(sampleCounts.BRDFSampleCount) * brdfPdf);
    const float3 incident = lightSample.Radiance * (weight / lightPdf);
    result.Diffuse = brdf.Diffuse * incident;
    result.Specular = brdf.Specular * incident;
    return result;
}

// Existing integrators keep their uncorrected visibility policy. Only callers
// supplying a displacement opt into smooth-surface shadow-origin correction.
DirectLightingSample EvaluateDirectLightingSample(GeometrySurface surface, RayTracingMaterial material,
    float3 V, LightSamplingContext context, StructuredBuffer<float> weightTree, uint leafBase,
    float4 randomSample, SamplerState materialSampler, RayTracingLightingSettings settings,
    LightingSampleCounts sampleCounts)
{
    return EvaluateDirectLightingSample(surface, material, V, context, weightTree, leafBase, randomSample,
        materialSampler, settings, sampleCounts, float3(0.0, 0.0, 0.0));
}

// Complete response for reference/path integrators.
float3 EvaluateDirectLighting(GeometrySurface surface, RayTracingMaterial material, float3 V,
    LightSamplingContext context, StructuredBuffer<float> weightTree, uint leafBase,
    float4 randomSample, SamplerState materialSampler, RayTracingLightingSettings settings,
    LightingSampleCounts sampleCounts)
{
    const DirectLightingSample result = EvaluateDirectLightingSample(surface, material, V, context, weightTree, leafBase,
        randomSample, materialSampler, settings, sampleCounts);
    return result.Diffuse + result.Specular;
}

// Adapts a ray hit to the light sampler's representation. Unknown/noncandidate
// emitters return zero through EvaluateLightPdf. Integrators need not construct
// LightSampleLocation or know how the sampler stores its lights.
float EvaluateLightPdfAtHit(LightSamplingContext context, RayTracingHit hit,
    StructuredBuffer<float> weightTree, uint leafBase)
{
    const uint lightSlotId = GetInstanceData(hit.InstanceIndex).LightSlotId;
    return EvaluateLightPdf(context, MakeEmissiveLightSampleLocation(hit, lightSlotId), weightTree, leafBase);
}

float EvaluateEmissionMISWeight(LightSamplingContext previousContext, RayTracingHit hit,
    StructuredBuffer<float> weightTree, uint leafBase,
    float previousBRDFPdf, LightingSampleCounts previousSampleCounts)
{
    // A camera hit has no previous BRDF sample. A path with no NEE at the
    // previous vertex has no competing light estimate either.
    if (previousSampleCounts.BRDFSampleCount == 0u || previousSampleCounts.LightSampleCount == 0u)
    {
        return 1.0;
    }
    const float lightPdf = EvaluateLightPdfAtHit(previousContext, hit, weightTree, leafBase);
    return MISPowerHeuristic(
        float(previousSampleCounts.BRDFSampleCount) * previousBRDFPdf,
        float(previousSampleCounts.LightSampleCount) * lightPdf);
}

#endif // SPARK_LIB_RAY_TRACING_NEE_HLSLI
