// The per-pixel ReSTIR DI reservoir record and the two image planes that store it.
// Section 3.2 of Document/ReSTIR_DI_RIS.md owns the design; this file owns the bit layout,
// so the initial sampling pass and every consumer pack and unpack identically.
//
// Sample plane,  R32G32B32A32_UINT: lightData, primitiveIndex, uvData, M
// Weights plane, R32G32B32A32_UINT: targetPdf, weight, packedSourcePdfAndVisibility, hitT
//
// lightData != 0 means a sample reference is present. A zero-contribution estimate can carry M.
#ifndef SPARK_LIB_RESTIRDI_RESERVOIR_HLSLI
#define SPARK_LIB_RESTIRDI_RESERVOIR_HLSLI

#include <Shaders/Lib/Sample/LightSampling.hlsli>

static const uint kReSTIRDIReservoirLightValidBit = 0x80000000u;
//! Bit 30: the BRDF proposal generated this sample rather than a light proposal.
static const uint kReSTIRDIReservoirFoundByBrdfBit = 0x40000000u;
static const uint kReSTIRDIReservoirLightSlotMask = 0x3fffffffu;
static const uint kReSTIRDIReservoirMaxCoordinate = 0xffffu;
//! Visibility is bit 0. Bits 31:1 carry the source PDF without its sign bit.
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
    // Number of initial RIS estimates represented, including zero-contribution estimates.
    uint M;
    // Target score in light sample coordinates: unoccluded contribution luminance / sourcePdf.
    float targetPdf;
    // Normalized weight in the same measure as targetPdf.
    float weight;
    // The initial sample's PDF before its coordinates were quantized. A zero PDF denotes a
    // record that already stores solid-angle values, including records from before conversion.
    float sourcePdf;
    // Visibility from the pixel that shaded the sample. Zero until shading runs.
    uint visibility;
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

// SceneLights keeps the two sides of a persistent slot together. A mesh sample also
// needs the same triangle indexing, and a directional cone must stay in the same measure.
bool IsReSTIRDILightMappingValid(LightData source, LightData destination, uint primitiveIndex)
{
    if (source.type == LIGHT_TYPE_INVALID || source.type != destination.type)
    {
        return false;
    }
    if (source.type == LIGHT_TYPE_EMISSIVE_MESH)
    {
        return all(source.typeData[3] == destination.typeData[3])
            && primitiveIndex < DecodeEmissiveLight(source).geometry.TriangleCount;
    }
    if (source.type == LIGHT_TYPE_DIRECTIONAL)
    {
        return (DecodeAnalyticLight(source).directionalConeHeight <= 1e-12)
            == (DecodeAnalyticLight(destination).directionalConeHeight <= 1e-12);
    }
    return IsAnalyticLight(source.type);
}

bool IsReSTIRDIReservoirVisible(ReSTIRDIReservoir reservoir)
{
    return reservoir.visibility != 0u;
}

float GetReSTIRDIReservoirSolidAngleTarget(ReSTIRDIReservoir reservoir)
{
    return reservoir.sourcePdf > 0.0 ? reservoir.targetPdf * reservoir.sourcePdf : reservoir.targetPdf;
}

float GetReSTIRDIReservoirSolidAngleWeight(ReSTIRDIReservoir reservoir)
{
    return reservoir.sourcePdf > 0.0 ? reservoir.weight / reservoir.sourcePdf : reservoir.weight;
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

// A source can contribute to M even when it has no selected sample. The shading pass fills in
// visibility and hit distance for records with a selected sample.
ReSTIRDIReservoir MakeReSTIRDIReservoir(LightSampleLocation location, float targetPdf,
    float weight, float sourcePdf, bool foundByBrdf, uint M)
{
    ReSTIRDIReservoir reservoir = EmptyReSTIRDIReservoir();
    reservoir.M = M;
    if (location.LightSlotId == INVALID_LIGHT_SLOT || !(targetPdf > 0.0) || !(weight > 0.0))
    {
        return reservoir;
    }
    reservoir.lightData = location.LightSlotId | kReSTIRDIReservoirLightValidBit
        | (foundByBrdf ? kReSTIRDIReservoirFoundByBrdfBit : 0u);
    reservoir.primitiveIndex = location.PrimitiveIndex;
    reservoir.uvData = PackLightSampleCoordinates(location.Coordinates);
    reservoir.targetPdf = targetPdf;
    reservoir.weight = weight;
    reservoir.sourcePdf = sourcePdf;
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
    reservoir.sourcePdf = asfloat(weightsWords.z >> 1u);
    reservoir.visibility = weightsWords.z & kReSTIRDIReservoirVisibleBit;
    reservoir.hitT = asfloat(weightsWords.w);
    return reservoir;
}

uint4 PackReSTIRDIReservoirSample(ReSTIRDIReservoir reservoir)
{
    return uint4(reservoir.lightData, reservoir.primitiveIndex, reservoir.uvData, reservoir.M);
}

uint4 PackReSTIRDIReservoirWeights(ReSTIRDIReservoir reservoir)
{
    const uint packedSourcePdfAndVisibility = (asuint(reservoir.sourcePdf) << 1u)
        | (reservoir.visibility & kReSTIRDIReservoirVisibleBit);
    return uint4(asuint(reservoir.targetPdf), asuint(reservoir.weight),
        packedSourcePdfAndVisibility, asuint(reservoir.hitT));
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
