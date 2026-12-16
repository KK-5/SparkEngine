// Shared ray construction, visibility, and light reconstruction for ray-traced lighting.
#ifndef SPARK_LIB_RAY_TRACING_LIGHTING_HLSLI
#define SPARK_LIB_RAY_TRACING_LIGHTING_HLSLI

#include <Shaders/Lib/RayTracing/RayTracingSurface.hlsli>
#include <Shaders/Lib/Sample/LightSampling.hlsli>

struct RayTracingLightingSettings
{
    float MaxDistance; // shadow rays to infinite lights
    uint InstanceMask; // must match the scene used by scattering continuations
};

RayTracingLightingSettings MakeDirectLightingSettings()
{
    RayTracingLightingSettings settings;
    settings.MaxDistance = 1e30;
    settings.InstanceMask = 0xFF;
    return settings;
}

bool MakeVisibilityRay(float3 worldPosition, LightSample light, RayTracingLightingSettings settings,
                       out RayDesc ray)
{
    ray = MakeVisibilityRay(worldPosition, light.Direction, light.IsInfinite ? settings.MaxDistance : light.Distance);
    return light.CastShadow && ray.TMax > ray.TMin;
}

bool TraceSampledLightVisibility(RaytracingAccelerationStructure scene, float3 worldPosition,
                                LightSample light, RayTracingLightingSettings settings)
{
    RayDesc ray;
    if (!MakeVisibilityRay(worldPosition, light, settings, ray))
    {
        return true;
    }
    return TraceOpaqueVisibility(scene, ray, settings.InstanceMask);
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
