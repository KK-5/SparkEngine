// Shared ray construction, visibility, and light reconstruction for ray-traced lighting.
#ifndef SPARK_LIB_RAY_TRACING_LIGHTING_HLSLI
#define SPARK_LIB_RAY_TRACING_LIGHTING_HLSLI

#include <Shaders/Lib/RayTracing/RayTracingSurface.hlsli>
#include <Shaders/Lib/Sample/LightSampling.hlsli>

struct RayTracingLightingSettings
{
    float RayBias; // world-space origin offset and finite shadow endpoint exclusion
    float MaxDistance; // shadow rays to infinite lights
    uint InstanceMask; // must match the scene used by scattering continuations
};

RayDesc MakeDirectLightingReceiverRay(GeometrySurface surface, float3 direction,
                                      RayTracingLightingSettings settings)
{
    RayDesc ray;
    ray.Origin = surface.WorldPosition;
    ray.Direction = direction;
    ray.TMin = settings.RayBias;
    ray.TMax = settings.MaxDistance;
    return ray;
}

bool MakeSampledLightShadowRay(GeometrySurface surface, LightSample lightSample,
                               RayTracingLightingSettings settings, float3 shadowOriginOffset, out RayDesc shadowRay)
{
    shadowRay = (RayDesc)0;
    if (!lightSample.CastShadow)
    {
        return false;
    }

    // Preserve the receiver position used by sampling, PDFs and raw hit distance.
    shadowRay.Origin = surface.WorldPosition + shadowOriginOffset
                    + surface.WorldGeometricNormal * settings.RayBias;
    shadowRay.TMin = 0.0;
    if (lightSample.IsInfinite)
    {
        shadowRay.Direction = lightSample.Direction;
        shadowRay.TMax = settings.MaxDistance;
    }
    else
    {
        // Re-aim after offsetting the origin and exclude the sampled endpoint,
        // so the emitting surface does not count as its own occluder.
        const float3 toLight = lightSample.Position - shadowRay.Origin;
        const float distanceToLight = length(toLight);
        if (distanceToLight <= settings.RayBias)
        {
            return false;
        }
        shadowRay.Direction = toLight / distanceToLight;
        shadowRay.TMax = distanceToLight - settings.RayBias;
    }
    return true;
}

bool TraceSampledLightVisibility(GeometrySurface surface, LightSample lightSample,
                                 RayTracingLightingSettings settings, float3 shadowOriginOffset)
{
    RayDesc shadowRay;
    if (!MakeSampledLightShadowRay(surface, lightSample, settings, shadowOriginOffset, shadowRay))
    {
        return true;
    }
    return TraceOpaqueVisibility(shadowRay, settings.InstanceMask);
}

LightSampleLocation MakeEmissiveLightSampleLocation(RayTracingHit hit, uint lightSlotId)
{
    LightSampleLocation location = (LightSampleLocation)0;
    location.LightSlotId = lightSlotId;
    location.PrimitiveIndex = hit.PrimitiveIndex;
    location.Coordinates = hit.Barycentrics;
    return location;
}

// Precondition: a successful closest scene hit. The caller retains its hit/T
// even if this surface does not emit, so a distance guide needs no extra trace.
// No ordinary-surface reflection is evaluated. Ray traversal and its origin
// policy remain explicit at the caller, separate from light reconstruction.
bool ReconstructEmissiveLightSample(LightSamplingContext context, RayTracingHit hit,
                                    SamplerState materialSampler, out LightSample lightSample)
{
    lightSample = (LightSample)0;
    const InstanceData instance = GetInstanceData(hit.InstanceIndex);
    const LightSampleLocation location = MakeEmissiveLightSampleLocation(hit, instance.LightSlotId);
    LightSample candidate;
    if (location.LightSlotId == INVALID_LIGHT_SLOT)
    {
        // A hit still emits if its instance has no entry in the light sampler.
        const MaterialData material = GetMaterialData(instance.MaterialIndex);
        if (!any(material.Emissive.rgb * material.Emissive.a > 0.0))
        {
            return false;
        }
        EmissiveLightData light;
        light.model = instance.Model;
        light.geometry = g_Geometries[instance.GeometryIndex];
        light.color = material.Emissive.rgb;
        light.intensity = material.Emissive.a;
        light.textureIndex = material.TexIndices[SPARK_TEX_SLOT_EMISSIVE];
        if (!ReconstructEmissiveMeshSample(context, location, light, materialSampler, candidate))
        {
            return false;
        }
    }
    else if (!ReconstructLightSample(context, location, GetLight(location.LightSlotId), materialSampler, candidate))
    {
        return false;
    }
    if (!any(candidate.Radiance > 0.0))
    {
        return false;
    }
    lightSample = candidate;
    return true;
}

struct DirectLightingSample
{
    float3 Diffuse;
    float3 Specular;
    // World-space guide distance. Zero means no distance was recorded.
    float HitDistance;
    // 1 when the sample was visible from the receiver, 0 when an occluder or a failed
    // admissibility test rejected it. The reservoir stores it for reuse.
    uint Visibility;
};

#endif // SPARK_LIB_RAY_TRACING_LIGHTING_HLSLI
