// Map filtered relative gradients to history confidence before temporal filtering and R8 storage.
#include <Shaders/ViewBindings.hlsli>
#include <Shaders/Lib/Temporal/TemporalReprojection.hlsli>

struct ScopeParameters
{
    uint  viewIndex;
    uint  gradFactor;
    uint  previousConfidenceValid;
    float darknessBias;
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

float2 GradientToConfidence(float2 relative)
{
    // At this relative change, confidence is halfway between the floor and full history.
    const float scale = 0.001;
    const float minConfidence = 0.02;
    const float2 x = relative / scale;
    return minConfidence + (1.0 - minConfidence) / (1.0 + x * x);
}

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

    // The filtered gradient is one probe per gradFactor square, sampled bilinearly.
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
    const float4 gradient = max(g_Gradient.SampleLevel(g_LinearSampler, inputUV, 0), 0.0);
    const float2 relative = gradient.xy / (gradient.zw + g_Scope.darknessBias);
    const float2 currentConfidence = GradientToConfidence(relative);
    float2 confidence = currentConfidence;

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
                // R8_UNORM feedback can stall one code below full confidence.
                // Advance toward the target only when rounding would repeat the previous code.
                const float levels = 255.0;
                const float2 previousCode = round(previous * levels);
                const float2 currentCode = round(confidence * levels);
                float2 blendedCode = round(pow(saturate(blended), 1.0 / power) * levels);
                if (blendedCode.x == previousCode.x)
                {
                    blendedCode.x += sign(currentCode.x - previousCode.x);
                }
                if (blendedCode.y == previousCode.y)
                {
                    blendedCode.y += sign(currentCode.y - previousCode.y);
                }
                confidence = blendedCode / levels;
            }
        }
    }

    // Respond immediately to moving shadows while retaining filtered recovery.
    g_DiffConfidence[pixel] = min(confidence.x, currentConfidence.x);
    g_SpecConfidence[pixel] = confidence.y;
}
