// One resampled light and one pure GGX direction per GBuffer pixel; specular uses MIS.
// No primary ray, indirect lighting, pre-exposure or temporal accumulation.
#include <Shaders/ViewBindings.hlsli>
#include <Shaders/Lib/DeferredShadingCommon.hlsli>
#include <Shaders/Lib/Velocity.hlsli>
#include <Shaders/Lib/RayTracing/RayTracingDirectLighting.hlsli>
#include <Shaders/Lib/Sample/ReGIROnion.hlsli>
#include <Shaders/Lib/Sample/SobolBurley.hlsli>
#include "DirectLightingSignal.hlsli"

struct ScopeParameters
{
    uint viewIndex;
    uint lightingReady;
    uint reGIRSlotsPerCell;
};
#include <Shaders/ScopeBindings.hlsli>

Texture2D         g_GBufferNormal             : register(t0, space2);
Texture2D         g_GBufferSurface            : register(t1, space2);
Texture2D         g_GBufferBaseColor          : register(t2, space2);
Texture2D         g_Depth                     : register(t3, space2);
Texture2D<float2> g_Velocity                  : register(t4, space2);
Texture2D         g_GBufferGeometricNormal    : register(t5, space2);
Texture2D<float4> g_GBufferShadowOriginOffset : register(t6, space2);
StructuredBuffer<ReGIRLightSlot> g_ReGIRLightSlots : register(t7, space2);
SamplerState      g_MaterialSampler           : register(s0, space2);

static const uint DirectLightCandidateCount = 4u;

// Returns the contribution multiplier before division by LightSample.Pdf.
float SampleDirectLight(LightSamplingContext context, int cellIndex, float4 randomSample, out LightSample lightSample)
{
    const uint lightCount = g_ActiveLocalLightCount + g_DirectionalLightCount;
    // Keep the same pool probabilities as uniform selection over both lists.
    if (cellIndex >= 0 && randomSample.x * float(lightCount) < float(g_ActiveLocalLightCount))
    {
        const uint slotsPerCell = g_Scope.reGIRSlotsPerCell;
        const uint index = min(uint(randomSample.y * float(slotsPerCell)), slotsPerCell - 1u);
        const ReGIRLightSlot slot = g_ReGIRLightSlots[uint(cellIndex) * slotsPerCell + index];
        lightSample = (LightSample)0;
        if (slot.lightSlotId == INVALID_LIGHT_SLOT)
        {
            return 0.0;
        }

        const float poolWeight = float(lightCount) / float(g_ActiveLocalLightCount);
        const float lightWeight = poolWeight * slot.weight;
        LightSampleLocation location;
        location.LightSlotId = slot.lightSlotId;
        location.PrimitiveIndex = slot.primitiveIndex;
        location.Coordinates = randomSample.zw;
        const LightData data = GetLight(slot.lightSlotId);
        if (data.type == LIGHT_TYPE_EMISSIVE_MESH)
        {
            const EmissiveLightData light = DecodeEmissiveLight(data);
            location.Coordinates = SampleUniformTriangle(randomSample.zw);
            if (!ReconstructEmissiveMeshSample(context, location, light, g_MaterialSampler, lightSample))
            {
                return 0.0;
            }
            // The slot already accounts for the triangle draw. Cancel 1/T in
            // LightSample.Pdf here so history keeps its original PDF convention.
            return lightWeight / float(light.geometry.TriangleCount);
        }
        return ReconstructAnalyticLightSample(context, location, DecodeAnalyticLight(data), lightSample)
            ? lightWeight : 0.0;
    }

    float selectionPmf;
    if (!SampleUniformLight(context, randomSample, g_MaterialSampler, lightSample, selectionPmf))
    {
        return 0.0;
    }
    return rcp(selectionPmf);
}

// Stream the candidates through a single reservoir. Visibility is evaluated after selection.
float ResampleDirectLight(GeometrySurface surface, RayTracingMaterial material, float3 V,
    LightSamplingContext context, uint frameNumber, uint seed, float3 shadowOriginOffset,
    out LightSample selectedLight, out BRDFResult selectedBrdf)
{
    selectedLight = (LightSample)0;
    selectedBrdf = (BRDFResult)0;
    float weightSum = 0.0;
    float selectedTargetOverPdf = 0.0;
    const int cellIndex = g_ActiveLocalLightCount != 0u ? ReGIRWorldToCell(context.WorldPosition) : -1;
    const bool testGeometricNormal = !any(shadowOriginOffset != 0.0);

    [loop]
    for (uint i = 0u; i < DirectLightCandidateCount; ++i)
    {
        const float4 randomSample = SobolBurley4D(frameNumber, i, seed);
        LightSample candidate;
        const float sourceWeight = SampleDirectLight(context, cellIndex, randomSample, candidate);
        if (!(sourceWeight > 0.0 && candidate.Pdf > 0.0) || !any(candidate.Radiance > 0.0)
            || (testGeometricNormal && dot(surface.WorldGeometricNormal, candidate.Direction) <= 0.0))
        {
            continue;
        }

        const BRDFResult brdf = EvaluateRayTracingBRDF(material, V, candidate.Direction);
        const float target = LuminanceRec709((brdf.Diffuse + brdf.Specular) * max(candidate.Radiance, 0.0));
        const float targetOverPdf = target / candidate.Pdf;
        const float weight = sourceWeight * targetOverPdf;
        if (!(weight > 0.0))
        {
            continue;
        }

        weightSum += weight;
        const float reservoirRandom = SobolBurley1D(frameNumber, i, seed);
        if (reservoirRandom * weightSum < weight)
        {
            selectedLight = candidate;
            selectedBrdf = brdf;
            selectedTargetOverPdf = targetOverPdf;
        }
    }

    // Failed draws still count. The shading path divides by the selected light's PDF.
    return selectedTargetOverPdf > 0.0
        ? (weightSum / float(DirectLightCandidateCount)) / selectedTargetOverPdf : 0.0;
}

struct VSOutput
{
    float4 Position : SV_Position;
};

VSOutput VSMain(uint vertexId : SV_VertexID)
{
    const float2 uv = float2((vertexId << 1) & 2, vertexId & 2);
    VSOutput output;
    output.Position = float4(uv * 2.0 - 1.0, 0.0, 1.0);
    return output;
}

struct PSOutput
{
    float4 Diffuse         : SV_Target0; // demodulated scene-linear RGB, light-sample distance
    float4 Specular        : SV_Target1; // demodulated scene-linear RGB, specular hit distance
    float4 NormalRoughness : SV_Target2; // signed world normal, perceptual roughness
    float  ViewZ           : SV_Target3; // positive linear camera depth
    float2 Motion          : SV_Target4; // previous UV - current UV, without jitter
    uint2  SampleIdentity  : SV_Target5; // light slot + 1, primitive index
    float4 SampleData      : SV_Target6; // sample coordinates, diffuse/specular luminance
};

PSOutput PSMain(VSOutput input)
{
    PSOutput output = (PSOutput)0;
    output.NormalRoughness = float4(0.0, 0.0, 1.0, 1.0);
    output.ViewZ = 1e30; // outside the denoising range: sky/background

    const int2 pixel = int2(input.Position.xy);
    const ViewData view = GetView(g_Scope.viewIndex);
    const GBufferData gbuffer = GetGBufferData(
        g_GBufferNormal, g_GBufferSurface, g_GBufferBaseColor, g_Depth, pixel);
    if (gbuffer.Depth <= 0.0 || gbuffer.ShadingModelID != SHADINGMODELID_DEFAULT_LIT)
    {
        return output;
    }

    const float3 worldPosition = SvPositionToWorld(view, float4(input.Position.xy, gbuffer.Depth, 1.0));
    const float3 N = normalize(gbuffer.WorldNormal);
    // Match the roughness actually used by BRDF evaluation and GGX sampling.
    output.NormalRoughness = float4(N, max(saturate(gbuffer.Roughness), BRDF_MIN_PERCEPTUAL_ROUGHNESS));
    output.ViewZ = abs(ConvertFromDeviceZ(view, gbuffer.Depth));
    const float2 velocity = g_Velocity.Load(int3(pixel, 0));
    output.Motion = IsVelocityWritten(velocity) ? -velocity * float2(0.5, -0.5) : kDirectLightingInvalidMotion;
    if (g_Scope.lightingReady == 0u)
    {
        return output;
    }

    GeometrySurface surface = (GeometrySurface)0;
    surface.WorldPosition = worldPosition;
    surface.WorldGeometricNormal = normalize(DecodeNormal(g_GBufferGeometricNormal.Load(int3(pixel, 0)).xyz));
    RayTracingMaterial material = (RayTracingMaterial)0;
    material.WorldNormal = N;
    material.Inputs.Roughness = gbuffer.Roughness;
    material.DiffuseColor = gbuffer.DiffuseColor;
    material.SpecularColor = gbuffer.SpecularColor;
    const float3 eye = mul(view.invView, float4(0.0, 0.0, 0.0, 1.0)).xyz;
    const float3 V = normalize(eye - worldPosition);

    LightSamplingContext context;
    context.WorldPosition = worldPosition;
    context.MaterialMipLevel = 0.0;
    context.TwoSidedEmission = true; // matches the existing ray-hit emission policy
    RayTracingLightingSettings settings;
    settings.RayBias = max(1e-4, max(abs(worldPosition.x), max(abs(worldPosition.y), abs(worldPosition.z))) * 2e-6);
    settings.MaxDistance = 1e30;
    settings.InstanceMask = 0xFF;
    const uint2 localPixel = uint2(input.Position.xy - view.viewRectMin.xy);
    const uint seed = MakeSobolBurleyPixelSeed(localPixel, g_Scope.viewIndex);
    const float2 ggxRandomSample = SobolBurley2D(view.frameNumber, 1u, seed);
    const float3 shadowOriginOffset = g_GBufferShadowOriginOffset.Load(int3(pixel, 0)).xyz;
    LightSample lightSample;
    BRDFResult lightBrdf;
    const float lightSampleWeight = ResampleDirectLight(surface, material, V, context, view.frameNumber, seed,
        shadowOriginOffset, lightSample, lightBrdf);
    DirectLightingSampleHistory sampleHistory;
    const DirectLightingEstimate lighting = EvaluateDirectLightingMIS(surface, material, V, context,
        lightSample, lightBrdf, lightSampleWeight, ggxRandomSample, g_MaterialSampler, settings,
        shadowOriginOffset, sampleHistory);
    if (sampleHistory.Location.LightSlotId != INVALID_LIGHT_SLOT)
    {
        output.SampleIdentity = uint2(sampleHistory.Location.LightSlotId + 1u, sampleHistory.Location.PrimitiveIndex);
        output.SampleData = float4(sampleHistory.Location.Coordinates, sampleHistory.Luminance);
    }

    float3 diffuseFactor;
    float3 specularFactor;
    DirectLightingMaterialFactors(gbuffer.DiffuseColor, gbuffer.SpecularColor, diffuseFactor, specularFactor);
    // Distances are raw world-space guides: no PDF/MIS weighting, averaging or
    // material factor. Preserve zero for absent distances and cap infinity.
    const float diffuseHitDistance = min(lighting.DiffuseHitDistance, 65504.0);
    const float specularHitDistance = min(lighting.SpecularHitDistance, 65504.0);
    output.Diffuse = float4(lighting.Diffuse / diffuseFactor, diffuseHitDistance);
    output.Specular = float4(lighting.Specular / specularFactor, specularHitDistance);
    return output;
}
