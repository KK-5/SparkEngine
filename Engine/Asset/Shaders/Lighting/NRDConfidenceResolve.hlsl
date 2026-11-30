Texture2D<uint> g_PackedPreviousConfidence : register(t0, space2);
RWTexture2D<float> g_DiffConfidence : register(u0, space2);
RWTexture2D<float> g_SpecConfidence : register(u1, space2);

[numthreads(8, 8, 1)]
void CSMain(uint3 dispatchThread : SV_DispatchThreadID)
{
    uint width;
    uint height;
    g_PackedPreviousConfidence.GetDimensions(width, height);
    const uint2 pixel = dispatchThread.xy;
    if (any(pixel >= uint2(width, height)))
    {
        return;
    }

    const uint packed = g_PackedPreviousConfidence[pixel];
    const float2 confidence = 1.0 - float2(packed & 0xffu, packed >> 8u) / 255.0;
    g_DiffConfidence[pixel] = confidence.x;
    g_SpecConfidence[pixel] = confidence.y;
}
