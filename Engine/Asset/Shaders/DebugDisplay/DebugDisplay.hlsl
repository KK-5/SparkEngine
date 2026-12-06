// DebugDisplay.hlsl — the viewport's debug signals, presented over the tonemapped image.
// A full-screen triangle that shows one of three measurements of the frame: the GBuffer's
// world-space normals, the denoiser's history confidence, or the direct light's relative
// gradient. DebugDisplayPass draws it after TonemapPass, so it overwrites the tonemapped
// swap chain inside the view rect, and only runs at all while one of them is asked for.
//
// Nothing here is tonemapped: these are measurements of the frame, not an image of it. The
// pass therefore binds no exposure, no look and no glow, and each mode only carries a display
// encoding (OETF) so a value below 1 does not read as black.
//
// One mode per frame: the pass picks the mode from the viewport settings and declares only
// that mode's inputs, so the branches below keep an unbound texture unread.

#include <Shaders/ViewBindings.hlsli>   // space1: the view rect

struct ScopeParameters
{
    uint viewIndex;
    uint showNormals;
    uint showConfidence;
    uint showGradient;
    uint gradientBlockSize;
};

#include <Shaders/ScopeBindings.hlsli>

// Per-pass inputs (space2 = per-pass tier), declared by DebugDisplayPass's Scope.
Texture2D<float4> g_GBufferNormal : register(t0, space2);
Texture2D<float>  g_SceneDepth    : register(t1, space2);   // R32_FLOAT
// Denoiser history confidence per signal; declared only while the confidence view is up.
Texture2D<float>  g_DiffConfidence : register(t2, space2);
Texture2D<float>  g_SpecConfidence : register(t3, space2);
// Filtered direct light gradient per probe block; declared only in the gradient view.
Texture2D<float4> g_LightGradient : register(t4, space2);

struct VSOutput
{
    float4 position : SV_Position;
    float2 uv       : TEXCOORD0;
};

VSOutput VSMain(uint vertexId : SV_VertexID)
{
    // Full-screen triangle from SV_VertexID: NDC (-1,-1),(3,-1),(-1,3). No depth test,
    // so z is arbitrary (0).
    float2 uv = float2((vertexId << 1) & 2, vertexId & 2);
    VSOutput output;
    output.position = float4(uv * 2.0 - 1.0, 0.0, 1.0);
    output.uv       = uv;
    return output;
}

// Display encoding (OETF): linear -> sRGB-ish. The same one Tonemap.hlsl ends with, so a
// debug signal and the tonemapped image around it are displayed alike.
float3 OETF(float3 linearColor)
{
    return pow(linearColor, 1.0 / 2.2);
}

float4 PSMain(VSOutput input) : SV_Target0
{
    const ViewData view = GetView(g_Scope.viewIndex);

    int3 px = int3(int2(input.position.xy - view.viewRectMin.xy + view.inputViewRectMin.xy), 0);
    [branch]
    if (g_Scope.showNormals != 0)
    {
        // The GBuffer already encodes world-space shading normals into [0, 1].
        // Reversed-Z clears to zero, where there is no surface normal to display.
        const float3 normalColor = g_SceneDepth.Load(px) > 0.0 ? g_GBufferNormal.Load(px).rgb : 0.0;
        return float4(normalColor, 1.0);
    }

    [branch]
    if (g_Scope.showConfidence != 0)
    {
        // Inverted so the steady state is black: red distrusts diffuse history, green specular.
        // OETF keeps a small drop visible instead of reading as near-black.
        const float2 distrusted = 1.0 - float2(g_DiffConfidence.Load(px), g_SpecConfidence.Load(px));
        return float4(OETF(float3(saturate(distrusted), 0.0)), 1.0);
    }

    [branch]
    if (g_Scope.showGradient != 0)
    {
        // Relative gradient per lobe: red for specular, blue for diffuse.
        const uint blockSize = max(g_Scope.gradientBlockSize, 1u);
        uint gradientWidth;
        uint gradientHeight;
        g_LightGradient.GetDimensions(gradientWidth, gradientHeight);
        const int2 localPixel = int2(input.position.xy - view.viewRectMin.xy);
        const int2 probe = clamp(localPixel / int(blockSize), int2(0, 0),
            int2(gradientWidth, gradientHeight) - 1);
        const float4 gradient = max(g_LightGradient.Load(int3(probe, 0)), 0.0);
        const float2 relative = gradient.xy / max(gradient.zw, 1e-6);
        return float4(OETF(saturate(float3(relative.y, 0.0, relative.x))), 1.0);
    }

    // The pass is skipped in every other mode, so this is only reachable through a stale
    // constant. Black rather than the tonemap: this pass never presents the tonemap.
    return float4(0.0, 0.0, 0.0, 1.0);
}
