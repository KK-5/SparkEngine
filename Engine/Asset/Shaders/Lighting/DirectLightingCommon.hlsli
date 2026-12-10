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

// The initial RIS result as a reservoir record. M is one: each source's candidate count is
// already folded into the streaming weights.
ReSTIRDIReservoir MakeReservoirFromSelected(WeightedDirectLightSample selected)
{
    return MakeReSTIRDIReservoir(selected.Light.Location, selected.Target, selected.Weight, 1u);
}

#endif // SPARK_LIB_DIRECT_LIGHTING_COMMON_HLSLI
