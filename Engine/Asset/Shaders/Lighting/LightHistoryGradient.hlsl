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
    uint  previousDepthValid;
    uint  previousMaterialValid;
    uint  previousSceneValid;
    uint  previousReservoirValid;
    uint  lightingReady;
    float depthRejectionBias;
};
#include <Shaders/ScopeBindings.hlsli>

Texture2D<float>             g_Depth                      : register(t0, space2);
Texture2D<float4>            g_Velocity                   : register(t1, space2);
Texture2D<float>             g_PreviousDepth              : register(t2, space2);
Texture2D<float4>            g_GBufferNormal              : register(t3, space2);
Texture2D<float4>            g_GBufferSurface             : register(t4, space2);
Texture2D<float4>            g_GBufferBaseColor           : register(t5, space2);
Texture2D<float4>            g_GBufferGeometricNormal     : register(t6, space2);
Texture2D<float4>            g_GBufferShadowOriginOffset  : register(t7, space2);
RaytracingAccelerationStructure g_PreviousScene          : register(t8, space2);
Texture2D<float4>            g_PreviousGBufferNormal      : register(t9, space2);
Texture2D<float4>            g_PreviousGBufferSurface     : register(t10, space2);
Texture2D<float4>            g_PreviousGBufferBaseColor   : register(t11, space2);
RaytracingAccelerationStructure g_CurrentScene           : register(t12, space2);
Texture2D<float4>            g_PreviousGBufferGeometricNormal    : register(t13, space2);
Texture2D<float4>            g_PreviousGBufferShadowOriginOffset : register(t14, space2);
// The reservoir records: selection compares the visible target score of the two frames, and the
// probe itself is the record's sample, rebuilt on both frames' surfaces.
Texture2D<uint4>             g_ReservoirSample            : register(t15, space2);
Texture2D<uint4>             g_ReservoirWeights           : register(t16, space2);
Texture2D<uint4>             g_PreviousReservoirSample    : register(t17, space2);
Texture2D<uint4>             g_PreviousReservoirWeights   : register(t18, space2);
SamplerState                 g_MaterialSampler            : register(s0, space2);

// xy: contribution delta, zw: corresponding brighter reference per signal.
RWTexture2D<float4> g_Gradient : register(u0, space2);

struct ProbeCandidate
{
    TemporalSurface   Receiver;
    int2              PreviousPixel;
    float2            PreviousViewUV;
    float             PreviousViewZ;
    ReSTIRDIReservoir Reservoir;
    float             Score;
    bool              FromPrevious;
};

// How much light this record's sample actually delivered here: the unoccluded target score the
// sampling pass measured, scaled by the visibility the shading pass measured. Zero for an empty
// or occluded record, which is what makes a shadow appear as a change.
float VisibleReservoirScore(ReSTIRDIReservoir reservoir)
{
    return IsReSTIRDIReservoirVisible(reservoir) ? GetReSTIRDIReservoirSolidAngleTarget(reservoir) : 0.0;
}

// The bias under the change^2/brightness score: a dim pixel whose lighting changed beats
// sampling noise on a static pixel that merely happens to be far brighter.
static const float kProbeScoreBias = 0.01;

// One frame's view of a paired surface: its material, position, eye, and the geometric surface
// that frame rasterized.
struct ProbeSurface
{
    GBufferData Gbuffer;
    float3      WorldPosition;
    float3      Eye;
    float3      GeometricNormal;
    float3      ShadowOriginOffset;
};

ProbeSurface LoadProbeSurface(bool previousFrame, int2 pixel, float3 worldPosition, float3 eye)
{
    ProbeSurface surface;
    if (previousFrame)
    {
        surface.Gbuffer = DecodeGBufferData(g_PreviousGBufferNormal, g_PreviousGBufferSurface,
            g_PreviousGBufferBaseColor, pixel);
    }
    else
    {
        surface.Gbuffer = DecodeGBufferData(g_GBufferNormal, g_GBufferSurface, g_GBufferBaseColor, pixel);
    }
    surface.WorldPosition = worldPosition;
    surface.Eye = eye;
    const float4 geometricNormal = previousFrame
        ? g_PreviousGBufferGeometricNormal.Load(int3(pixel, 0))
        : g_GBufferGeometricNormal.Load(int3(pixel, 0));
    const float4 shadowOrigin = previousFrame
        ? g_PreviousGBufferShadowOriginOffset.Load(int3(pixel, 0))
        : g_GBufferShadowOriginOffset.Load(int3(pixel, 0));
    surface.GeometricNormal = normalize(DecodeNormal(geometricNormal.xyz));
    surface.ShadowOriginOffset = shadowOrigin.xyz;
    return surface;
}

// The sample's per-lobe incident luminance on one frame's surface: the material of the frame
// that shaded the sample applied to the light's radiance, with no sampling weight. Visibility is
// the caller's: the stored one for the source frame, a fresh ray for the other frame.
bool EvaluateSampleLuminance(ProbeSurface surface, RayTracingMaterial material, float3 viewDirection,
    LightSampleLocation location, LightData lightRecord, out LightSample light, out float2 luminance)
{
    light = (LightSample)0;
    luminance = 0.0;
    if (lightRecord.type == LIGHT_TYPE_INVALID)
    {
        return false;
    }
    LightSamplingContext context;
    context.WorldPosition = surface.WorldPosition;
    context.MaterialMipLevel = 0.0;
    context.TwoSidedEmission = true;
    if (!ReconstructLightSample(context, location, lightRecord, g_MaterialSampler, light)
        || !any(light.Radiance > 0.0))
    {
        return false;
    }
    // A shadow-origin offset means the surface must not bound the light's half space.
    if (!any(surface.ShadowOriginOffset != 0.0) && dot(surface.GeometricNormal, light.Direction) <= 0.0)
    {
        return false;
    }
    const BRDFResult brdf = EvaluateRayTracingBRDF(material, viewDirection, light.Direction);
    luminance = float2(LuminanceRec709(brdf.Diffuse * light.Radiance),
        LuminanceRec709(brdf.Specular * light.Radiance));
    return true;
}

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
    const int2 sourcePixel = probe.FromPrevious ? probe.PreviousPixel : probe.Receiver.Pixel;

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

    const ProbeSurface sourceSurface = LoadProbeSurface(
        probe.FromPrevious, sourcePixel, sourceWorldPosition, sourceEye);
    if (sourceSurface.Gbuffer.ShadingModelID != SHADINGMODELID_DEFAULT_LIT)
    {
        return;
    }
    // The other frame is this same validated surface one frame away, so it keeps the source
    // frame's geometric normal and shadow offset and only moves the receiver position. Reading
    // the other frame's raster pixel here would land on the background at silhouettes, whose
    // leftover GBuffer a static scene would report as a full lighting change.
    ProbeSurface targetSurface = sourceSurface;
    targetSurface.WorldPosition = targetWorldPosition;

    // The material and the view direction belong to the frame that shaded the sample, so a
    // material change cannot read as a lighting change.
    RayTracingMaterial material = (RayTracingMaterial)0;
    material.WorldNormal = normalize(sourceSurface.Gbuffer.WorldNormal);
    material.Inputs.Roughness = sourceSurface.Gbuffer.Roughness;
    material.DiffuseColor = sourceSurface.Gbuffer.DiffuseColor;
    material.SpecularColor = sourceSurface.Gbuffer.SpecularColor;
    const float3 sourceViewDirection = normalize(sourceSurface.Eye - sourceSurface.WorldPosition);

    // Source frame: the visibility is the one the shading pass measured, which the record stores.
    const LightSampleLocation location = MakeReSTIRDIReservoirLocation(probe.Reservoir);
    LightSample sourceLight;
    float2 sourceLuminance;
    if (!EvaluateSampleLuminance(sourceSurface, material, sourceViewDirection, location,
            GetLightBySlot(location.LightSlotId, probe.FromPrevious), sourceLight, sourceLuminance)
        || !IsReSTIRDIReservoirVisible(probe.Reservoir))
    {
        sourceLuminance = 0.0;
    }

    // Target frame: the same sample rebuilt on the other frame's surface and tested against that
    // frame's scene. This difference is what the gradient reports.
    LightSample targetLight;
    float2 targetLuminance;
    if (!EvaluateSampleLuminance(targetSurface, material, sourceViewDirection, location,
            GetLightBySlot(location.LightSlotId, targetPrevious), targetLight, targetLuminance))
    {
        targetLuminance = 0.0;
    }
    else if (any(targetLuminance > 0.0))
    {
        RayTracingLightingSettings settings;
        settings.RayBias = max(1e-4, max(abs(targetWorldPosition.x),
            max(abs(targetWorldPosition.y), abs(targetWorldPosition.z))) * 2e-6);
        settings.MaxDistance = 1e30;
        settings.InstanceMask = 0xFF;
        GeometrySurface geometry = (GeometrySurface)0;
        geometry.WorldPosition = targetSurface.WorldPosition;
        geometry.WorldGeometricNormal = targetSurface.GeometricNormal;
        RayDesc ray;
        if (MakeSampledLightShadowRay(geometry, targetLight, settings, targetSurface.ShadowOriginOffset, ray))
        {
            const bool visible = targetPrevious
                ? TraceOpaqueVisibility(g_PreviousScene, ray, settings.InstanceMask)
                : TraceOpaqueVisibility(g_CurrentScene, ray, settings.InstanceMask);
            if (!visible)
            {
                targetLuminance = 0.0;
            }
        }
    }
    gradient = float4(abs(sourceLuminance - targetLuminance), max(sourceLuminance, targetLuminance));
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

            const ReSTIRDIReservoir currentRecord = LoadReSTIRDIReservoir(
                g_ReservoirSample, g_ReservoirWeights, pixel);
            ReSTIRDIReservoir previousRecord = EmptyReSTIRDIReservoir();
            if (previousReservoirReady)
            {
                previousRecord = LoadReSTIRDIReservoir(
                    g_PreviousReservoirSample, g_PreviousReservoirWeights, previousPixel);
            }
            const bool hasCurrent = IsValidReSTIRDIReservoir(currentRecord);
            const bool hasPrevious = IsValidReSTIRDIReservoir(previousRecord);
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
            const float currentVisible = VisibleReservoirScore(currentRecord);
            const float previousVisible = VisibleReservoirScore(previousRecord);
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
            if (probePrevious)
            {
                best.Reservoir = previousRecord;
            }
            else
            {
                best.Reservoir = currentRecord;
            }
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
