// Re-evaluates one stored light sample per probe block in the other frame and reports the
// difference as that block's gradient. The pair comes from the shared surface validation
// with radius 0, so both sides describe one surface one frame apart. The sample, its cached
// luminance and the material it was shaded with all come from the same frame: this one, or
// the persisted previous one.
#include <Shaders/ViewBindings.hlsli>
#include <Shaders/Lib/DeferredShadingCommon.hlsli>
#include <Shaders/Lib/RayTracing/RayTracingLighting.hlsli>
#include <Shaders/Lib/Sample/ReSTIRDIReservoir.hlsli>
#include <Shaders/Lib/Temporal/TemporalHistoryValidation.hlsli>
#include "DirectLightingSignal.hlsli"

struct ScopeParameters
{
    uint  viewIndex;
    uint  probeBlockSize;
    uint  previousSamplesValid;
    uint  previousSampleDataValid;
    uint  previousDepthValid;
    uint  previousMaterialValid;
    uint  previousSceneValid;
    uint  previousReservoirValid;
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
Texture2D<float4>            g_PreviousGBufferNormal      : register(t13, space2);
Texture2D<float4>            g_PreviousGBufferSurface     : register(t14, space2);
Texture2D<float4>            g_PreviousGBufferBaseColor   : register(t15, space2);
RaytracingAccelerationStructure g_CurrentScene           : register(t16, space2);
Texture2D<float4>            g_PreviousGBufferGeometricNormal    : register(t17, space2);
Texture2D<float4>            g_PreviousGBufferShadowOriginOffset : register(t18, space2);
// The reservoir records: selection compares the visible target score each frame actually
// produced on this surface, which a shadow or a light change moves even where another pixel
// in the block is far brighter. Only the weights plane carries it.
Texture2D<uint4>             g_ReservoirWeights           : register(t19, space2);
Texture2D<uint4>             g_PreviousReservoirWeights   : register(t20, space2);

// xy: contribution delta, zw: corresponding brighter reference per signal.
RWTexture2D<float4> g_Gradient : register(u0, space2);

struct ProbeCandidate
{
    TemporalSurface Receiver;
    int2            PreviousPixel;
    float2          PreviousViewUV;
    float           PreviousViewZ;
    uint            Slot;
    float2          Luminance;
    float           Score;
    bool            FromPrevious;
};

// A pixel's cached sample, if this pass can re-evaluate that kind of light.
bool LoadCandidate(Texture2D<uint2> identity, Texture2D<float4> data, int2 pixel, bool previousFrame,
    out uint slot, out float2 luminance)
{
    const uint packed = identity.Load(int3(pixel, 0)).x;
    slot = packed - 1u;
    luminance = 0.0;
    if (packed == 0u || !IsAnalyticLight(GetLightBySlot(slot, previousFrame).type))
    {
        return false;
    }
    luminance = data.Load(int3(pixel, 0)).zw;
    return true;
}

// How much light this record's sample actually delivered here: the unoccluded target score the
// sampling pass measured, scaled by the visibility the shading pass measured. Zero for an empty
// or occluded record, which is what makes a shadow appear as a change.
float VisibleReservoirScore(ReSTIRDIReservoir reservoir)
{
    return IsReSTIRDIReservoirVisible(reservoir) ? reservoir.targetPdf : 0.0;
}

// How much of a probe's score comes from brightness rather than from the change itself. Without
// it a block whose pixels are all static still picks its brightest pixel, as before.
static const float kProbeScoreBias = 0.01;

float3 PreviousViewUVToWorld(ViewData view, float2 previousViewUV, float deviceZ)
{
    const float2 ndc = previousViewUV * float2(2.0, -2.0) + float2(-1.0, 1.0);
    const float4 world = mul(view.prevInvViewProj, float4(ndc, deviceZ, 1.0));
    return world.xyz / world.w;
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

    // That depth came from the FP16 motion vector, so it can be off by the quantization error.
    // Bias towards the camera: a point slightly in front of the surface only shifts where the
    // shadow ray starts, one behind it starts inside the geometry and the ray hits the surface
    // itself. The bias is far below the depth envelope, so the probe is still kept.
    const float safeViewZ = max(previousViewZ - VelocityDepthQuantizationError(surface.Velocity.z),
        previousViewZ * 0.5);
    const float4 params = view.prevInvDeviceZToViewZ;
    const float deviceZ = params.z > 0.5
        ? params.x + params.y / safeViewZ
        : params.x * safeViewZ + params.y;
    return PreviousViewUVToWorld(view, previousViewUV, deviceZ);
}

void EvaluateProbe(ViewData view, ProbeCandidate probe, inout float4 gradient)
{
    const bool targetPrevious = !probe.FromPrevious;

    // The material belongs to the frame the sample came from, so both shadings use one BRDF.
    GBufferData gbuffer;
    if (probe.FromPrevious)
    {
        gbuffer = DecodeGBufferData(g_PreviousGBufferNormal, g_PreviousGBufferSurface,
            g_PreviousGBufferBaseColor, probe.PreviousPixel);
    }
    else
    {
        gbuffer = DecodeGBufferData(g_GBufferNormal, g_GBufferSurface, g_GBufferBaseColor, probe.Receiver.Pixel);
    }
    if (gbuffer.ShadingModelID != SHADINGMODELID_DEFAULT_LIT)
    {
        return;
    }

    const float3 currentWorldPosition = SvPositionToWorld(
        view, float4(float2(probe.Receiver.Pixel) + 0.5, probe.Receiver.DeviceZ, 1.0));
    const float4 viewOrigin = float4(0.0, 0.0, 0.0, 1.0);
    float3 sourceEye = mul(view.invView, viewOrigin).xyz;
    float3 sourceWorldPosition = currentWorldPosition;
    if (probe.FromPrevious)
    {
        // Use the raster sample whose material and luminance were cached.
        const float previousDeviceZ = g_PreviousDepth.Load(int3(probe.PreviousPixel, 0));
        if (!(previousDeviceZ > 0.0))
        {
            return;
        }
        const float2 previousRasterUV = TemporalBufferPixelToViewUV(view, float2(probe.PreviousPixel) + 0.5);
        const float2 sourceViewUV = previousRasterUV - TemporalNDCToUVDelta(view.temporalAAJitter.zw);
        sourceWorldPosition = PreviousViewUVToWorld(view, sourceViewUV, previousDeviceZ);
        sourceEye = mul(view.prevInvView, viewOrigin).xyz;
    }
    const float3 previousReceiver = PreviousReceiverPosition(
        view, probe.Receiver, probe.PreviousViewUV, probe.PreviousViewZ, currentWorldPosition);
    const float3 receiverMotion = currentWorldPosition - previousReceiver;
    // Move the exact cached sample point with the receiver. Using the current raster
    // sample directly would turn subpixel jitter into a lighting change.
    const float3 targetWorldPosition = probe.FromPrevious ? sourceWorldPosition + receiverMotion : previousReceiver;
    if (!all(isfinite(sourceWorldPosition)) || !all(isfinite(targetWorldPosition)))
    {
        return;
    }

    const LightData targetLight = GetLightBySlot(probe.Slot, targetPrevious);
    const float4 record = probe.FromPrevious
        ? g_PreviousSampleData.Load(int3(probe.PreviousPixel, 0))
        : g_SampleData.Load(int3(probe.Receiver.Pixel, 0));
    LightSampleLocation location;
    location.LightSlotId = probe.Slot;
    location.PrimitiveIndex = 0u;
    location.Coordinates = record.xy;

    // Geometric surface of the frame that shaded the sample: the geometric normal bounds the
    // light's half space and the shadow origin offset displaces the ray start, so both belong
    // to the frame whose luminance is being compared against.
    float4 geometricNormalSample;
    float4 shadowOriginSample;
    if (probe.FromPrevious)
    {
        geometricNormalSample = g_PreviousGBufferGeometricNormal.Load(int3(probe.PreviousPixel, 0));
        shadowOriginSample = g_PreviousGBufferShadowOriginOffset.Load(int3(probe.PreviousPixel, 0));
    }
    else
    {
        geometricNormalSample = g_GBufferGeometricNormal.Load(int3(probe.Receiver.Pixel, 0));
        shadowOriginSample = g_GBufferShadowOriginOffset.Load(int3(probe.Receiver.Pixel, 0));
    }
    GeometrySurface surface = (GeometrySurface)0;
    surface.WorldPosition = targetWorldPosition;
    surface.WorldGeometricNormal = normalize(DecodeNormal(geometricNormalSample.xyz));
    const float3 shadowOriginOffset = shadowOriginSample.xyz;

    LightSamplingContext context;
    context.WorldPosition = targetWorldPosition;
    context.MaterialMipLevel = 0.0;
    context.TwoSidedEmission = true;
    LightSample lightSample;
    if (targetLight.type == LIGHT_TYPE_INVALID
        || !ReconstructAnalyticLightSample(context, location, DecodeAnalyticLight(targetLight), lightSample)
        || (!any(shadowOriginOffset != 0.0) && dot(surface.WorldGeometricNormal, lightSample.Direction) <= 0.0)
        || !(lightSample.Pdf > 0.0) || !any(lightSample.Radiance > 0.0))
    {
        // The target frame contributes nothing: the whole cached value is the change.
        gradient = float4(probe.Luminance, probe.Luminance);
        return;
    }

    RayTracingMaterial material = (RayTracingMaterial)0;
    material.WorldNormal = normalize(gbuffer.WorldNormal);
    material.Inputs.Roughness = gbuffer.Roughness;
    material.DiffuseColor = gbuffer.DiffuseColor;
    material.SpecularColor = gbuffer.SpecularColor;

    // Hold the source view direction fixed so camera motion does not become a lighting change.
    const BRDFResult brdf = EvaluateRayTracingBRDF(
        material, normalize(sourceEye - sourceWorldPosition), lightSample.Direction);
    // Same conditional PDF as the cached estimate. The selection PMF and the MIS weight
    // belong to the shaded output and would introduce unrelated changes here.
    const float3 incident = lightSample.Radiance / lightSample.Pdf;
    const float2 unoccluded = float2(
        LuminanceRec709(brdf.Diffuse * incident), LuminanceRec709(brdf.Specular * incident));

    float2 contribution = unoccluded;
    RayTracingLightingSettings settings;
    settings.RayBias = max(1e-4, max(abs(targetWorldPosition.x),
        max(abs(targetWorldPosition.y), abs(targetWorldPosition.z))) * 2e-6);
    settings.MaxDistance = 1e30;
    settings.InstanceMask = 0xFF;
    RayDesc ray;
    if (any(unoccluded > 0.0) && MakeSampledLightShadowRay(surface, lightSample, settings, shadowOriginOffset, ray))
    {
        const bool visible = targetPrevious
            ? TraceOpaqueVisibility(g_PreviousScene, ray, 0xFF)
            : TraceOpaqueVisibility(g_CurrentScene, ray, 0xFF);
        contribution = visible ? unoccluded : 0.0;
    }
    gradient = float4(abs(probe.Luminance - contribution), max(probe.Luminance, contribution));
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
    if (g_Scope.lightingReady == 0 || g_Scope.previousDepthValid == 0 || g_Scope.previousMaterialValid == 0
        || g_Scope.previousSceneValid == 0 || view.temporalHistoryValid == 0)
    {
        g_Gradient[dispatchThreadId.xy] = gradient;
        return;
    }

    TemporalHistoryValidationSettings validation;
    validation.HistoryResourcesValid = true;
    validation.DepthRejectionBias = g_Scope.depthRejectionBias;
    validation.MotionRejectionPixels = 0.0;
    const bool previousSamplesReady = g_Scope.previousSamplesValid != 0 && g_Scope.previousSampleDataValid != 0;
    const bool previousReservoirReady = g_Scope.previousReservoirValid != 0;

    // The block's brightest cached sample on either side. The current side has to beat both
    // the running best and its own previous side, so a tie goes to the previous frame.
    ProbeCandidate best = (ProbeCandidate)0;
    best.Receiver.Pixel = -1;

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

            const TemporalMotionSelection motion = SelectTemporalMotion(
                view, minPx, maxPx, receiver, g_Depth, g_Velocity, 0u);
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
            const float2 previousRasterUV = previousViewUV + TemporalNDCToUVDelta(view.temporalAAJitter.zw);
            if (!IsTemporalViewUVValid(previousRasterUV))
            {
                continue;
            }
            const int2 previousPixel = minPx + int2(floor(previousRasterUV * view.viewSizeAndInvSize.xy));
            if (any(previousPixel > maxPx))
            {
                continue;
            }

            uint currentSlot;
            float2 currentLuminance;
            const bool hasCurrent = LoadCandidate(
                g_SampleIdentity, g_SampleData, pixel, false, currentSlot, currentLuminance);
            uint previousSlot = 0u;
            float2 previousLuminance = 0.0;
            const bool hasPrevious = previousSamplesReady
                && LoadCandidate(g_PreviousSampleIdentity, g_PreviousSampleData, previousPixel, true,
                    previousSlot, previousLuminance);
            if (!hasCurrent && !hasPrevious)
            {
                continue;
            }

            // Rank by the distrust this pixel would generate, weighted by how much light is at
            // stake. change^2 / brightness is "relative change times absolute change": a shadow
            // that just appeared on a dim pixel beats sampling noise on a static pixel that
            // merely happens to be far brighter, which max(brightness) alone never caught. The
            // score comes from the records' visible target score; without a previous record it
            // falls back to brightness alone, as it was before.
            const float currentVisible = VisibleReservoirScore(
                LoadReSTIRDIReservoirWeights(g_ReservoirWeights, pixel));
            const float previousVisible = previousReservoirReady
                ? VisibleReservoirScore(LoadReSTIRDIReservoirWeights(g_PreviousReservoirWeights, previousPixel))
                : currentVisible;
            const float brightness = max(currentVisible, previousVisible);
            const float change = abs(currentVisible - previousVisible);
            const float score = previousReservoirReady
                ? change * change / (brightness + kProbeScoreBias)
                : brightness;
            if (!(score > best.Score))
            {
                continue;
            }

            // Both frames describe the same change, so probe the sample that carried more
            // light here: its re-evaluation is the one that shows what changed.
            const bool probePrevious = hasPrevious && (!hasCurrent || previousVisible > currentVisible);
            best.Receiver = receiver;
            best.PreviousPixel = previousPixel;
            best.PreviousViewUV = previousViewUV;
            best.PreviousViewZ = previousViewZ;
            best.Slot = probePrevious ? previousSlot : currentSlot;
            best.Luminance = probePrevious ? previousLuminance : currentLuminance;
            best.Score = score;
            best.FromPrevious = probePrevious;
        }
    }

    if (best.Receiver.Pixel.x >= 0 && best.Score > 0.0)
    {
        EvaluateProbe(view, best, gradient);
    }
    g_Gradient[dispatchThreadId.xy] = gradient;
}
