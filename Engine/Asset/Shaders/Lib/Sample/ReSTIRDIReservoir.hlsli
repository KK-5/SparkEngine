// The per-pixel ReSTIR DI reservoir record and the two image planes that store it.
// Section 3.2 of Document/ReSTIR_DI_RIS.md owns the design; this file owns the bit layout,
// so the initial sampling pass and every consumer pack and unpack identically.
//
// Sample plane,  R32G32B32A32_UINT: lightData, primitiveIndex, uvData, M
// Weights plane, R32G32B32A32_UINT: targetPdf, weight, packedVisibility, hitT
//
// An empty reservoir has every word zero, so lightData != 0 is the only validity test.
#ifndef SPARK_LIB_RESTIRDI_RESERVOIR_HLSLI
#define SPARK_LIB_RESTIRDI_RESERVOIR_HLSLI

#include <Shaders/Lib/Sample/LightSampling.hlsli>

static const uint kReSTIRDIReservoirLightValidBit = 0x80000000u;
//! Bit 30: the BRDF proposal generated this sample rather than a light proposal.
static const uint kReSTIRDIReservoirFoundByBrdfBit = 0x40000000u;
static const uint kReSTIRDIReservoirLightSlotMask = 0x3fffffffu;
static const uint kReSTIRDIReservoirMaxCoordinate = 0xffffu;
//! Bit 0 of packedVisibility: the sample was visible from the pixel that shaded it. The other
//! bits are reserved for per-channel transmittance and for the reuse age and screen offset.
static const uint kReSTIRDIReservoirVisibleBit = 0x1u;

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
    // Visibility of the sample from the pixel that shaded it, bit 0. Zero until shading runs.
    uint packedVisibility;
    // World-space distance to the selected light when visible, to the nearest occluder when
    // not: the distance guide RELAX consumes. Reused together with the visibility.
    float hitT;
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

bool IsReSTIRDIReservoirFoundByBrdf(ReSTIRDIReservoir reservoir)
{
    return (reservoir.lightData & kReSTIRDIReservoirFoundByBrdfBit) != 0u;
}

bool IsReSTIRDIReservoirVisible(ReSTIRDIReservoir reservoir)
{
    return (reservoir.packedVisibility & kReSTIRDIReservoirVisibleBit) != 0u;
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

// The sampling result as a record. `targetPdf` is the unoccluded target of the selected
// sample and `weight` is the final multiplier SampleReSTIRDI returns. A sample that cannot be
// stored (no light slot, or a zero target or weight) yields an empty reservoir, which shades
// as nothing. Visibility and the hit distance are left for the shading pass to fill in.
ReSTIRDIReservoir MakeReSTIRDIReservoir(LightSampleLocation location, float targetPdf,
    float weight, bool foundByBrdf, uint M = 1u)
{
    ReSTIRDIReservoir reservoir = EmptyReSTIRDIReservoir();
    if (location.LightSlotId == INVALID_LIGHT_SLOT || !(targetPdf > 0.0) || !(weight > 0.0))
    {
        return reservoir;
    }
    reservoir.lightData = location.LightSlotId | kReSTIRDIReservoirLightValidBit
        | (foundByBrdf ? kReSTIRDIReservoirFoundByBrdfBit : 0u);
    reservoir.primitiveIndex = location.PrimitiveIndex;
    reservoir.uvData = PackLightSampleCoordinates(location.Coordinates);
    reservoir.M = M;
    reservoir.targetPdf = targetPdf;
    reservoir.weight = weight;
    return reservoir;
}

ReSTIRDIReservoir UnpackReSTIRDIReservoir(uint4 sampleWords, uint4 weightsWords)
{
    ReSTIRDIReservoir reservoir;
    reservoir.lightData = sampleWords.x;
    reservoir.primitiveIndex = sampleWords.y;
    reservoir.uvData = sampleWords.z;
    reservoir.M = sampleWords.w;
    reservoir.targetPdf = asfloat(weightsWords.x);
    reservoir.weight = asfloat(weightsWords.y);
    reservoir.packedVisibility = weightsWords.z;
    reservoir.hitT = asfloat(weightsWords.w);
    return reservoir;
}

uint4 PackReSTIRDIReservoirSample(ReSTIRDIReservoir reservoir)
{
    return uint4(reservoir.lightData, reservoir.primitiveIndex, reservoir.uvData, reservoir.M);
}

uint4 PackReSTIRDIReservoirWeights(ReSTIRDIReservoir reservoir)
{
    return uint4(asuint(reservoir.targetPdf), asuint(reservoir.weight),
        reservoir.packedVisibility, asuint(reservoir.hitT));
}

void StoreReSTIRDIReservoir(RWTexture2D<uint4> samplePlane, RWTexture2D<uint4> weightsPlane,
    int2 pixel, ReSTIRDIReservoir reservoir)
{
    samplePlane[pixel] = PackReSTIRDIReservoirSample(reservoir);
    weightsPlane[pixel] = PackReSTIRDIReservoirWeights(reservoir);
}

// The visibility the shading pass measured, with the sample and the weights untouched: the
// shading pass only owns these two fields of the record.
void StoreReSTIRDIReservoirVisibility(RWTexture2D<uint4> weightsPlane, int2 pixel,
    ReSTIRDIReservoir reservoir)
{
    weightsPlane[pixel] = PackReSTIRDIReservoirWeights(reservoir);
}

// The weights half of a record, for a consumer that needs only the score and the visibility.
// The sample words stay empty, so IsValidReSTIRDIReservoir is false on the result: a consumer
// that needs the sample reference reads the sample plane too.
ReSTIRDIReservoir LoadReSTIRDIReservoirWeights(Texture2D<uint4> weightsPlane, int2 pixel)
{
    return UnpackReSTIRDIReservoir(uint4(0u, 0u, 0u, 0u), weightsPlane.Load(int3(pixel, 0)));
}

ReSTIRDIReservoir LoadReSTIRDIReservoir(Texture2D<uint4> samplePlane, Texture2D<uint4> weightsPlane,
    int2 pixel)
{
    return UnpackReSTIRDIReservoir(samplePlane.Load(int3(pixel, 0)), weightsPlane.Load(int3(pixel, 0)));
}

// The shading pass reads the weights through the UAV it writes them back through.
ReSTIRDIReservoir LoadReSTIRDIReservoir(Texture2D<uint4> samplePlane, RWTexture2D<uint4> weightsPlane,
    int2 pixel)
{
    return UnpackReSTIRDIReservoir(samplePlane.Load(int3(pixel, 0)), weightsPlane[pixel]);
}

#endif // SPARK_LIB_RESTIRDI_RESERVOIR_HLSLI
