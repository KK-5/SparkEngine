// Tonemap.hlsl — final post-process pass. A full-screen triangle that samples the
// linear-HDR SceneColor (R16G16B16A16_FLOAT, written by the lighting + skybox passes),
// applies exposure -> tone curve -> display encoding, and writes the LDR swap chain.
// This is the pivot from linear-HDR scene space to display-referred LDR; UIPass draws
// on top afterwards (UI is authored in display space and must NOT be tonemapped).
//
// The chain is three ordered, independent stages: (1) exposure — a linear scale that
// picks which slice of the HDR range the camera is sensitive to; (2) the tone curve —
// AgX with its look, scene-linear into display-linear [0,1], or Reinhard when the view
// has no TonemapComponent; (3) the OETF — display encoding (gamma). They are kept
// separate so the tone operator can change without touching exposure or gamma.
//
// SceneColor is read with Load (integer pixel fetch, 1:1, no sampler) — the natural
// fit for a full-res point read, matching the deferred lighting pass's GBuffer reads.
// This pass replaces the old CopyFrameBufferPass hardware blit: once HDR→LDR needs a
// shader, the tonemap draw can target the swap chain directly, so no separate copy.

#include <Shaders/ViewBindings.hlsli>   // space1: exposure, the view rect
#include <Shaders/Lib/AgX.hlsli>

struct ScopeParameters
{
    uint viewIndex;
    uint showNormals;
    uint showConfidence;
    uint showGradient;
    uint gradientBlockSize;
};

#include <Shaders/ScopeBindings.hlsli>

// Per-pass inputs (space2 = per-pass tier), declared by TonemapPass's Scope.
Texture2D<float4> g_SceneColor    : register(t0, space2);
Texture2D<float4> g_Bloom         : register(t1, space2);   // BloomPass's glow, half the render size
Texture2D<float4> g_GBufferNormal : register(t2, space2);
Texture2D<float>  g_SceneDepth    : register(t3, space2);
// Denoiser history confidence per signal; declared only while the confidence view is up.
Texture2D<float>  g_DiffConfidence : register(t4, space2);
Texture2D<float>  g_SpecConfidence : register(t5, space2);
// Filtered direct light gradient per probe block; declared only in the gradient view.
Texture2D<float4> g_LightGradient : register(t6, space2);
SamplerState      g_LinearSampler : register(s0, space2);

cbuffer TonemapParams : register(b0, space2)
{
    float  g_SceneWeight;       // 1 - bloom intensity
    float  g_BloomWeight;       // bloom intensity / bloom level count; 0 without bloom
    float  g_LookContrast;      // the view's AgX look (TonemapComponent), see AgXLook
    float  g_LookSaturation;
    uint   g_LookGreyscale;
    uint   g_TonemapEnabled;    // 0: the view has no TonemapComponent, and the look is unused
};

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

// Tone curve: exposed scene-linear HDR into display-linear [0,1]. AgX, graded by the look;
// exposure lives upstream of this, so the operator can change independently. Without a
// TonemapComponent, per-channel Reinhard: crude, but it keeps the image usable.
float3 ToneCurve(float3 hdr)
{
    // Uniform across the draw.
    if (g_TonemapEnabled == 0)
    {
        return hdr / (hdr + 1.0);  // Reinhard
    }
    return AgX(hdr, g_LookContrast, g_LookSaturation, g_LookGreyscale != 0);
}

// Display encoding (OETF): linear -> sRGB-ish. Kept separate from the tone curve so
// changing the operator never touches gamma (and this can later defer to an sRGB
// swap chain that applies the transfer function in hardware).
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
        // Each lobe's own relative change, and how much of the probe is specular: blue is the
        // diffuse change, red the specular one, green tells whether that lobe is degenerate.
        // All three are ratios, so the view needs no exposure.
        const uint blockSize = max(g_Scope.gradientBlockSize, 1u);
        uint gradientWidth;
        uint gradientHeight;
        g_LightGradient.GetDimensions(gradientWidth, gradientHeight);
        const int2 localPixel = int2(input.position.xy - view.viewRectMin.xy);
        const int2 probe = clamp(localPixel / int(blockSize), int2(0, 0),
            int2(gradientWidth, gradientHeight) - 1);
        const float4 gradient = max(g_LightGradient.Load(int3(probe, 0)), 0.0);
        const float total = max(gradient.z + gradient.w, 1e-6);
        const float2 relative = gradient.xy / max(gradient.zw, 1e-6);
        return float4(OETF(saturate(float3(relative.y, gradient.w / total, relative.x))), 1.0);
    }

    float3 hdr = g_SceneColor.Load(px).rgb * g_SceneWeight;

    // Uniform across the draw. Without bloom g_Bloom is not bound, so it must not be read.
    if (g_BloomWeight > 0.0)
    {
        // The glow covers the whole input buffer, at a fraction of its size.
        const float2 uv = (float2(px.xy) + 0.5) * view.inputBufferSizeAndInvSize.zw;
        hdr += g_Bloom.SampleLevel(g_LinearSampler, uv, 0).rgb * g_BloomWeight;
    }

    // Out of the PreExposure domain, the glow included; exposure is the artistic scale, this is not.
    hdr *= view.oneOverPreExposure;

    hdr *= view.exposure;              // (1) exposure: linear scale before the tone curve
    float3 mapped = ToneCurve(hdr);    // (2) tone curve
    return float4(OETF(mapped), 1.0);  // (3) display encoding
}
