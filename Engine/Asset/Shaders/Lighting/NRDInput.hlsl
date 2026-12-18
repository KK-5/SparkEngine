#include <NRD.hlsli>
#include <Shaders/ViewBindings.hlsli>
#include <Shaders/Lib/Velocity.hlsli>
#include "DirectLightingSignal.hlsli"

struct ScopeParameters
{
    uint2 inputSize;
    uint viewIndex;
    uint probeBlockSize;
    uint previousConfidenceValid;
    uint useReferenceConfidence;
    float referenceDiffuseResetThreshold;
    float referenceDarknessBias;
};

#include <Shaders/ScopeBindings.hlsli>

Texture2D<float4> g_RawDiffuse : register(t0, space2);
Texture2D<float4> g_RawSpecular : register(t1, space2);
Texture2D<float4> g_RawNormalRoughness : register(t2, space2);
Texture2D<float4> g_RawMotion : register(t3, space2);
Texture2D<float> g_RawViewZ : register(t4, space2);
Texture2D<float4> g_LightGradient : register(t5, space2);
Texture2D<float> g_PreviousDiffConfidence : register(t6, space2);
Texture2D<float> g_PreviousSpecConfidence : register(t7, space2);
// The RTXDI reference chain's own confidence, forwarded when it is the active source.
Texture2D<float> g_ReferenceDiffConfidence : register(t8, space2);
Texture2D<float> g_ReferenceSpecConfidence : register(t9, space2);
SamplerState g_LinearSampler : register(s0, space2);

RWTexture2D<float4> g_Diffuse : register(u0, space2);
RWTexture2D<float4> g_Specular : register(u1, space2);
RWTexture2D<float4> g_NormalRoughness : register(u2, space2);
RWTexture2D<float4> g_Motion : register(u3, space2);
RWTexture2D<float> g_DiffConfidence : register(u4, space2);
RWTexture2D<float> g_SpecConfidence : register(u5, space2);

// RTXDI's ConfidencePass parameters. The darkness bias also keeps the division safe for a
// probe with no observation, and the blend spreads an invalidation over a few frames so a
// light that turns off does not make the denoiser dip.
static const float kDarknessBias = 0.01;
static const float kConfidenceSensitivity = 4.0;
static const float kConfidenceBlend = 0.5;
static const float kTemporalPower = 0.25;
static const float kConfidenceLevels = 255.0; // R8_UNORM feedback

// A lobe whose reference is a small part of the probe's contribution cannot judge its own
// change: that reads as a small number over a small number and reports a full relative change
// for a rounding error. Floor the denominator at this share of the probe's total instead; the
// max leaves a dominant lobe's reference untouched. RTXDI only has the absolute bias above,
// which covers a probe that is dark in both lobes but not a weak lobe of a bright one.
static const float kDarknessShare = 0.25;

float2 ResolveLightConfidence(uint2 pixel)
{
    const bool useReference = g_Scope.useReferenceConfidence != 0;
    float2 confidence = 1.0;
    [branch]
    if (useReference)
    {
        confidence = float2(g_ReferenceDiffConfidence.Load(int3(pixel, 0)),
            g_ReferenceSpecConfidence.Load(int3(pixel, 0)));
        if (g_Scope.referenceDiffuseResetThreshold <= 0.0)
        {
            return confidence;
        }
    }

    // Direct lighting marks sky and unsupported shading models as outside the denoising range.
    if (g_Scope.probeBlockSize == 0u || g_RawViewZ.Load(int3(pixel, 0)) >= 1e30)
    {
        return confidence;
    }

    const ViewData view = GetView(g_Scope.viewIndex);
    const int2 viewMin = int2(view.viewRectMin.xy);
    const int2 viewEnd = min(viewMin + int2(view.viewSizeAndInvSize.xy), int2(g_Scope.inputSize));
    const int2 localPixel = int2(pixel) - viewMin;
    if (any(localPixel < 0) || any(int2(pixel) >= viewEnd))
    {
        return confidence;
    }

    // Upsample the A-trous filtered gradient bilinearly, as the reference does at 1/N scale.
    uint gradientWidth;
    uint gradientHeight;
    g_LightGradient.GetDimensions(gradientWidth, gradientHeight);
    if (gradientWidth == 0u || gradientHeight == 0u)
    {
        return confidence;
    }
    const float2 gradientUV = ((float2(localPixel) + 0.5) / float(g_Scope.probeBlockSize))
        / float2(gradientWidth, gradientHeight);
    const float4 gradient = max(g_LightGradient.SampleLevel(g_LinearSampler, gradientUV, 0), 0.0);

    if (useReference)
    {
        // Override the final RELAX input without feeding the reset into RTXDI's confidence history.
        const float relativeDiffuse = gradient.x / (gradient.z + g_Scope.referenceDarknessBias);
        confidence.x = relativeDiffuse >= g_Scope.referenceDiffuseResetThreshold ? 0.0 : confidence.x;
        return confidence;
    }

    // RTXDI's darkness bias keeps noise on a dark surface from discarding its history; the
    // share floor does the same for a weak lobe.
    const float total = max(gradient.z + gradient.w, 1e-6);
    const float2 reference = max(gradient.zw, kDarknessShare * total) + kDarknessBias;
    confidence = saturate(1.0 - gradient.xy / reference);
    confidence = saturate(pow(confidence, kConfidenceSensitivity));

    // A short history on the confidence itself: a light that turns off produces a gradient for
    // one frame only, and resetting the denoiser at once leaves it biased on that frame.
    const float2 motion = g_RawMotion.Load(int3(pixel, 0)).xy;
    if (g_Scope.previousConfidenceValid != 0 && kConfidenceBlend < 1.0
        && all(isfinite(motion)) && !all(motion == kDirectLightingInvalidMotion))
    {
        const float2 previousPosition = float2(localPixel) + 0.5 + motion * view.viewSizeAndInvSize.xy;
        if (all(previousPosition >= 0.0) && all(previousPosition < float2(viewEnd - viewMin)))
        {
            const int2 previousPixel = viewMin + int2(previousPosition);
            const float2 previous = float2(
                g_PreviousDiffConfidence.Load(int3(previousPixel, 0)),
                g_PreviousSpecConfidence.Load(int3(previousPixel, 0)));
            const float2 blended = lerp(pow(previous, kTemporalPower),
                pow(confidence, kTemporalPower), kConfidenceBlend);
            const float2 previousCode = round(previous * kConfidenceLevels);
            const float2 currentCode = round(confidence * kConfidenceLevels);
            float2 blendedCode = round(pow(saturate(blended), 1.0 / kTemporalPower) * kConfidenceLevels);

            // Advance one level when storing the blend would otherwise repeat the old code.
            if (blendedCode.x == previousCode.x)
            {
                blendedCode.x += sign(currentCode.x - previousCode.x);
            }
            if (blendedCode.y == previousCode.y)
            {
                blendedCode.y += sign(currentCode.y - previousCode.y);
            }
            confidence = blendedCode / kConfidenceLevels;
        }
    }
    return confidence;
}

[numthreads(8, 8, 1)]
void CSMain(uint3 dispatchThread : SV_DispatchThreadID)
{
    const uint2 pixel = dispatchThread.xy;
    if (any(pixel >= g_Scope.inputSize))
    {
        return;
    }

    const float2 confidence = ResolveLightConfidence(pixel);
    g_DiffConfidence[pixel] = confidence.x;
    g_SpecConfidence[pixel] = confidence.y;

    const float4 diffuse = g_RawDiffuse[pixel];
    const float4 specular = g_RawSpecular[pixel];
    const float4 normalRoughness = g_RawNormalRoughness[pixel];
    const float perceptualRoughness = normalRoughness.w;

    // RELAX expects hit distance in scene units.
    g_Diffuse[pixel] = RELAX_FrontEnd_PackRadianceAndHitDist(diffuse.rgb, diffuse.w, true);
    g_Specular[pixel] = RELAX_FrontEnd_PackRadianceAndHitDist(specular.rgb, specular.w, true);
    g_NormalRoughness[pixel] = NRD_FrontEnd_PackNormalAndRoughness(normalRoughness.xyz, perceptualRoughness, 0.0);

    // RELAX reconstructs previous viewZ as current viewZ + motion.z.
    // An off-screen UV rejects history when the surface has no valid depth motion.
    const float4 motion = g_RawMotion[pixel];
    const bool valid = IsVelocityDepthValid(motion) && all(isfinite(motion.xy))
        && !all(motion.xy == kDirectLightingInvalidMotion);
    g_Motion[pixel] = valid ? float4(motion.xyz, 0.0) : float4(kDirectLightingInvalidMotion, 0.0, 0.0);
}
