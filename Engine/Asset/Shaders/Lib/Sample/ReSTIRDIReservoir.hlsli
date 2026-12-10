// The per-pixel ReSTIR DI reservoir record and the two image planes that store it.
// Section 3.2 of Document/ReSTIR_DI_RIS.md owns the design; this file owns the bit
// layout, so the initial sampling pass and every consumer pack and unpack identically.
//
// Plane A, R32G32B32A32_UINT: lightData, primitiveIndex, uvData, M
// Plane B, R32G32_UINT:       targetPdf, weight
//
// An empty reservoir has every word zero, so lightData != 0 is the only validity test.
#ifndef SPARK_LIB_RESTIRDI_RESERVOIR_HLSLI
#define SPARK_LIB_RESTIRDI_RESERVOIR_HLSLI

#include <Shaders/Lib/Sample/LightSampling.hlsli>

static const uint kReSTIRDIReservoirLightValidBit = 0x80000000u;
static const uint kReSTIRDIReservoirLightSlotMask = 0x7fffffffu;
static const uint kReSTIRDIReservoirMaxCoordinate = 0xffffu;

struct ReSTIRDIReservoir
{
    // Scene light slot with kReSTIRDIReservoirLightValidBit in bit 31; zero means empty.
    uint lightData;
    // Emissive mesh triangle. Analytic lights store zero.
    uint primitiveIndex;
    // Two 16-bit UNORM coordinates: mesh barycentric weights 1 and 2, or rect and
    // directional cone coordinates in [0, 1). Delta lights store zero.
    uint uvData;
    // Candidates this reservoir averages over. The initial RIS writes 1.
    uint M;
    // Unoccluded target score of the selected sample at the pixel that generated it.
    // Not a reuse weight: temporal and spatial merging re-evaluate the target at the
    // destination pixel instead of using this stored value.
    float targetPdf;
    // Final contribution multiplier: weightSum / (M * targetPdf).
    float weight;
};

ReSTIRDIReservoir EmptyReSTIRDIReservoir()
{
    return (ReSTIRDIReservoir)0;
}

bool IsValidReSTIRDIReservoir(ReSTIRDIReservoir reservoir)
{
    return reservoir.lightData != 0u;
}

uint GetReSTIRDIReservoirLightSlot(ReSTIRDIReservoir reservoir)
{
    return reservoir.lightData & kReSTIRDIReservoirLightSlotMask;
}

// The unoccluded luminance estimate of the selected sample: the score reuse stages use
// to pick which candidates are worth merging.
float GetReSTIRDIReservoirScore(ReSTIRDIReservoir reservoir)
{
    return reservoir.weight * reservoir.targetPdf;
}

// Sixteen bits per coordinate. Every supported light shape samples coordinates in [0, 1),
// so a 16-bit UNORM loses at most 1/131070 of a coordinate through rounding.
uint PackLightSampleCoordinates(float2 coordinates)
{
    const uint2 quantized = uint2(round(saturate(coordinates) * float(kReSTIRDIReservoirMaxCoordinate)));
    return quantized.x | (quantized.y << 16u);
}

float2 UnpackLightSampleCoordinates(uint uvData)
{
    return float2(uvData & kReSTIRDIReservoirMaxCoordinate, uvData >> 16u)
        * (1.0 / float(kReSTIRDIReservoirMaxCoordinate));
}

LightSampleLocation MakeReSTIRDIReservoirLocation(ReSTIRDIReservoir reservoir)
{
    LightSampleLocation location = (LightSampleLocation)0;
    location.LightSlotId = GetReSTIRDIReservoirLightSlot(reservoir);
    location.PrimitiveIndex = reservoir.primitiveIndex;
    location.Coordinates = UnpackLightSampleCoordinates(reservoir.uvData);
    return location;
}

// The initial RIS result as a record. `targetPdf` is the unoccluded target of the
// selected sample and `weight` is the final multiplier SampleReSTIRDI returns. A sample
// that cannot be stored (no light slot, or a zero target or weight) yields an empty
// reservoir, which shades as nothing.
ReSTIRDIReservoir MakeReSTIRDIReservoir(LightSampleLocation location, float targetPdf,
    float weight, uint M = 1u)
{
    ReSTIRDIReservoir reservoir = EmptyReSTIRDIReservoir();
    if (location.LightSlotId == INVALID_LIGHT_SLOT || !(targetPdf > 0.0) || !(weight > 0.0))
    {
        return reservoir;
    }
    reservoir.lightData = location.LightSlotId | kReSTIRDIReservoirLightValidBit;
    reservoir.primitiveIndex = location.PrimitiveIndex;
    reservoir.uvData = PackLightSampleCoordinates(location.Coordinates);
    reservoir.M = M;
    reservoir.targetPdf = targetPdf;
    reservoir.weight = weight;
    return reservoir;
}

void StoreReSTIRDIReservoir(RWTexture2D<uint4> planeA, RWTexture2D<uint2> planeB,
    int2 pixel, ReSTIRDIReservoir reservoir)
{
    planeA[pixel] = uint4(reservoir.lightData, reservoir.primitiveIndex,
        reservoir.uvData, reservoir.M);
    planeB[pixel] = uint2(asuint(reservoir.targetPdf), asuint(reservoir.weight));
}

ReSTIRDIReservoir LoadReSTIRDIReservoir(Texture2D<uint4> planeA, Texture2D<uint2> planeB,
    int2 pixel)
{
    const uint4 a = planeA.Load(int3(pixel, 0));
    const uint2 b = planeB.Load(int3(pixel, 0));
    ReSTIRDIReservoir reservoir;
    reservoir.lightData = a.x;
    reservoir.primitiveIndex = a.y;
    reservoir.uvData = a.z;
    reservoir.M = a.w;
    reservoir.targetPdf = asfloat(b.x);
    reservoir.weight = asfloat(b.y);
    return reservoir;
}

#endif // SPARK_LIB_RESTIRDI_RESERVOIR_HLSLI
