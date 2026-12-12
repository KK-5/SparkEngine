// Shade the selected ReSTIR DI sample and produce the raw denoiser guides.
#ifndef SPARK_LIB_RAY_TRACING_DIRECT_LIGHTING_HLSLI
#define SPARK_LIB_RAY_TRACING_DIRECT_LIGHTING_HLSLI

#include <Shaders/Lib/Sample/ReSTIRDISampling.hlsli>

DirectLightingSample ShadeDirectLightSample(DirectLightingSurface surface, WeightedDirectLightSample selected,
    RayTracingLightingSettings settings, bool knownVisible)
{
    DirectLightingSample result = (DirectLightingSample)0;
    if (!(selected.Weight > 0.0))
    {
        return result;
    }
    const LightSample light = selected.Light;
    RayTracingHit occluder;
    RayDesc shadowRay;
    // Temporal replacement invalidates initial visibility. Trace the closest blocker
    // only for an untested winner so RELAX gets the current receiver's hit distance.
    if (!knownVisible)
    {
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
        if (SupportSampleDirectLightWithBrdf(light, settings))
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
    }

    result.HitDistance = light.IsInfinite ? settings.MaxDistance : light.Distance;
    result.Visibility = 1u;
    const float3 diffuse = selected.Brdf.Diffuse * light.Radiance;
    const float3 specular = selected.Brdf.Specular * light.Radiance;
    result.Diffuse = diffuse * selected.Weight;
    result.Specular = specular * selected.Weight;
    return result;
}

#endif // SPARK_LIB_RAY_TRACING_DIRECT_LIGHTING_HLSLI
