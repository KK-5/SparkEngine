// Initial ReSTIR DI sampling and shading of one selected light per G-buffer pixel.
// No primary ray, indirect lighting, pre-exposure or temporal accumulation.
#include <Shaders/ViewBindings.hlsli>
#include <Shaders/Lib/DeferredShadingCommon.hlsli>
#include <Shaders/Lib/Velocity.hlsli>
#include <Shaders/Lib/RayTracing/RayTracingDirectLighting.hlsli>
#include <Shaders/Lib/Sample/ReSTIRDIReservoir.hlsli>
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
    float4 Specular        : SV_Target1; // demodulated scene-linear RGB, light-sample distance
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

    DirectLightingSurface surface = (DirectLightingSurface)0;
    surface.Geometry.WorldPosition = worldPosition;
    surface.Geometry.WorldGeometricNormal = normalize(DecodeNormal(g_GBufferGeometricNormal.Load(int3(pixel, 0)).xyz));
    surface.Material.WorldNormal = N;
    surface.Material.Inputs.Roughness = gbuffer.Roughness;
    surface.Material.DiffuseColor = gbuffer.DiffuseColor;
    surface.Material.SpecularColor = gbuffer.SpecularColor;
    const float3 eye = mul(view.invView, float4(0.0, 0.0, 0.0, 1.0)).xyz;
    surface.ViewDirection = normalize(eye - worldPosition);
    surface.ShadowOriginOffset = g_GBufferShadowOriginOffset.Load(int3(pixel, 0)).xyz;

    RayTracingLightingSettings settings;
    settings.RayBias = max(1e-4, max(abs(worldPosition.x), max(abs(worldPosition.y), abs(worldPosition.z))) * 2e-6);
    settings.MaxDistance = 1e30;
    settings.InstanceMask = 0xFF;
    const uint2 localPixel = uint2(input.Position.xy - view.viewRectMin.xy);
    SobolSampleSequence sequence;
    sequence.FrameNumber = view.frameNumber;
    sequence.Seed = MakeSobolBurleyPixelSeed(localPixel, g_Scope.viewIndex);

    const WeightedDirectLightSample selected = SampleReSTIRDI(surface, settings,
        g_ReGIRLightSlots, g_Scope.reGIRSlotsPerCell, g_MaterialSampler, sequence);
    DirectLightingSampleHistory sampleHistory;
    const DirectLightingSample lighting = ShadeDirectLightSample(surface, selected, settings, sampleHistory);
    if (sampleHistory.Location.LightSlotId != INVALID_LIGHT_SLOT)
    {
        output.SampleIdentity = uint2(sampleHistory.Location.LightSlotId + 1u, sampleHistory.Location.PrimitiveIndex);
        output.SampleData = float4(sampleHistory.Location.Coordinates, sampleHistory.Luminance);
    }

    float3 diffuseFactor;
    float3 specularFactor;
    DirectLightingMaterialFactors(gbuffer.DiffuseColor, gbuffer.SpecularColor, diffuseFactor, specularFactor);
    // Both RELAX channels use the world-space distance to the occluder or selected light.
    const float hitDistance = min(lighting.HitDistance, 65504.0);
    output.Diffuse = float4(lighting.Diffuse / diffuseFactor, hitDistance);
    output.Specular = float4(lighting.Specular / specularFactor, hitDistance);
    return output;
}
