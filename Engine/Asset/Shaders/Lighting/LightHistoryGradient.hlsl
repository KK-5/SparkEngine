// Re-evaluates one stored light sample per probe block in the other frame's lights and
// compares it with its cached contribution: the direct light's temporal gradient. The pair
// comes from the shared surface validation with radius 0, so both sides describe one surface
// one frame apart. Visibility is still the source frame's, so a moved occluder is not seen yet.
#include <Shaders/ViewBindings.hlsli>
#include <Shaders/Lib/DeferredShadingCommon.hlsli>
#include <Shaders/Lib/RayTracing/RayTracingDirectLighting.hlsli>
#include <Shaders/Lib/Temporal/TemporalHistoryValidation.hlsli>
#include "DirectLightingSignal.hlsli"

struct ScopeParameters
{
    uint  viewIndex;
    uint  probeBlockSize;
    uint  previousSamplesValid;
    uint  previousDepthValid;
    uint  lightingReady;
    float depthRejectionBias;
};
#include <Shaders/ScopeBindings.hlsli>

Texture2D<uint2>  g_SampleIdentity         : register(t0, space2);
Texture2D<float4> g_SampleData             : register(t1, space2);
Texture2D<uint2>  g_PreviousSampleIdentity : register(t2, space2);
Texture2D<float4> g_PreviousSampleData     : register(t3, space2);
Texture2D<float>  g_Depth                  : register(t4, space2);
Texture2D<float4> g_Velocity               : register(t5, space2);
Texture2D<float>  g_PreviousDepth          : register(t6, space2);
Texture2D<float4> g_GBufferNormal          : register(t7, space2);
Texture2D<float4> g_GBufferSurface         : register(t8, space2);
Texture2D<float4> g_GBufferBaseColor       : register(t9, space2);
SamplerState      g_MaterialSampler        : register(s0, space2);

// xy: gradient of the diffuse and specular contribution. zw: the cached luminance it is
// relative to. A zero reference is a block with no observation.
RWTexture2D<float4> g_Gradient : register(u0, space2);

struct StoredLightSample
{
    uint   Slot;
    uint   PrimitiveIndex;
    float2 Coordinates;
    float2 Luminance;
};

// The identity holds the slot plus one, so zero is a pixel that got no light sample.
bool LoadStoredSample(Texture2D<uint2> identity, Texture2D<float4> data, int2 pixel, out StoredLightSample sample)
{
    const uint2 packed = identity.Load(int3(pixel, 0));
    const float4 record = data.Load(int3(pixel, 0));
    sample.Slot = packed.x - 1u;
    sample.PrimitiveIndex = packed.y;
    sample.Coordinates = record.xy;
    sample.Luminance = record.zw;
    return packed.x != 0u;
}

// The cached contribution omits the selection PMF and the MIS weight, so this retest does
// too: the same sample location, the target frame's light data, one receiver. A light that
// frame does not have contributes nothing, which is the change being measured.
bool EvaluateStoredLuminance(StoredLightSample sample, float3 receiverPosition, RayTracingMaterial material,
    float3 V, bool previousFrame, out float2 luminance)
{
    luminance = 0.0;
    const LightData data = GetLightBySlot(sample.Slot, previousFrame);
    if (data.type == LIGHT_TYPE_INVALID)
    {
        return true;
    }
    if (data.type == LIGHT_TYPE_EMISSIVE_MESH)
    {
        return false;
    }

    LightSamplingContext context;
    context.WorldPosition = receiverPosition;
    context.MaterialMipLevel = 0.0;
    context.TwoSidedEmission = true;
    LightSampleLocation location = (LightSampleLocation)0;
    location.LightSlotId = sample.Slot;
    location.PrimitiveIndex = sample.PrimitiveIndex;
    location.Coordinates = sample.Coordinates;
    LightSample lightSample;
    if (!ReconstructLightSample(context, location, data, g_MaterialSampler, lightSample)
        || !(lightSample.Pdf > 0.0))
    {
        return false;
    }

    const BRDFResult brdf = EvaluateRayTracingBRDF(material, V, lightSample.Direction);
    const float3 incident = lightSample.Radiance / lightSample.Pdf;
    luminance = float2(LuminanceRec709(brdf.Diffuse * incident), LuminanceRec709(brdf.Specular * incident));
    return true;
}

struct ProbeCandidate
{
    int2              Pixel;
    StoredLightSample Sample;
    bool              FromPrevious;
    float             Brightness;
};

// surfacePixel is this frame's pixel of the pair: the record may be the previous frame's,
// but the surface both sides are shaded from is this frame's.
void ConsiderCandidate(Texture2D<uint2> identity, Texture2D<float4> data, int2 recordPixel,
    int2 surfacePixel, bool fromPrevious, inout ProbeCandidate best)
{
    StoredLightSample sample;
    if (!LoadStoredSample(identity, data, recordPixel, sample))
    {
        return;
    }
    const float brightness = sample.Luminance.x + sample.Luminance.y;
    if (brightness > best.Brightness)
    {
        best.Pixel = surfacePixel;
        best.Sample = sample;
        best.FromPrevious = fromPrevious;
        best.Brightness = brightness;
    }
}

[numthreads(8, 8, 1)]
void CSMain(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    const ViewData view = GetView(g_Scope.viewIndex);
    int2 minPx;
    int2 maxPx;
    TemporalViewPixelBounds(view, minPx, maxPx);

    const int blockSize = int(g_Scope.probeBlockSize);
    const int2 blockOrigin = minPx + int2(dispatchThreadId.xy) * blockSize;
    if (any(blockOrigin > maxPx))
    {
        return;
    }

    ProbeCandidate best = (ProbeCandidate)0;
    best.Pixel = -1;

    TemporalHistoryValidationSettings validation;
    validation.HistoryResourcesValid = true; // the previous side is gated by previousReady
    validation.DepthRejectionBias = g_Scope.depthRejectionBias;
    validation.MotionRejectionPixels = 0.0;
    const bool previousReady = g_Scope.previousSamplesValid != 0 && g_Scope.previousDepthValid != 0;

    [loop]
    for (int y = 0; y < blockSize; ++y)
    {
        [loop]
        for (int x = 0; x < blockSize; ++x)
        {
            const int2 pixel = clamp(blockOrigin + int2(x, y), minPx, maxPx);
            ConsiderCandidate(g_SampleIdentity, g_SampleData, pixel, pixel, false, best);
            if (!previousReady)
            {
                continue;
            }

            const TemporalSurface surface = LoadTemporalSurface(g_Depth, g_Velocity, pixel);
            const TemporalMotionSelection motion = SelectTemporalMotion(
                view, minPx, maxPx, surface, g_Depth, g_Velocity, 0u);
            const TemporalHistoryValidation paired = ValidateTemporalHistory(view, minPx, maxPx,
                surface, motion, g_Depth, g_Velocity, g_PreviousDepth, validation);
            if (!paired.Valid)
            {
                continue;
            }
            const int2 previousPixel = clamp(
                int2(floor(paired.PreviousRasterViewUV * view.viewSizeAndInvSize.xy)) + int2(view.viewRectMin.xy),
                minPx, maxPx);
            ConsiderCandidate(g_PreviousSampleIdentity, g_PreviousSampleData, previousPixel, pixel, true, best);
        }
    }

    g_Gradient[dispatchThreadId.xy] = 0.0;
    if (best.Pixel.x < 0 || g_Scope.lightingReady == 0)
    {
        return;
    }

    const GBufferData gbuffer = DecodeGBufferData(
        g_GBufferNormal, g_GBufferSurface, g_GBufferBaseColor, best.Pixel);
    const float deviceZ = g_Depth.Load(int3(best.Pixel, 0));
    if (deviceZ <= 0.0 || gbuffer.ShadingModelID != SHADINGMODELID_DEFAULT_LIT)
    {
        return;
    }

    const float3 receiverPosition = SvPositionToWorld(view, float4(float2(best.Pixel) + 0.5, deviceZ, 1.0));
    RayTracingMaterial material = (RayTracingMaterial)0;
    material.WorldNormal = normalize(gbuffer.WorldNormal);
    material.Inputs.Roughness = gbuffer.Roughness;
    material.DiffuseColor = gbuffer.DiffuseColor;
    material.SpecularColor = gbuffer.SpecularColor;

    // The retest belongs to the other frame, so it takes that frame's eye. The previous one
    // comes from inverting its rigid view matrix: -t * R.
    const bool targetPrevious = !best.FromPrevious;
    float3 eye;
    if (targetPrevious)
    {
        eye = -mul(view.prevView[3].xyz, (float3x3)view.prevView);
    }
    else
    {
        eye = mul(view.invView, float4(0.0, 0.0, 0.0, 1.0)).xyz;
    }

    float2 retested;
    if (!EvaluateStoredLuminance(best.Sample, receiverPosition, material,
        normalize(eye - receiverPosition), targetPrevious, retested))
    {
        return;
    }
    // The reference is the brighter of the two sides, so a dim retest cannot drag the
    // denominator down and over-report a change in a bright neighbourhood.
    g_Gradient[dispatchThreadId.xy] = float4(abs(retested - best.Sample.Luminance),
        max(best.Sample.Luminance, retested));
}
