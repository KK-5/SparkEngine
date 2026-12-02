// One round of A-trous filtering over the probe grid with a 3x3 triangular kernel.
#include <Shaders/Lib/Temporal/TemporalReprojection.hlsli>

struct ScopeParameters
{
    uint2 size;
    uint  viewIndex;
    uint  probeBlockSize;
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

    int2 viewMin;
    int2 viewMax;
    TemporalViewPixelBounds(GetView(g_Scope.viewIndex), viewMin, viewMax);
    const int blockSize = int(g_Scope.probeBlockSize);
    const int2 viewProbeSize = (max(viewMax - viewMin + 1, 0) + blockSize - 1) / blockSize;
    const int2 filterSize = min(viewProbeSize, int2(g_Scope.size));
    if (any(int2(pixel) >= filterSize))
    {
        g_Output[pixel] = 0.0;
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
            if (all(tap >= 0) && all(tap < filterSize))
            {
                const float weight = (x == 0 ? 1.0 : 0.5) * (y == 0 ? 1.0 : 0.5);
                accumulated += weight * g_Input.Load(int3(tap, 0));
                weightSum += weight;
            }
        }
    }
    g_Output[pixel] = accumulated / weightSum;
}
