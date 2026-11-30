// Retests current-frame light samples against the previous lights and TLAS.
// Current GBuffer inputs stay transient. A removed light has a known zero
// contribution, so its cached sample can also contribute without a ray.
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
    uint  previousSampleDataValid;
    uint  previousDepthValid;
    uint  previousSceneValid;
    uint  lightingReady;
    float depthRejectionBias;
};
#include <Shaders/ScopeBindings.hlsli>

Texture2D<uint2>             g_SampleIdentity             : register(t0, space2);
Texture2D<float4>            g_SampleData                 : register(t1, space2);
Texture2D<uint2>             g_PreviousSampleIdentity     : register(t2, space2);
Texture2D<float4>            g_PreviousSampleData         : register(t3, space2);
Texture2D<float>             g_Depth                      : register(t4, space2);
Texture2D<float4>            g_Velocity                   : register(t5, space2);
Texture2D<float>             g_PreviousDepth              : register(t6, space2);
Texture2D<float4>            g_GBufferNormal              : register(t7, space2);
Texture2D<float4>            g_GBufferSurface             : register(t8, space2);
Texture2D<float4>            g_GBufferBaseColor           : register(t9, space2);
Texture2D<float4>            g_GBufferGeometricNormal     : register(t10, space2);
Texture2D<float4>            g_GBufferShadowOriginOffset  : register(t11, space2);
RaytracingAccelerationStructure g_PreviousScene          : register(t12, space2);

// xy: contribution delta, zw: corresponding brighter reference per signal.
RWTexture2D<float4> g_Gradient : register(u0, space2);

struct ShadowProbe
{
    RayDesc Ray;
    float2 CurrentLuminance;
    float2 PreviousUnoccluded;
    float2 GradientBound;
    float Score;
};

void IncludeGradient(float2 current, float2 previous, inout float4 gradient)
{
    const float2 delta = abs(current - previous);
    const float2 reference = max(current, previous);
    if (delta.x > gradient.x || (delta.x == gradient.x && reference.x > gradient.z))
    {
        gradient.xz = float2(delta.x, reference.x);
    }
    if (delta.y > gradient.y || (delta.y == gradient.y && reference.y > gradient.w))
    {
        gradient.yw = float2(delta.y, reference.y);
    }
}

float3 PreviousReceiverPosition(ViewData view, TemporalSurface surface, float2 previousViewUV,
    float previousViewZ, float3 currentWorldPosition)
{
    // Prefer the exact current point when it agrees with the quantized motion.
    // This avoids self-intersection on static receivers during camera motion.
    const float4 projected = mul(view.prevViewProjection, float4(currentWorldPosition, 1.0));
    if (projected.w > 0.0)
    {
        const float2 projectedUV = projected.xy / projected.w * float2(0.5, -0.5) + 0.5;
        const float2 uvError = float2(VelocityDepthQuantizationError(surface.Velocity.x),
                                      VelocityDepthQuantizationError(surface.Velocity.y)) * 0.5;
        const float projectedViewZ = mul(view.prevView, float4(currentWorldPosition, 1.0)).z;
        if (all(abs(projectedUV - previousViewUV) <= uvError + 1e-6)
            && abs(projectedViewZ - previousViewZ)
                <= VelocityDepthQuantizationError(surface.Velocity.z) + 1e-5)
        {
            return currentWorldPosition;
        }
    }

    const float4 params = view.prevInvDeviceZToViewZ;
    const float deviceZ = params.z > 0.5
        ? params.x + params.y / previousViewZ
        : params.x * previousViewZ + params.y;
    const float2 ndc = previousViewUV * float2(2.0, -2.0) + float2(-1.0, 1.0);
    const float4 world = mul(view.prevInvViewProj, float4(ndc, deviceZ, 1.0));
    return world.xyz / world.w;
}

void ConsiderCurrentSample(ViewData view, TemporalSurface receiver, float2 previousViewUV,
    float previousViewZ, inout float4 gradient, inout ShadowProbe best)
{
    const int2 pixel = receiver.Pixel;
    const uint2 packed = g_SampleIdentity.Load(int3(pixel, 0));
    if (packed.x == 0u)
    {
        return;
    }

    const uint slot = packed.x - 1u;
    const LightData currentLight = GetLightBySlot(slot, false);
    if (!IsAnalyticLight(currentLight.type))
    {
        return;
    }

    const float4 record = g_SampleData.Load(int3(pixel, 0));
    const LightData previousLight = GetLightBySlot(slot, true);
    if (previousLight.type == LIGHT_TYPE_INVALID)
    {
        IncludeGradient(record.zw, 0.0, gradient);
        return;
    }
    if (previousLight.type != currentLight.type)
    {
        return;
    }

    const GBufferData gbuffer = DecodeGBufferData(g_GBufferNormal, g_GBufferSurface, g_GBufferBaseColor, pixel);
    const float3 currentWorldPosition = SvPositionToWorld(view, float4(float2(pixel) + 0.5, receiver.DeviceZ, 1.0));
    const float3 previousWorldPosition = PreviousReceiverPosition(view, receiver, previousViewUV, previousViewZ, currentWorldPosition);
    if (!all(isfinite(previousWorldPosition)))
    {
        return;
    }

    LightSamplingContext context;
    context.WorldPosition = previousWorldPosition;
    context.MaterialMipLevel = 0.0;
    context.TwoSidedEmission = true;
    LightSampleLocation location;
    location.LightSlotId = slot;
    location.PrimitiveIndex = packed.y;
    location.Coordinates = record.xy;
    LightSample lightSample;
    if (!ReconstructAnalyticLightSample(context, location, DecodeAnalyticLight(previousLight), lightSample))
    {
        IncludeGradient(record.zw, 0.0, gradient);
        return;
    }

    GeometrySurface surface = (GeometrySurface)0;
    surface.WorldPosition = previousWorldPosition;
    surface.WorldGeometricNormal = normalize(DecodeNormal(g_GBufferGeometricNormal.Load(int3(pixel, 0)).xyz));
    const float3 shadowOriginOffset = g_GBufferShadowOriginOffset.Load(int3(pixel, 0)).xyz;
    if ((!any(shadowOriginOffset != 0.0) && dot(surface.WorldGeometricNormal, lightSample.Direction) <= 0.0)
        || !(lightSample.Pdf > 0.0) || !any(lightSample.Radiance > 0.0))
    {
        IncludeGradient(record.zw, 0.0, gradient);
        return;
    }

    RayTracingMaterial material = (RayTracingMaterial)0;
    material.WorldNormal = normalize(gbuffer.WorldNormal);
    material.Inputs.Roughness = gbuffer.Roughness;
    material.DiffuseColor = gbuffer.DiffuseColor;
    material.SpecularColor = gbuffer.SpecularColor;
    const float3 eye = mul(view.invView, float4(0.0, 0.0, 0.0, 1.0)).xyz;
    const BRDFResult brdf = EvaluateRayTracingBRDF(material, normalize(eye - currentWorldPosition), lightSample.Direction);
    // Same conditional PDF as the cached estimate. The selection PMF and MIS weight
    // belong to the shaded output and would introduce unrelated changes here.
    const float3 incident = lightSample.Radiance / lightSample.Pdf;
    const float2 unoccluded = float2(LuminanceRec709(brdf.Diffuse * incident), LuminanceRec709(brdf.Specular * incident));

    RayTracingLightingSettings settings;
    settings.RayBias = max(1e-4, max(abs(previousWorldPosition.x),
        max(abs(previousWorldPosition.y), abs(previousWorldPosition.z))) * 2e-6);
    settings.MaxDistance = 1e30;
    settings.InstanceMask = 0xFF;
    RayDesc ray;
    if (!any(unoccluded > 0.0) || !MakeSampledLightShadowRay(surface, lightSample, settings, shadowOriginOffset, ray))
    {
        IncludeGradient(record.zw, unoccluded, gradient);
        return;
    }

    // Opaque visibility makes the target either zero or unoccluded. This bound
    // also gives currently shadowed samples (zero cached luminance) a chance.
    const float2 bound = max(record.zw, abs(record.zw - unoccluded));
    const float score = max(bound.x, bound.y);
    if (score > best.Score)
    {
        best.Ray = ray;
        best.CurrentLuminance = record.zw;
        best.PreviousUnoccluded = unoccluded;
        best.GradientBound = bound;
        best.Score = score;
    }
}

void IncludeRemovedLight(ViewData view, int2 previousPixel, float previousViewZ, float depthError, inout float4 gradient)
{
    const uint packedSlot = g_PreviousSampleIdentity.Load(int3(previousPixel, 0)).x;
    if (packedSlot == 0u)
    {
        return;
    }

    const uint slot = packedSlot - 1u;
    // An emissive mesh can lose its old slot when its geometry or texture changes.
    if (!IsAnalyticLight(GetLightBySlot(slot, true).type))
    {
        return;
    }

    const LightData currentLight = GetLightBySlot(slot, false);
    const bool extinguished = currentLight.type == LIGHT_TYPE_INVALID
        || !any(currentLight.color * currentLight.intensity > 0.0);
    if (extinguished
        && IsTemporalDepthConsistent(previousViewZ, g_PreviousDepth.Load(int3(previousPixel, 0)),
            view.prevInvDeviceZToViewZ, depthError, g_Scope.depthRejectionBias))
    {
        IncludeGradient(0.0, g_PreviousSampleData.Load(int3(previousPixel, 0)).zw, gradient);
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

    float4 gradient = 0.0;
    if (g_Scope.lightingReady == 0 || g_Scope.previousDepthValid == 0 || view.temporalHistoryValid == 0)
    {
        g_Gradient[dispatchThreadId.xy] = gradient;
        return;
    }

    TemporalHistoryValidationSettings validation;
    validation.HistoryResourcesValid = true;
    validation.DepthRejectionBias = g_Scope.depthRejectionBias;
    validation.MotionRejectionPixels = 0.0;
    const bool previousSamplesReady = g_Scope.previousSamplesValid != 0 && g_Scope.previousSampleDataValid != 0;
    const bool previousSceneReady = g_Scope.previousSceneValid != 0;
    ShadowProbe best = (ShadowProbe)0;

    [loop]
    for (int y = 0; y < blockSize; ++y)
    {
        [loop]
        for (int x = 0; x < blockSize; ++x)
        {
            const int2 pixel = blockOrigin + int2(x, y);
            if (any(pixel > maxPx))
            {
                continue;
            }
            const TemporalSurface receiver = LoadTemporalSurface(g_Depth, g_Velocity, pixel);
            if (receiver.DeviceZ <= 0.0 || !IsVelocityDepthValid(receiver.Velocity))
            {
                continue;
            }
            uint shadingModel;
            uint selectiveOutputMask;
            DecodeShadingModel(g_GBufferSurface.Load(int3(pixel, 0)).a, shadingModel, selectiveOutputMask);
            if (shadingModel != SHADINGMODELID_DEFAULT_LIT)
            {
                continue;
            }

            const TemporalMotionSelection motion = SelectTemporalMotion(view, minPx, maxPx, receiver, g_Depth, g_Velocity, 0u);
            const TemporalHistoryValidation paired = ValidateTemporalHistory(view, minPx, maxPx,
                receiver, motion, g_Depth, g_Velocity, g_PreviousDepth, validation);
            if (!paired.Valid)
            {
                continue;
            }

            // Start at the actual raster sample, undo its jitter and apply motion.
            const float2 previousViewUV = paired.HistoryViewUV - TemporalNDCToUVDelta(view.temporalAAJitter.xy);
            const float previousViewZ = ConvertFromDeviceZ(view, receiver.DeviceZ) + receiver.Velocity.z;
            if (!IsTemporalViewUVValid(previousViewUV) || !isfinite(previousViewZ) || previousViewZ <= 0.0)
            {
                continue;
            }

            if (previousSceneReady)
            {
                ConsiderCurrentSample(view, receiver, previousViewUV, previousViewZ, gradient, best);
            }
            const float2 previousRasterUV = previousViewUV + TemporalNDCToUVDelta(view.temporalAAJitter.zw);
            if (previousSamplesReady && IsTemporalViewUVValid(previousRasterUV))
            {
                const int2 previousPixel = minPx + int2(floor(previousRasterUV * view.viewSizeAndInvSize.xy));
                if (all(previousPixel <= maxPx))
                {
                    IncludeRemovedLight(view, previousPixel, previousViewZ, VelocityDepthQuantizationError(receiver.Velocity.z), gradient);
                }
            }
        }
    }

    if (best.Score > 0.0 && any(best.GradientBound > gradient.xy))
    {
        const bool visible = TraceOpaqueVisibility(g_PreviousScene, best.Ray, 0xFF);
        IncludeGradient(best.CurrentLuminance, visible ? best.PreviousUnoccluded : 0.0, gradient);
    }
    g_Gradient[dispatchThreadId.xy] = gradient;
}
