// Surface, ray settings and sample reconstruction shared by the ReSTIR DI passes.
#ifndef SPARK_LIB_DIRECT_LIGHTING_COMMON_HLSLI
#define SPARK_LIB_DIRECT_LIGHTING_COMMON_HLSLI

#include <Shaders/Lib/DeferredShadingCommon.hlsli>
#include <Shaders/Lib/RayTracing/RayTracingDirectLighting.hlsli>
#include <Shaders/Lib/Sample/ReSTIRDIReservoir.hlsli>

// `worldGeometricNormal` need not be normalized.
DirectLightingSurface MakeDirectLightingSurface(GBufferData gbuffer, float3 worldPosition,
    float3 worldGeometricNormal, float3 shadowOriginOffset, float3 eye)
{
    DirectLightingSurface surface = (DirectLightingSurface)0;
    surface.Geometry.WorldPosition = worldPosition;
    surface.Geometry.WorldGeometricNormal = normalize(worldGeometricNormal);
    surface.Material.WorldNormal = normalize(gbuffer.WorldNormal);
    surface.Material.Inputs.Roughness = gbuffer.Roughness;
    surface.Material.DiffuseColor = gbuffer.DiffuseColor;
    surface.Material.SpecularColor = gbuffer.SpecularColor;
    surface.ViewDirection = normalize(eye - worldPosition);
    surface.ShadowOriginOffset = shadowOriginOffset;
    return surface;
}

// Ray bias from the receiver's world position, no distance limit, every layer.
RayTracingLightingSettings MakeDirectLightingSettings(float3 worldPosition)
{
    RayTracingLightingSettings settings;
    settings.RayBias = max(1e-4, max(abs(worldPosition.x), max(abs(worldPosition.y), abs(worldPosition.z))) * 2e-6);
    settings.MaxDistance = 1e30;
    settings.InstanceMask = 0xFF;
    return settings;
}

bool TestDirectLightVisibility(RaytracingAccelerationStructure scene, DirectLightingSurface surface,
    LightSample light, RayTracingLightingSettings settings, bool foundByBrdf)
{
    RayDesc shadowRay;
    if (!foundByBrdf && MakeSampledLightShadowRay(surface.Geometry, light, settings, surface.ShadowOriginOffset, shadowRay))
    {
        if (!TraceOpaqueVisibility(scene, shadowRay, settings.InstanceMask))
        {
            return false;
        }
    }

    // BRDF proposals found the emitter on this ray in the reference frame. In the other frame
    // it needs a fresh test. Light proposals for mesh emitters use the same admissibility test.
    if (SupportSampleDirectLightWithBrdf(light, settings))
    {
        RayDesc receiverRay = MakeDirectLightingReceiverRay(surface.Geometry, light.Direction, settings);
        receiverRay.TMax = light.Distance - settings.RayBias;
        if (receiverRay.TMax > receiverRay.TMin)
        {
            return TraceOpaqueVisibility(scene, receiverRay, settings.InstanceMask);
        }
    }
    return true;
}

// The sampling result as a reservoir record. M is one: each source's candidate count is
// already folded into the streaming weights.
ReSTIRDIReservoir MakeReservoirFromSelected(WeightedDirectLightSample selected)
{
    const float sourcePdf = selected.Light.Pdf;
    if (!(sourcePdf > 0.0) || !isfinite(sourcePdf))
    {
        return EmptyReSTIRDIReservoir(1.0);
    }

    const float targetPdf = selected.Target / sourcePdf;
    const float weight = selected.Weight * sourcePdf;
    return MakeReSTIRDIReservoir(selected.Light.Location, targetPdf, weight, sourcePdf,
        selected.FoundByBrdf, 1.0);
}

// Reconstruct the same light coordinates at the destination receiver, including moving lights.
float EvaluateReservoirTarget(DirectLightingSurface surface, ReSTIRDIReservoir reservoir,
    LightData data, SamplerState materialSampler, out LightSample light)
{
    if (!ReconstructLightSample(MakeDirectLightingSamplingContext(surface.Geometry.WorldPosition),
            MakeReSTIRDIReservoirLocation(reservoir), data, materialSampler, light)
        || !(light.Pdf > 0.0) || !isfinite(light.Pdf))
    {
        return 0.0;
    }
    BRDFResult brdf;
    const float target = EvaluateDirectLightTarget(surface, light, !any(surface.ShadowOriginOffset != 0.0), brdf);
    const float q = target / light.Pdf;
    return q > 0.0 && isfinite(q) ? q : 0.0;
}

// Test visibility and shade at the same quantized light coordinates.
bool ReconstructReservoirLight(DirectLightingSurface surface, ReSTIRDIReservoir reservoir,
    SamplerState materialSampler, out LightSample light)
{
    light = (LightSample)0;
    if (!IsValidReSTIRDIReservoir(reservoir))
    {
        return false;
    }

    const LightSamplingContext context = MakeDirectLightingSamplingContext(surface.Geometry.WorldPosition);
    if (!ReconstructLightSample(context, MakeReSTIRDIReservoirLocation(reservoir),
            GetLight(GetReSTIRDIReservoirLightSlot(reservoir)), materialSampler, light))
    {
        return false;
    }
    return light.Pdf > 0.0 && any(light.Radiance > 0.0);
}

bool ReconstructDirectLightingSample(DirectLightingSurface surface, ReSTIRDIReservoir reservoir,
    SamplerState materialSampler, out WeightedDirectLightSample selected)
{
    selected = (WeightedDirectLightSample)0;
    LightSample light;
    if (!ReconstructReservoirLight(surface, reservoir, materialSampler, light))
    {
        return false;
    }

    selected.Light = light;
    selected.Brdf = EvaluateRayTracingBRDF(surface.Material, surface.ViewDirection, light.Direction);
    selected.Weight = GetReSTIRDIReservoirSolidAngleWeight(reservoir, light.Pdf);
    selected.Target = GetReSTIRDIReservoirSolidAngleTarget(reservoir);
    selected.FoundByBrdf = IsReSTIRDIReservoirFoundByBrdf(reservoir);
    return true;
}

#endif // SPARK_LIB_DIRECT_LIGHTING_COMMON_HLSLI
