#include <Shaders/Lib/Color.hlsli>
#include <Shaders/Lib/Geometry/GeometrySurface.hlsli>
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
    uint primitiveIndex; // Emissive meshes only.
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

float ReGIRVolumeInverseDistanceSquared(float distanceToCell, float cellRadius)
{
    // RTXDI's fit for the average distance to a point inside a sphere.
    const float adjustedDistance = distanceToCell + 1.1547 * cellRadius;
    const float averageDistance = distanceToCell
        + cellRadius * cellRadius * cellRadius / (adjustedDistance * adjustedDistance);
    return rcp(max(averageDistance * averageDistance, 1e-4));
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

    const float inverseDistanceSquared = ReGIRVolumeInverseDistanceSquared(distanceToCell, cellRadius);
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

float ReGIREmissiveVolumeWeight(EmissiveLightData light, uint primitiveIndex, float3 cellCenter, float cellRadius)
{
    const uint first = primitiveIndex * 3u;
    const float3 position0 = LoadMeshVertexPosition(LoadMeshVertexIndex(light.geometry, first));
    const float3 position1 = LoadMeshVertexPosition(LoadMeshVertexIndex(light.geometry, first + 1u));
    const float3 position2 = LoadMeshVertexPosition(LoadMeshVertexIndex(light.geometry, first + 2u));
    const WorldTriangle world = TransformMeshTriangle(light.model, position0, position1, position2);
    const float3 triangleCentroid = world.Position0 + (world.Edge1 + world.Edge2) / 3.0;
    const float distanceToCell = length(cellCenter - triangleCentroid);
    const float inverseDistanceSquared = ReGIRVolumeInverseDistanceSquared(distanceToCell, cellRadius);
    const float solidAngle = min(world.Area * inverseDistanceSquared, 2.0 * PI);
    // Match two-sided mesh emission. The material factor estimates the score;
    // the sampled texel is evaluated at the chosen point during shading.
    return solidAngle * max(LuminanceRec709(light.color * light.intensity), 0.0);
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
    slot.primitiveIndex = 0u;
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
    uint randomIndex = 3u * g_Scope.buildSampleCount * slotIndex;
    const float inverseLightSelectionPdf = float(g_ActiveLocalLightCount);
    float weightSum = 0.0;
    float selectedTarget = 0.0;
    for (uint i = 0; i < g_Scope.buildSampleCount; ++i)
    {
        const float lightRandom = SobolBurleyUintToFloatExclusive(SobolBurleyHash(seed ^ randomIndex++));
        const float triangleRandom = SobolBurleyUintToFloatExclusive(SobolBurleyHash(seed ^ randomIndex++));
        const float risRandom = SobolBurleyUintToFloatExclusive(SobolBurleyHash(seed ^ randomIndex++));
        const uint lightSlotId = g_ActiveLocalLightSlots[uint(lightRandom * inverseLightSelectionPdf)];
        const LightData data = GetLight(lightSlotId);
        uint primitiveIndex = 0u;
        float inverseCandidatePdf = inverseLightSelectionPdf;
        float target;
        if (data.type == LIGHT_TYPE_EMISSIVE_MESH)
        {
            const EmissiveLightData light = DecodeEmissiveLight(data);
            const uint triangleCount = light.geometry.TriangleCount;
            primitiveIndex = min(uint(triangleRandom * float(triangleCount)), triangleCount - 1u);
            inverseCandidatePdf *= float(triangleCount);
            target = ReGIREmissiveVolumeWeight(light, primitiveIndex, cellCenter, cellRadius);
        }
        else
        {
            target = ReGIRLightVolumeWeight(DecodeAnalyticLight(data), cellCenter, cellRadius);
        }

        const float weight = target * inverseCandidatePdf;
        weightSum += weight;
        if (risRandom * weightSum < weight)
        {
            slot.lightSlotId = lightSlotId;
            slot.primitiveIndex = primitiveIndex;
            selectedTarget = target;
        }
    }

    if (selectedTarget > 0.0)
    {
        slot.weight = weightSum / (float(g_Scope.buildSampleCount) * selectedTarget);
    }
    g_ReGIRLightSlots[slotIndex] = slot;
}
