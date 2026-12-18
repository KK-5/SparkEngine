#include <Shaders/ViewBindings.hlsli>
#include "DirectLightingSignal.hlsli"

struct ScopeParameters
{
    uint2 inputSize;
    uint viewIndex;
};
#include <Shaders/ScopeBindings.hlsli>

Texture2D<float4> g_RawMotion : register(t0, space2);
Texture2D<float> g_DiffConfidence : register(t1, space2);
Texture2D<float> g_SpecConfidence : register(t2, space2);
RWTexture2D<uint> g_PackedPreviousConfidence : register(u0, space2);

void ScatterDistrust(int2 pixel, uint2 distrust)
{
    // Motion can map multiple current pixels to the same pixel in the history.
    // Keep the strongest distrust in each of the two packed 8-bit channels.
    uint observed = g_PackedPreviousConfidence[pixel];
    [allow_uav_condition]
    while (true)
    {
        const uint2 current = uint2(observed & 0xffu, observed >> 8u);
        const uint2 combined = max(current, distrust);
        const uint updated = combined.x | (combined.y << 8u);
        if (updated == observed)
        {
            return;
        }

        uint prior;
        InterlockedCompareExchange(g_PackedPreviousConfidence[pixel], observed, updated, prior);
        if (prior == observed)
        {
            return;
        }
        observed = prior;
    }
}

[numthreads(8, 8, 1)]
void CSMain(uint3 dispatchThread : SV_DispatchThreadID)
{
    const uint2 pixel = dispatchThread.xy;
    if (any(pixel >= g_Scope.inputSize))
    {
        return;
    }

    const float2 confidence = float2(g_DiffConfidence[pixel], g_SpecConfidence[pixel]);
    const uint2 distrust = uint2(round(saturate(1.0 - confidence) * 255.0));
    const float2 motion = g_RawMotion[pixel].xy;
    if (!any(distrust != 0u) || !all(isfinite(motion)) || all(motion == kDirectLightingInvalidMotion))
    {
        return;
    }

    const ViewData view = GetView(g_Scope.viewIndex);
    const int2 localPixel = int2(pixel) - int2(view.viewRectMin.xy);
    const float2 viewSize = floor(view.viewSizeAndInvSize.xy + 0.5);
    if (view.temporalHistoryValid == 0u || any(localPixel < 0) || any(float2(localPixel) >= viewSize))
    {
        return;
    }

    // RELAX samples the user texture at prevUVSMB = pixelUv + mv.xy.
    // Map this UV directly to texels of the confidence texture, as RELAX does.
    const float2 textureSize = float2(g_Scope.inputSize);
    const float2 previousPosition = (float2(localPixel) + 0.5) * (textureSize / viewSize) + motion * textureSize;
    if (any(previousPosition < 0.0) || any(previousPosition >= textureSize))
    {
        return;
    }

    // Write the texels covered by RELAX's bilinear sample. A texel-aligned
    // sample touches one texel, preserving the mask for zero motion.
    const float2 previousTexel = previousPosition - 0.5;
    const int2 maxPixel = int2(g_Scope.inputSize) - 1;
    const int2 firstTap = clamp(int2(floor(previousTexel)), int2(0, 0), maxPixel);
    const int2 lastTap = clamp(int2(ceil(previousTexel)), int2(0, 0), maxPixel);
    [loop]
    for (int y = firstTap.y; y <= lastTap.y; ++y)
    {
        [loop]
        for (int x = firstTap.x; x <= lastTap.x; ++x)
        {
            ScatterDistrust(int2(x, y), distrust);
        }
    }
}
