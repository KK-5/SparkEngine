// Surface, ray settings and sample reconstruction shared by the ReSTIR DI passes.
#ifndef SPARK_LIB_DIRECT_LIGHTING_COMMON_HLSLI
#define SPARK_LIB_DIRECT_LIGHTING_COMMON_HLSLI

#include <Shaders/Lib/DeferredShadingCommon.hlsli>
#include <Shaders/Lib/RayTracing/RayTracingDirectLighting.hlsli>
#include <Shaders/Lib/Sample/ReSTIRDIReservoir.hlsli>

// Final shading only needs the receiver position, material and view direction.
DirectLightingSurface MakeDirectLightingSurface(GBufferData gbuffer, float3 worldPosition, float3 eye)
{
    DirectLightingSurface surface = (DirectLightingSurface)0;
    surface.Geometry.WorldPosition = worldPosition;
    surface.Material.WorldNormal = normalize(gbuffer.WorldNormal);
    surface.Material.Inputs.Roughness = gbuffer.Roughness;
    surface.Material.DiffuseColor = gbuffer.DiffuseColor;
    surface.Material.SpecularColor = gbuffer.SpecularColor;
    surface.ViewDirection = normalize(eye - worldPosition);
    return surface;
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
    const float target = EvaluateDirectLightTarget(surface, light, brdf);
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
