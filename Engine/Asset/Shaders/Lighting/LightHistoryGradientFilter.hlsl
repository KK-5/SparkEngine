// One pass of RTXDI's A-trous filter over the probe grid: a 3x3 triangular kernel with a
// stride that doubles per pass, so four passes reach a wide radius with nine taps each.
struct ScopeParameters
{
    uint2 size;
    uint  stepShift;
};
#include <Shaders/ScopeBindings.hlsli>

Texture2D<float4>   g_Input  : register(t0, space2);
RWTexture2D<float4> g_Output : register(u0, space2);

[numthreads(8, 8, 1)]
void CSMain(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    const uint2 pixel = dispatchThreadId.xy;
    if (any(pixel >= g_Scope.size))
    {
        return;
    }

    const int step = int(1u << g_Scope.stepShift);
    float4 accumulated = 0.0;
    float weightSum = 0.0;
    [unroll]
    for (int y = -1; y <= 1; ++y)
    {
        [unroll]
        for (int x = -1; x <= 1; ++x)
        {
            const int2 tap = int2(pixel) + int2(x, y) * step;
            if (all(tap >= 0) && all(tap < int2(g_Scope.size)))
            {
                const float weight = (x == 0 ? 1.0 : 0.5) * (y == 0 ? 1.0 : 0.5);
                accumulated += weight * g_Input.Load(int3(tap, 0));
                weightSum += weight;
            }
        }
    }
    g_Output[pixel] = accumulated / weightSum;
}
