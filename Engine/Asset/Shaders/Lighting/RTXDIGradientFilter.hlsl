// A-trous filter over the reference gradients, mirroring RTXDI's FilterGradientsPass: a 3x3
// triangular kernel whose stride doubles every pass.
#pragma once

#include <Shaders/ViewBindings.hlsli>

struct ScopeParameters
{
    uint2 size;
    uint  passIndex;
};
#include <Shaders/ScopeBindings.hlsli>

Texture2D<float4>   g_Input  : register(t0, space2);
RWTexture2D<float4> g_Output : register(u0, space2);

[numthreads(8, 8, 1)]
void CSMain(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    const int2 pixel = int2(dispatchThreadId.xy);
    const int2 size = int2(g_Scope.size);
    if (any(pixel >= size))
    {
        return;
    }

    // The filtering step increases with each pass.
    const int step = 1 << g_Scope.passIndex;

    float4 accumulated = 0.0;
    float weightSum = 0.0;
    [unroll] for (int y = -1; y <= 1; ++y)
    {
        [unroll] for (int x = -1; x <= 1; ++x)
        {
            const int2 position = pixel + int2(x, y) * step;
            if (any(position < 0) || any(position >= size))
            {
                continue;
            }
            // Triangular filter kernel produces a smooth result after a few iterations.
            const float weight = (x == 0 ? 1.0 : 0.5) * (y == 0 ? 1.0 : 0.5);
            accumulated += g_Input.Load(int3(position, 0)) * weight;
            weightSum += weight;
        }
    }

    g_Output[pixel] = accumulated / weightSum;
}
