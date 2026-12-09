#ifndef SPARK_LIB_REGIR_PARAMETERS_HLSLI
#define SPARK_LIB_REGIR_PARAMETERS_HLSLI

// Matches Render/ReGIR/ReGIRParameters.h.
struct ReGIROnionLayerGroup
{
    float innerRadius;
    float outerRadius;
    float invLogRadiusScale;
    uint  shellCount;

    float invElevationStep;
    uint  cellsPerShell;
    uint  firstRing;
    uint  ringCount;

    float elevationStep;
    float radiusScale;
    uint  firstCell;
    uint  padding;
};

struct ReGIROnionRing
{
    float azimuthStep;
    float invAzimuthStep;
    uint  cellOffset;
    uint  cellCount;
};

struct ReGIRParameters
{
    float3 center;
    float  baseRadius;

    uint  layerGroupCount;
    uint  cellCount;
    float jitterCubicRootFactor;
    float jitterLinearFactor;

    ReGIROnionLayerGroup layerGroups[8];
    ReGIROnionRing rings[52];
};

struct ReGIRLightSlot
{
    uint lightSlotId;
    uint primitiveIndex; // Emissive meshes only.
    float weight;
};

#endif // SPARK_LIB_REGIR_PARAMETERS_HLSLI
