// Shared analytic-light direction and attenuation, independent of scene bindings.
#ifndef SPARK_LIB_LIGHT_RADIANCE_HLSLI
#define SPARK_LIB_LIGHT_RADIANCE_HLSLI

#include <Shaders/LightData.hlsli>

float3 DirectionToLight(AnalyticLightData light, float3 worldPos)
{
    if (light.type == LIGHT_TYPE_DIRECTIONAL)
    {
        return normalize(-light.direction);
    }
    const float3 toLight = light.position - worldPos;
    return toLight / sqrt(max(dot(toLight, toLight), 1e-8));
}

// The engine's finite-range window. Rect lights use their center distance too;
// their geometric distance falloff is accounted for by the area integral/PDF.
float EvaluateLightRangeWindow(float t)
{
    const float window = saturate(1.0 - t * t * t * t);
    return window * window;
}

float EvaluateLightRangeWindow(AnalyticLightData light, float3 worldPos)
{
    return EvaluateLightRangeWindow(length(light.position - worldPos) * light.invRange);
}

float SpotConeCosineWidth(AnalyticLightData light)
{
    return max(light.cosInner - light.cosOuter, 1e-4);
}

// Directional, point and spot only. Rect lights must integrate/sample their area.
// Returns unoccluded incident radiance; L points from the receiver to the light.
float3 EvaluateLight(AnalyticLightData light, float3 worldPos, out float3 L)
{
    if (light.type == LIGHT_TYPE_DIRECTIONAL)
    {
        L = DirectionToLight(light, worldPos);
        return light.color * light.intensity;
    }

    const float3 toLight = light.position - worldPos;
    const float dist2 = dot(toLight, toLight);
    L = DirectionToLight(light, worldPos);
    float attenuation = EvaluateLightRangeWindow(light, worldPos) / max(dist2, 1e-4);
    if (light.type == LIGHT_TYPE_SPOT)
    {
        const float cosAngle = dot(light.direction, -L);
        const float cone = saturate((cosAngle - light.cosOuter) / SpotConeCosineWidth(light));
        attenuation *= cone * cone;
    }
    return light.color * light.intensity * attenuation;
}

#endif // SPARK_LIB_LIGHT_RADIANCE_HLSLI
