#ifndef SPARK_LIB_REGIR_ONION_HLSLI
#define SPARK_LIB_REGIR_ONION_HLSLI

#include <Shaders/SceneBindings.hlsli>
#include <Shaders/Lib/BRDF/Constants.hlsli>

static const float kReGIRSamplingJitter = 1.0;

float ReGIRGetJitterScale(float3 worldPosition)
{
    const float baseRadius = g_ReGIRParams[0].baseRadius;
    const float distanceToCenter = length(worldPosition - g_ReGIRParams[0].center) / baseRadius;
    const float cubicRootScale = pow(distanceToCenter, 1.0 / 3.0) * g_ReGIRParams[0].jitterCubicRootFactor;
    const float linearScale = distanceToCenter * g_ReGIRParams[0].jitterLinearFactor;
    return max(1.0, max(cubicRootScale, linearScale)) * baseRadius * kReGIRSamplingJitter;
}

// Uses the same radial layers and alternating azimuth offsets as RTXDI Onion.
// https://github.com/NVIDIA-RTX/RTXDI-Library/blob/main/Include/Rtxdi/ReGIR/ReGIRSampling.hlsli#L68-L193
int ReGIRWorldToCell(float3 worldPosition)
{
    const float3 relative = worldPosition - g_ReGIRParams[0].center;
    const float radius = length(relative);
    if (radius <= g_ReGIRParams[0].baseRadius)
    {
        return 0;
    }

    const uint groupCount = g_ReGIRParams[0].layerGroupCount;
    for (uint groupIndex = 0; groupIndex < groupCount; ++groupIndex)
    {
        const ReGIROnionLayerGroup group = g_ReGIRParams[0].layerGroups[groupIndex];
        if (radius > group.outerRadius)
        {
            continue;
        }

        const uint shell = min(uint(max(0.0, log(radius / group.innerRadius)
            * group.invLogRadiusScale)), group.shellCount - 1);
        const float elevation = asin(clamp(relative.y / radius, -1.0, 1.0));
        const uint latitude = min(uint(abs(elevation) * group.invElevationStep + 0.5),
            group.ringCount - 1);
        const ReGIROnionRing ring = g_ReGIRParams[0].rings[group.firstRing + latitude];
        const uint hemisphereOffset = (latitude != 0 && elevation < 0.0) ? ring.cellCount : 0;

        const float stagger = (shell & 1u) != 0 ? 0.5 * ring.azimuthStep : 0.0;
        // Longitude is arbitrary at the poles. Wrap the seam into the same interval.
        const float longitude = (any(relative.xz != 0.0) ? atan2(relative.z, relative.x) : 0.0) + PI;
        const float angle = longitude - stagger;
        const float wrappedAngle = angle - floor(angle / (2.0 * PI)) * (2.0 * PI);
        const uint segment = min(uint(wrappedAngle * ring.invAzimuthStep), ring.cellCount - 1);
        return int(group.firstCell + shell * group.cellsPerShell + ring.cellOffset
            + hemisphereOffset + segment);
    }
    return -1;
}

float3 ReGIRSphericalPosition(float radius, float azimuth, float elevation)
{
    const float horizontal = radius * cos(elevation);
    return float3(horizontal * cos(azimuth), radius * sin(elevation), horizontal * sin(azimuth));
}

bool ReGIRGetCellVolume(int cellIndex, out float3 center, out float radius)
{
    center = g_ReGIRParams[0].center;
    radius = 0.0;
    if (cellIndex < 0 || uint(cellIndex) >= g_ReGIRParams[0].cellCount)
    {
        return false;
    }
    if (cellIndex == 0)
    {
        radius = g_ReGIRParams[0].baseRadius;
        return true;
    }

    const uint index = uint(cellIndex);
    const uint groupCount = g_ReGIRParams[0].layerGroupCount;
    uint groupIndex = groupCount - 1;
    while (groupIndex > 0 && index < g_ReGIRParams[0].layerGroups[groupIndex].firstCell)
    {
        --groupIndex;
    }

    const ReGIROnionLayerGroup group = g_ReGIRParams[0].layerGroups[groupIndex];
    const uint groupCell = index - group.firstCell;
    const uint shell = groupCell / group.cellsPerShell;
    const uint shellCell = groupCell % group.cellsPerShell;
    uint latitude = group.ringCount - 1;
    while (latitude > 0 && shellCell < g_ReGIRParams[0].rings[group.firstRing + latitude].cellOffset)
    {
        --latitude;
    }

    const ReGIROnionRing ring = g_ReGIRParams[0].rings[group.firstRing + latitude];
    const uint ringCell = shellCell - ring.cellOffset;
    const float hemisphere = ringCell >= ring.cellCount ? -1.0 : 1.0;
    const float elevation = hemisphere * float(latitude) * group.elevationStep;
    const float stagger = (shell & 1u) != 0 ? 0.5 : 0.0;
    const float azimuth = (float(ringCell % ring.cellCount) + 0.5 + stagger) * ring.azimuthStep - PI;
    const float inner = group.innerRadius * pow(group.radiusScale, float(shell));
    const float outer = inner * group.radiusScale;
    const float3 localCenter = ReGIRSphericalPosition(0.5 * (inner + outer), azimuth, elevation);
    const float cornerElevation = latitude == 0
        ? 0.5 * group.elevationStep : elevation - hemisphere * 0.5 * group.elevationStep;
    const float3 corner = ReGIRSphericalPosition(outer, azimuth + 0.5 * ring.azimuthStep, cornerElevation);
    radius = length(corner - localCenter);
    center += localCenter;
    return true;
}

#endif // SPARK_LIB_REGIR_ONION_HLSLI
