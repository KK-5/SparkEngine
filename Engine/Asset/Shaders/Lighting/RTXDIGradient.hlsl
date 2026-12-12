// Reference implementation of RTXDI's gradient pass, kept separate from the reservoir-based
// LightHistoryGradient pass so the two can be compared without sharing any code.
//
// Mirrors RTXDI's DenoisingPasses/ComputeGradients.hlsl:
//   * one probe per RTXDI_GRAD_FACTOR square of pixels;
//   * select the brighter of the current and the previous frame's sampled luminance, and use
//     that frame as the reference;
//   * map the sample to the other frame, re-shade it there, and report the difference.
//
// Deliberate substitutions for this renderer, each marked where it applies: the previous pixel
// comes from reprojection instead of RTXDI's temporal resampling output, and the gradient is
// stored without RTXDI's FP16 storage scale because the target image is FP32.
#include <Shaders/ViewBindings.hlsli>
#include <Shaders/Lib/Temporal/TemporalHistoryValidation.hlsli>
#include "DirectLightingCommon.hlsli"

struct ScopeParameters
{
    uint  viewIndex;
    uint  gradFactor;
    uint  previousLuminanceValid;
    uint  previousReservoirValid;
    uint  previousDepthValid;
    uint  previousMaterialValid;
    uint  previousSceneValid;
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
// RTXDI: u_RestirLuminance and t_PrevRestirLuminance, the sampled lighting luminance written by
// the shading pass. xy is diffuse, specular.
Texture2D<float2>            g_Luminance                  : register(t15, space2);
Texture2D<float2>            g_PreviousLuminance          : register(t16, space2);
Texture2D<uint4>             g_ReservoirSample            : register(t17, space2);
Texture2D<uint4>             g_ReservoirWeights           : register(t18, space2);
Texture2D<uint4>             g_PreviousReservoirSample    : register(t19, space2);
Texture2D<uint4>             g_PreviousReservoirWeights   : register(t20, space2);
SamplerState                 g_MaterialSampler            : register(s0, space2);

// xy: difference between the reference and the re-shaded luminance, zw: the brighter one.
RWTexture2D<float4> g_Gradient : register(u0, space2);

float3 PreviousViewUVToWorld(ViewData view, float2 previousViewUV, float deviceZ)
{
    const float2 ndc = previousViewUV * float2(2.0, -2.0) + float2(-1.0, 1.0);
    const float4 position = mul(view.prevInvViewProj, float4(ndc, deviceZ, 1.0));
    return position.xyz / position.w;
}

float3 PreviousWorldFromViewZ(ViewData view, float2 previousViewUV, float previousViewZ)
{
    const float4 params = view.prevInvDeviceZToViewZ;
    const float deviceZ = params.z > 0.5
        ? params.x + params.y / previousViewZ
        : params.x * previousViewZ + params.y;
    return PreviousViewUVToWorld(view, previousViewUV, deviceZ);
}

// The previous frame's surface position at a previous-frame pixel.
float3 PreviousSurfaceWorldPosition(ViewData view, int2 previousPixel, float previousDeviceZ)
{
    const float2 previousRasterUV = TemporalBufferPixelToViewUV(view, float2(previousPixel) + 0.5);
    const float2 previousViewUV = previousRasterUV - TemporalNDCToUVDelta(view.temporalAAJitter.zw);
    return PreviousViewUVToWorld(view, previousViewUV, previousDeviceZ);
}

GBufferData LoadSurface(bool previousFrame, int2 pixel)
{
    if (previousFrame)
    {
        return DecodeGBufferData(g_PreviousGBufferNormal, g_PreviousGBufferSurface,
            g_PreviousGBufferBaseColor, pixel);
    }
    return DecodeGBufferData(g_GBufferNormal, g_GBufferSurface, g_GBufferBaseColor, pixel);
}

float3 LoadGeometricNormal(bool previousFrame, int2 pixel)
{
    const float4 sample = previousFrame
        ? g_PreviousGBufferGeometricNormal.Load(int3(pixel, 0))
        : g_GBufferGeometricNormal.Load(int3(pixel, 0));
    return DecodeNormal(sample.xyz);
}

float3 LoadShadowOriginOffset(bool previousFrame, int2 pixel)
{
    const float4 sample = previousFrame
        ? g_PreviousGBufferShadowOriginOffset.Load(int3(pixel, 0))
        : g_GBufferShadowOriginOffset.Load(int3(pixel, 0));
    return sample.xyz;
}

struct ProbeCoordinates
{
    int2 CurrentPixel;
    int2 PreviousPixel;
    float CurrentDeviceZ;
    float PreviousDeviceZ;
    float2 PreviousViewUV;
    float PreviousViewZ;
};

// Spark uses motion reprojection in place of RTXDI's temporal resampling output.
bool FindProbeCoordinates(ViewData view, int2 minPx, int2 maxPx, int2 pixel, out ProbeCoordinates probe)
{
    probe = (ProbeCoordinates)0;
    const TemporalSurface surface = LoadTemporalSurface(g_Depth, g_Velocity, pixel);
    if (!(surface.DeviceZ > 0.0 && surface.DeviceZ <= 1.0)
        || !IsTemporalMotionValid(surface.Velocity.xy) || !IsVelocityDepthValid(surface.Velocity))
    {
        return false;
    }

    const float2 rasterUV = TemporalBufferPixelToViewUV(view, float2(pixel) + 0.5);
    const float2 previousRasterUV = ReprojectTemporalDepthUV(view, rasterUV, surface.Velocity.xy);
    const float previousViewZ = ConvertFromDeviceZ(view, surface.DeviceZ) + surface.Velocity.z;
    if (!IsTemporalViewUVValid(previousRasterUV) || !isfinite(previousViewZ) || previousViewZ <= 0.0)
    {
        return false;
    }

    const int2 previousPixel = minPx + int2(previousRasterUV * view.viewSizeAndInvSize.xy);
    if (any(previousPixel > maxPx))
    {
        return false;
    }
    const float previousDeviceZ = g_PreviousDepth.Load(int3(previousPixel, 0));
    if (!(previousDeviceZ > 0.0 && previousDeviceZ <= 1.0))
    {
        return false;
    }

    float edgeStrength;
    if (!ValidateTemporalDepthEnvelope(view, minPx, maxPx, surface, previousRasterUV,
            g_Scope.depthRejectionBias, g_Depth, g_Velocity, g_PreviousDepth, edgeStrength))
    {
        return false;
    }

    probe.CurrentPixel = pixel;
    probe.PreviousPixel = previousPixel;
    probe.CurrentDeviceZ = surface.DeviceZ;
    probe.PreviousDeviceZ = previousDeviceZ;
    // The integer pixel addresses cached records. World motion uses the continuous point.
    probe.PreviousViewUV = previousRasterUV - TemporalNDCToUVDelta(view.temporalAAJitter.zw);
    probe.PreviousViewZ = previousViewZ;
    return true;
}

bool IsSampleVisibleInOtherScene(RaytracingAccelerationStructure scene, DirectLightingSurface surface,
    LightSample light, RayTracingLightingSettings settings, bool foundByBrdf)
{
    RayDesc shadowRay;
    if (!foundByBrdf && MakeSampledLightShadowRay(surface.Geometry, light, settings, surface.ShadowOriginOffset, shadowRay))
    {
        if (!TraceOpaqueVisibility(scene, shadowRay, settings.InstanceMask))
        {
            return false;
        }
    }

    // BRDF proposals found the emitter on this ray in the reference frame. In the other frame
    // it needs a fresh test. Light proposals for mesh emitters use the same admissibility test.
    if (SupportSampleDirectLightWithBrdf(light, settings))
    {
        RayDesc receiverRay = MakeDirectLightingReceiverRay(surface.Geometry, light.Direction, settings);
        receiverRay.TMax = light.Distance - settings.RayBias;
        if (receiverRay.TMax > receiverRay.TMin)
        {
            return TraceOpaqueVisibility(scene, receiverRay, settings.InstanceMask);
        }
    }
    return true;
}

// The other frame's version of the selected sample, shaded on the other frame's position and
// tested against the other frame's scene. RTXDI's ShadeSurfaceWithLightSample with
// prevFrameTLAS = !usePrevSample and enableVisibilityReuse = false.
//
// The material and the view direction come from the reference frame, the position and the scene
// from the other one, exactly as RTXDI builds its surface: the G-buffer of the reference frame
// with worldPos moved to the other frame.
float2 ShadeSampleInOtherFrame(ViewData view, bool referencePrevious, int2 referencePixel,
    float3 referenceWorldPosition, float3 otherWorldPosition, ReSTIRDIReservoir reservoir, LightData otherLight)
{
    if (otherLight.type == LIGHT_TYPE_INVALID)
    {
        return 0.0;
    }
    const GBufferData gbuffer = LoadSurface(referencePrevious, referencePixel);
    if (gbuffer.ShadingModelID != SHADINGMODELID_DEFAULT_LIT)
    {
        return 0.0;
    }

    const float3 referenceEye = mul(referencePrevious ? view.prevInvView : view.invView, float4(0.0, 0.0, 0.0, 1.0)).xyz;
    DirectLightingSurface surface = MakeDirectLightingSurface(gbuffer, referenceWorldPosition,
        LoadGeometricNormal(referencePrevious, referencePixel), LoadShadowOriginOffset(referencePrevious, referencePixel),
        referenceEye);
    surface.Geometry.WorldPosition = otherWorldPosition;

    const LightSampleLocation location = MakeReSTIRDIReservoirLocation(reservoir);
    const LightSamplingContext context = MakeDirectLightingSamplingContext(otherWorldPosition);
    LightSample light;
    if (!ReconstructLightSample(context, location, otherLight, g_MaterialSampler, light)
        || !(light.Pdf > 0.0) || !any(light.Radiance > 0.0))
    {
        return 0.0;
    }
    if (!any(surface.ShadowOriginOffset != 0.0) && dot(surface.Geometry.WorldGeometricNormal, light.Direction) <= 0.0)
    {
        return 0.0;
    }

    const RayTracingLightingSettings settings = MakeDirectLightingSettings(otherWorldPosition);
    const bool foundByBrdf = IsReSTIRDIReservoirFoundByBrdf(reservoir);
    bool visible;
    if (referencePrevious)
    {
        visible = IsSampleVisibleInOtherScene(g_CurrentScene, surface, light, settings, foundByBrdf);
    }
    else
    {
        visible = IsSampleVisibleInOtherScene(g_PreviousScene, surface, light, settings, foundByBrdf);
    }
    if (!visible)
    {
        return 0.0;
    }

    const BRDFResult brdf = EvaluateRayTracingBRDF(surface.Material, surface.ViewDirection, light.Direction);
    const float weight = GetReSTIRDIReservoirSolidAngleWeight(reservoir);
    const float3 diffuse = brdf.Diffuse * light.Radiance * weight;
    const float3 specular = brdf.Specular * light.Radiance * weight;
    return float2(LuminanceRec709(diffuse), LuminanceRec709(specular));
}

[numthreads(8, 8, 1)]
void CSMain(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    const ViewData view = GetView(g_Scope.viewIndex);
    int2 minPx;
    int2 maxPx;
    TemporalViewPixelBounds(view, minPx, maxPx);

    const int factor = int(g_Scope.gradFactor);
    const int2 blockOrigin = minPx + int2(dispatchThreadId.xy) * factor;
    if (any(blockOrigin > maxPx))
    {
        return;
    }

    float4 gradient = 0.0;
    if (g_Scope.lightingReady == 0 || g_Scope.previousLuminanceValid == 0
        || g_Scope.previousReservoirValid == 0 || g_Scope.previousDepthValid == 0
        || g_Scope.previousMaterialValid == 0 || g_Scope.previousSceneValid == 0 || view.temporalHistoryValid == 0)
    {
        g_Gradient[dispatchThreadId.xy] = gradient;
        return;
    }

    // Rank the paired probes by RTXDI's brightest sampled luminance across both frames.
    bool usePrevSample = false;
    ProbeCoordinates selected = (ProbeCoordinates)0;
    float2 selectedLuminance = 0.0;

    [loop]
    for (int y = 0; y < factor; ++y)
    {
        [loop]
        for (int x = 0; x < factor; ++x)
        {
            const int2 pixel = blockOrigin + int2(x, y);
            if (any(pixel > maxPx))
            {
                continue;
            }
            ProbeCoordinates probe;
            if (!FindProbeCoordinates(view, minPx, maxPx, pixel, probe))
            {
                continue;
            }

            const float2 currentLuminance = g_Luminance.Load(int3(pixel, 0));
            const float2 previousLuminance = g_PreviousLuminance.Load(int3(probe.PreviousPixel, 0));
            const float currentMax = max(currentLuminance.x, currentLuminance.y);
            const float previousMax = max(previousLuminance.x, previousLuminance.y);
            const float selectedMax = max(selectedLuminance.x, selectedLuminance.y);
            if (currentMax > selectedMax && currentMax > previousMax)
            {
                usePrevSample = false;
                selected = probe;
                selectedLuminance = currentLuminance;
            }
            else if (previousMax > selectedMax)
            {
                usePrevSample = true;
                selected = probe;
                selectedLuminance = previousLuminance;
            }
        }
    }

    if (selectedLuminance.x > 0.0 || selectedLuminance.y > 0.0)
    {
        // RTXDI loads the reservoir the selected luminance came from.
        const int2 selectedFramePixel = usePrevSample ? selected.PreviousPixel : selected.CurrentPixel;
        ReSTIRDIReservoir reservoir;
        if (usePrevSample)
        {
            reservoir = LoadReSTIRDIReservoir(g_PreviousReservoirSample, g_PreviousReservoirWeights, selectedFramePixel);
        }
        else
        {
            reservoir = LoadReSTIRDIReservoir(g_ReservoirSample, g_ReservoirWeights, selectedFramePixel);
        }

        if (!IsValidReSTIRDIReservoir(reservoir))
        {
            // Nothing to re-shade here: the whole luminance is the change.
            gradient.xy = selectedLuminance;
            gradient.zw = selectedLuminance;
        }
        else
        {
            // RTXDI maps the light index into the other frame. Slots are stable here, so an
            // invalid record on the other side means the light appeared or disappeared, which
            // RTXDI reports as a full-luminance gradient.
            const LightSampleLocation location = MakeReSTIRDIReservoirLocation(reservoir);
            const LightData otherLight = GetLightBySlot(location.LightSlotId, !usePrevSample);
            // RTXDI's surface choice, using its own frame's G-buffer with the position moved to
            // the other frame: worldMotion forward when the reference is the previous frame,
            // prevWorldPos backwards when it is the current one.
            const float3 currentWorldPosition = SvPositionToWorld(
                view, float4(float2(selected.CurrentPixel) + 0.5, selected.CurrentDeviceZ, 1.0));
            const float3 previousWorldPosition = PreviousWorldFromViewZ(
                view, selected.PreviousViewUV, selected.PreviousViewZ);

            float3 referenceWorldPosition = currentWorldPosition;
            float3 otherWorldPosition = previousWorldPosition;
            if (usePrevSample)
            {
                referenceWorldPosition = PreviousSurfaceWorldPosition(
                    view, selected.PreviousPixel, selected.PreviousDeviceZ);
                otherWorldPosition = referenceWorldPosition + (currentWorldPosition - previousWorldPosition);
            }

            if (all(isfinite(referenceWorldPosition)) && all(isfinite(otherWorldPosition)))
            {
                float2 luminance = ShadeSampleInOtherFrame(view, usePrevSample, selectedFramePixel,
                    referenceWorldPosition, otherWorldPosition, reservoir, otherLight);
                // Match the FP16 rounding of the cached reference luminance before comparing.
                luminance = f16tof32(f32tof16(luminance));
                gradient.xy = abs(selectedLuminance - luminance);
                gradient.zw = max(selectedLuminance, luminance);
            }
        }
    }

    g_Gradient[dispatchThreadId.xy] = gradient;
}
