#include <Shaders/Lib/Color.hlsli>
#include <Shaders/Lib/LightRadiance.hlsli>
#include <Shaders/Lib/Sample/ReGIROnion.hlsli>
#include <Shaders/Lib/Sample/SobolBurley.hlsli>

struct ScopeParameters
{
    uint slotsPerCell;
    uint buildSampleCount;
};

#include <Shaders/ScopeBindings.hlsli>

struct ReGIRLightSlot
{
    uint lightSlotId;
    float weight;
};

RWStructuredBuffer<ReGIRLightSlot> g_ReGIRLightSlots : register(u0, space2);

// The largest cone cosine attained in the receiving sphere keeps a spot light
// eligible when the cone clips the sphere but misses its center.
float ReGIRSpotVolumeWeight(AnalyticLightData light, float3 toCell, float distanceToCell, float cellRadius)
{
    float maxCosine = 1.0;
    if (distanceToCell > cellRadius)
    {
        const float sinAngularRadius = cellRadius / distanceToCell;
        const float cosAngularRadius = sqrt(saturate(1.0 - sinAngularRadius * sinAngularRadius));
        const float centerCosine = clamp(dot(light.direction, toCell) / distanceToCell, -1.0, 1.0);
        if (centerCosine < cosAngularRadius)
        {
            const float centerSine = sqrt(saturate(1.0 - centerCosine * centerCosine));
            maxCosine = centerCosine * cosAngularRadius + centerSine * sinAngularRadius;
        }
    }
    const float cone = saturate((maxCosine - light.cosOuter) / SpotConeCosineWidth(light));
    return cone * cone;
}

float ReGIRLightVolumeWeight(AnalyticLightData light, float3 cellCenter, float cellRadius)
{
    const float3 toCell = cellCenter - light.position;
    const float distanceToCell = length(toCell);
    // Use the nearest part of the sphere for the range window so a light that
    // reaches only the edge of the cell keeps a positive score.
    const float nearestDistance = max(distanceToCell - cellRadius, 0.0);
    const float rangeWeight = EvaluateLightRangeWindow(nearestDistance * light.invRange);
    if (rangeWeight == 0.0)
    {
        return 0.0;
    }

    // RTXDI's fit for the average distance to a point inside a sphere.
    const float adjustedDistance = distanceToCell + 1.1547 * cellRadius;
    const float averageDistance = distanceToCell
        + cellRadius * cellRadius * cellRadius / (adjustedDistance * adjustedDistance);
    const float inverseDistanceSquared = rcp(max(averageDistance * averageDistance, 1e-4));
    const float luminance = max(LuminanceRec709(light.color * light.intensity), 0.0);

    if (light.type == LIGHT_TYPE_RECT)
    {
        if (dot(light.direction, toCell) < -cellRadius)
        {
            return 0.0;
        }
        const float area = 4.0 * light.halfWidth * light.halfHeight;
        const float solidAngle = min(area * inverseDistanceSquared, 2.0 * PI);
        return luminance * rangeWeight * solidAngle;
    }

    const float coneWeight = light.type == LIGHT_TYPE_SPOT
        ? ReGIRSpotVolumeWeight(light, toCell, distanceToCell, cellRadius) : 1.0;
    return luminance * rangeWeight * coneWeight * inverseDistanceSquared;
}

[numthreads(64, 1, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
    const uint slotIndex = id.x;
    const uint cellIndex = slotIndex / g_Scope.slotsPerCell;
    if (cellIndex >= g_ReGIRParams[0].cellCount)
    {
        return;
    }

    ReGIRLightSlot slot;
    slot.lightSlotId = INVALID_LIGHT_SLOT;
    slot.weight = 0.0;
    if (g_ActiveLocalLightCount == 0)
    {
        g_ReGIRLightSlots[slotIndex] = slot;
        return;
    }

    float3 cellCenter;
    float cellRadius;
    ReGIRGetCellVolume(int(cellIndex), cellCenter, cellRadius);

    const uint seed = SobolBurleyHash(g_SceneFrameNumber);
    uint randomIndex = 2u * g_Scope.buildSampleCount * slotIndex;
    const float inverseSelectionPdf = float(g_ActiveLocalLightCount);
    float weightSum = 0.0;
    float selectedTarget = 0.0;
    for (uint i = 0; i < g_Scope.buildSampleCount; ++i)
    {
        const float lightRandom = SobolBurleyUintToFloatExclusive(SobolBurleyHash(seed ^ randomIndex++));
        const float risRandom = SobolBurleyUintToFloatExclusive(SobolBurleyHash(seed ^ randomIndex++));
        const uint lightSlotId = g_ActiveLocalLightSlots[uint(lightRandom * inverseSelectionPdf)];
        const AnalyticLightData light = DecodeAnalyticLight(GetLight(lightSlotId));
        const float target = ReGIRLightVolumeWeight(light, cellCenter, cellRadius);
        const float weight = target * inverseSelectionPdf;
        weightSum += weight;
        if (risRandom * weightSum < weight)
        {
            slot.lightSlotId = lightSlotId;
            selectedTarget = target;
        }
    }

    if (selectedTarget > 0.0)
    {
        slot.weight = weightSum / (float(g_Scope.buildSampleCount) * selectedTarget);
    }
    g_ReGIRLightSlots[slotIndex] = slot;
}
