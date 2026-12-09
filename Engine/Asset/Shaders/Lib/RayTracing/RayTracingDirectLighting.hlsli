// Shade the selected ReSTIR DI sample and produce the raw denoiser guides.
#ifndef SPARK_LIB_RAY_TRACING_DIRECT_LIGHTING_HLSLI
#define SPARK_LIB_RAY_TRACING_DIRECT_LIGHTING_HLSLI

#include <Shaders/Lib/Sample/ReSTIRDISampling.hlsli>

struct DirectLightingSampleHistory
{
    LightSampleLocation Location;
    float2 Luminance; // diffuse, specular
};

DirectLightingSample ShadeDirectLightSample(DirectLightingSurface surface, WeightedDirectLightSample selected,
    RayTracingLightingSettings settings, out DirectLightingSampleHistory history)
{
    DirectLightingSample result = (DirectLightingSample)0;
    history = (DirectLightingSampleHistory)0;
    history.Location.LightSlotId = INVALID_LIGHT_SLOT;
    if (!(selected.Weight > 0.0))
    {
        return result;
    }
    const LightSample light = selected.Light;
    history.Location = light.Location;
    RayTracingHit occluder;
    RayDesc shadowRay;
    if (MakeSampledLightShadowRay(surface.Geometry, light, settings, surface.ShadowOriginOffset, shadowRay))
    {
        if (TraceClosestOpaqueTriangle(shadowRay, settings.InstanceMask, occluder))
        {
            // Measure from the original receiver, before the shadow ray origin offsets.
            const float3 toOccluder = (shadowRay.Origin - surface.Geometry.WorldPosition)
                + shadowRay.Direction * occluder.T;
            result.HitDistance = length(toOccluder);
            return result;
        }
    }
    // The BRDF proposal discovers the closest triangle on the original ray.
    // Check that same visibility for a mesh point selected by the light proposal.
    if (!selected.FoundByBrdf && SupportSampleDirectLightWithBrdf(light, settings))
    {
        RayDesc ray = MakeDirectLightingReceiverRay(surface.Geometry, light.Direction, settings);
        ray.TMax = light.Distance - settings.RayBias;
        if (ray.TMax > ray.TMin)
        {
            if (TraceClosestOpaqueTriangle(ray, settings.InstanceMask, occluder))
            {
                result.HitDistance = occluder.T;
                return result;
            }
        }
    }

    result.HitDistance = light.IsInfinite ? settings.MaxDistance : light.Distance;
    const float3 diffuse = selected.Brdf.Diffuse * light.Radiance;
    const float3 specular = selected.Brdf.Specular * light.Radiance;
    result.Diffuse = diffuse * selected.Weight;
    result.Specular = specular * selected.Weight;
    // Keep the cached luminance in the measure used by the history reprobe.
    history.Luminance = float2(LuminanceRec709(diffuse), LuminanceRec709(specular)) / light.Pdf;
    return result;
}

#endif // SPARK_LIB_RAY_TRACING_DIRECT_LIGHTING_HLSLI
