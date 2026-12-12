// Surface and settings construction shared by the ReSTIR DI initial sampling pass and the
// shading pass, so the two cannot drift apart on material fields or on the ray bias.
#ifndef SPARK_LIB_DIRECT_LIGHTING_COMMON_HLSLI
#define SPARK_LIB_DIRECT_LIGHTING_COMMON_HLSLI

#include <Shaders/Lib/DeferredShadingCommon.hlsli>
#include <Shaders/Lib/RayTracing/RayTracingDirectLighting.hlsli>
#include <Shaders/Lib/Sample/ReSTIRDIReservoir.hlsli>

// The surface both passes shade with. `worldGeometricNormal` need not be normalized.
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

// The sampling result as a reservoir record. M is one: each source's candidate count is
// already folded into the streaming weights. Visibility and the hit distance are left for the
// shading pass to fill in.
ReSTIRDIReservoir MakeReservoirFromSelected(WeightedDirectLightSample selected)
{
    const float sourcePdf = selected.Light.Pdf;
    if (sourcePdf > 0.0 && isfinite(sourcePdf))
    {
        const float targetPdf = selected.Target / sourcePdf;
        const float weight = selected.Weight * sourcePdf;
        if (targetPdf > 0.0 && isfinite(targetPdf) && weight > 0.0 && isfinite(weight))
        {
            return MakeReSTIRDIReservoir(selected.Light.Location, targetPdf, weight, sourcePdf,
                selected.FoundByBrdf, 1u);
        }
    }

    // Keep the original representation if the conversion cannot be stored in FP32.
    return MakeReSTIRDIReservoir(selected.Light.Location, selected.Target, selected.Weight, 0.0,
        selected.FoundByBrdf, 1u);
}

// The sample a reservoir record names, reconstructed for the current surface. False for an
// empty record, or one whose light no longer exists here. The record carries whether the BRDF
// proposal found the sample, so a light-proposal mesh sample still takes its admissibility
// test in ShadeDirectLightSample while a BRDF-found one needs no ray at all.
bool ReconstructDirectLightingSample(DirectLightingSurface surface, ReSTIRDIReservoir reservoir,
    SamplerState materialSampler, out WeightedDirectLightSample selected)
{
    selected = (WeightedDirectLightSample)0;
    if (!IsValidReSTIRDIReservoir(reservoir))
    {
        return false;
    }

    const LightSamplingContext context = MakeDirectLightingSamplingContext(surface.Geometry.WorldPosition);
    LightSample light;
    if (!ReconstructLightSample(context, MakeReSTIRDIReservoirLocation(reservoir),
            GetLight(GetReSTIRDIReservoirLightSlot(reservoir)), materialSampler, light)
        || !(light.Pdf > 0.0) || !any(light.Radiance > 0.0))
    {
        return false;
    }

    selected.Light = light;
    selected.Brdf = EvaluateRayTracingBRDF(surface.Material, surface.ViewDirection, light.Direction);
    selected.Weight = GetReSTIRDIReservoirSolidAngleWeight(reservoir);
    selected.Target = GetReSTIRDIReservoirSolidAngleTarget(reservoir);
    selected.FoundByBrdf = IsReSTIRDIReservoirFoundByBrdf(reservoir);
    return true;
}

#endif // SPARK_LIB_DIRECT_LIGHTING_COMMON_HLSLI
