// Converts the filtered reference gradients into NRD history confidence, mirroring RTXDI's
// ConfidencePass: darkness bias, power curve, then a short non-linear temporal filter so a
// one-frame change keeps the denoiser distrusting for a few frames.
#include <Shaders/ViewBindings.hlsli>
#include <Shaders/Lib/Temporal/TemporalReprojection.hlsli>

struct ScopeParameters
{
    uint  viewIndex;
    uint  gradFactor;
    uint  previousConfidenceValid;
    float darknessBias;
    float sensitivity;
    float blendFactor;
};
#include <Shaders/ScopeBindings.hlsli>

Texture2D<float4>   g_Gradient                   : register(t0, space2);
Texture2D<float2>   g_Velocity                   : register(t1, space2);
Texture2D<float>    g_PreviousDiffConfidence     : register(t2, space2);
Texture2D<float>    g_PreviousSpecConfidence     : register(t3, space2);
SamplerState        g_LinearSampler              : register(s0, space2);
RWTexture2D<float>  g_DiffConfidence             : register(u0, space2);
RWTexture2D<float>  g_SpecConfidence             : register(u1, space2);

[numthreads(8, 8, 1)]
void CSMain(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    const ViewData view = GetView(g_Scope.viewIndex);
    int2 minPx;
    int2 maxPx;
    TemporalViewPixelBounds(view, minPx, maxPx);
    const int2 pixel = int2(dispatchThreadId.xy);
    if (any(pixel < minPx) || any(pixel > maxPx))
    {
        return;
    }

    // The gradient reference is one probe per gradFactor square, sampled bilinearly.
    uint gradientWidth;
    uint gradientHeight;
    g_Gradient.GetDimensions(gradientWidth, gradientHeight);
    if (gradientWidth == 0u || gradientHeight == 0u)
    {
        return;
    }
    const int2 localPixel = pixel - minPx;
    const float2 inputUV = ((float2(localPixel) + 0.5) / float(g_Scope.gradFactor))
        / float2(gradientWidth, gradientHeight);
    float4 gradient = g_Gradient.SampleLevel(g_LinearSampler, inputUV, 0);
    gradient = max(gradient, 0.0);

    // Darkness bias: avoid discarding history because of noise on very dark surfaces. It also
    // keeps the division safe for a probe that observed nothing.
    gradient.zw += g_Scope.darknessBias;

    float2 confidence = saturate(1.0 - gradient.xy / gradient.zw);
    // Diagnostic: increase sensitivity only for diffuse shadow changes.
    confidence = saturate(pow(confidence, float2(16.0, g_Scope.sensitivity)));

    if (g_Scope.blendFactor < 1.0 && g_Scope.previousConfidenceValid != 0 && view.temporalHistoryValid != 0)
    {
        const float2 motion = g_Velocity.Load(int3(pixel, 0));
        if (IsTemporalMotionValid(motion))
        {
            const float2 rasterUV = TemporalBufferPixelToViewUV(view, float2(pixel) + 0.5);
            const float2 previousRasterUV = ReprojectTemporalDepthUV(view, rasterUV, motion);
            const float2 previousPosition = previousRasterUV * view.viewSizeAndInvSize.xy;
            if (all(previousPosition >= 0.0) && all(previousPosition < float2(maxPx - minPx + 1)))
            {
                const int2 previousPixel = minPx + int2(previousPosition);
                const float2 previous = float2(
                    g_PreviousDiffConfidence.Load(int3(previousPixel, 0)),
                    g_PreviousSpecConfidence.Load(int3(previousPixel, 0)));

                // Non-linear space holds on to lower confidence longer than to high confidence:
                // a singular change needs more than one frame of distrust, because ReSTIR needs
                // a little time to stabilize.
                const float power = 0.25;
                const float2 blended = lerp(pow(previous, power), pow(confidence, power),
                    g_Scope.blendFactor);
                confidence = pow(saturate(blended), 1.0 / power);
            }
        }
    }

    g_DiffConfidence[pixel] = confidence.x;
    g_SpecConfidence[pixel] = confidence.y;
}
