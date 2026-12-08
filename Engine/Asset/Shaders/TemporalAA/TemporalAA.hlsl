// Adapted from Intel Graphics Optimized TAA, based on Microsoft's MiniEngine.
// https://github.com/GameTechDev/TAA/blob/39786709cf70a1e0906196c600f6079571a33ceb/MiniEngine/Core/Shaders/TAAResolve.hlsl
// Quality path: 9-sample variance clipping, longest velocity, 5-tap bicubic,
// neighbourhood depth rejection and recursive history weight. Adaptations are
// documented in Document/TODO_TemporalHistoryValidationPlan.md, section 7.
//
// Geometry acceptance is the shared stage in Lib/Temporal/TemporalHistoryValidation.hlsli;
// this file owns the colour history: statistics, clipping, blending and the recursive weight.
//
// Copyright (c) 2019-2020, Intel Corporation
// Copyright (c) 2013-2015 Microsoft
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies
// of the Software, and to permit persons to whom the Software is furnished to do
// so, subject to the following conditions:
// The above copyright notice and this permission notice shall be included in all
// copies or substantial portions of the Software.
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.

#include <Shaders/Lib/Color.hlsli>
#include <Shaders/Lib/Temporal/TemporalHistoryValidation.hlsli>

struct ScopeParameters
{
    uint viewIndex;
};

#include <Shaders/ScopeBindings.hlsli>

Texture2D<float4> g_SceneColor    : register(t0, space2);
Texture2D<float>  g_Depth         : register(t1, space2);
Texture2D<float4> g_Velocity      : register(t2, space2); // NDC XY, previousViewZ - currentViewZ, validity
Texture2D<float4> g_History       : register(t3, space2); // linear HDR RGB, recursive history weight A
Texture2D<float>  g_PreviousDepth : register(t4, space2); // previous jittered, reversed device Z

SamplerState g_LinearSampler : register(s0, space2);

cbuffer TemporalAAParams : register(b0, space2)
{
    uint  g_TemporalAAHistoryValid;
    uint  g_PreviousDepthValid;
    uint  g_ResetColorHistory;
    float g_TemporalAAMinVarianceGamma;
    float g_TemporalAAMaxVarianceGamma;
    float g_TemporalAAMotionRejectionPixels; // pixels/frame at 1080p
    float g_TemporalAADepthRejectionBias;   // fraction of the previous far viewZ, as in MiniEngine
};

static const float kMaxEdgeClipRelaxation = 0.25;
static const float kEdgeClipMotionLimit = 0.5; // pixels per frame
static const float kMaxHistoryColor = 65504.0; // FP16 history

float3 ToPerceptual(float3 color)
{
    // Bicubic history can undershoot below zero around high-contrast edges.
    return color * rcp(1.0 + max(LuminanceRec709(color), 0.0));
}

float3 FromPerceptual(float3 color)
{
    return color * rcp(max(1.0 - LuminanceRec709(color), rcp(kMaxHistoryColor)));
}

float3 RGBToYCoCg(float3 color)
{
    return float3(
         0.25 * color.r + 0.5 * color.g + 0.25 * color.b,
         0.5  * color.r                 - 0.5 * color.b,
        -0.25 * color.r + 0.5 * color.g - 0.25 * color.b);
}

float3 YCoCgToRGB(float3 color)
{
    return float3(color.x + color.y - color.z, color.x + color.z, color.x - color.y - color.z);
}

float3 LoadCurrentColor(int2 px)
{
    const float3 color = g_SceneColor.Load(int3(px, 0)).rgb;
    return ToPerceptual(all(isfinite(color)) ? color : 0.0);
}

// Quality-mode clipping towards the current colour. Clamping the target handles
// current-colour outliers outside mean +/- sigma. For an outside component, the
// direction towards this target is necessarily nonzero, even at zero variance.
float3 ClipHistoryColor(float3 history, float3 current, float3 mean, float3 sigma, float gamma)
{
    const float3 extents = gamma * sigma;
    const float3 boxMin = mean - extents;
    const float3 boxMax = mean + extents;
    const float3 target = clamp(current, boxMin, boxMax);
    const float3 direction = target - history;
    float entry = 0.0;
    [unroll]
    for (int axis = 0; axis < 3; ++axis)
    {
        if (history[axis] < boxMin[axis])
        {
            entry = max(entry, (boxMin[axis] - history[axis]) / direction[axis]);
        }
        else if (history[axis] > boxMax[axis])
        {
            entry = max(entry, (boxMax[axis] - history[axis]) / direction[axis]);
        }
    }
    return lerp(history, target, saturate(entry));
}

float4 SampleHistoryTap(ViewData view, float2 pixelPosition, int2 minPx, int2 maxPx)
{
    // Replicate the view's edge, not a neighbouring view or unused buffer area.
    const float2 uv = clamp(pixelPosition, float2(minPx) + 0.5, float2(maxPx) + 0.5)
                    * view.bufferSizeAndInvSize.zw;
    return g_History.SampleLevel(g_LinearSampler, uv, 0);
}

// Intel's BicubicSampling5, including its approximated corner contributions.
// RGB stays linear HDR in storage so Tonemap, Bloom and SSR keep their contract.
// Alpha is sampled along with RGB, as in the reference accumulation path.
float4 SampleHistory(ViewData view, float2 viewUV, int2 minPx, int2 maxPx)
{
    const float2 samplePosition = view.viewRectMin.xy + viewUV * view.viewSizeAndInvSize.xy;
    const float2 basePosition = floor(samplePosition - 0.5) + 0.5;
    const float2 f = samplePosition - basePosition;
    const float2 f2 = f * f;
    const float2 f3 = f2 * f;
    const float2 w0 = -0.5 * f3 + f2 - 0.5 * f;
    const float2 w1 =  1.5 * f3 - 2.5 * f2 + 1.0;
    const float2 w2 = -1.5 * f3 + 2.0 * f2 + 0.5 * f;
    const float2 w3 =  0.5 * f3 - 0.5 * f2;
    const float2 w12 = w1 + w2;
    const float2 middle = basePosition + w2 / w12;

    const float4 top    = SampleHistoryTap(view, float2(middle.x, basePosition.y - 1.0), minPx, maxPx);
    const float4 left   = SampleHistoryTap(view, float2(basePosition.x - 1.0, middle.y), minPx, maxPx);
    const float4 center = SampleHistoryTap(view, middle, minPx, maxPx);
    const float4 right  = SampleHistoryTap(view, float2(basePosition.x + 2.0, middle.y), minPx, maxPx);
    const float4 bottom = SampleHistoryTap(view, float2(middle.x, basePosition.y + 2.0), minPx, maxPx);

    return (0.5 * (top + left) * w0.x + top * w12.x + 0.5 * (top + left) * w3.x) * w0.y
         + (left * w0.x + center * w12.x + right * w3.x) * w12.y
         + (0.5 * (left + bottom) * w0.x + bottom * w12.x + 0.5 * (right + bottom) * w3.x) * w3.y;
}

float4 EncodeResult(float3 perceptualColor, float historyWeight)
{
    const float3 color = clamp(FromPerceptual(perceptualColor), -kMaxHistoryColor, kMaxHistoryColor);
    return float4(color, historyWeight);
}

float4 TemporalAA(int2 px)
{
    const ViewData view = GetView(g_Scope.viewIndex);
    int2 minPx;
    int2 maxPx;
    TemporalViewPixelBounds(view, minPx, maxPx);

    const TemporalSurface surface = LoadTemporalSurface(g_Depth, g_Velocity, px);

    const float3 current = LoadCurrentColor(px);
    float3 moment1 = 0.0;
    float3 moment2 = 0.0;
    float3 fallback = current;
    [unroll]
    for (int i = 0; i < 9; ++i)
    {
        const int2 samplePx = clamp(px + kTemporalNeighbourOffsets[i], minPx, maxPx);
        const float3 color = i == 4 ? current : LoadCurrentColor(samplePx);
        const float3 colorYCoCg = RGBToYCoCg(color);
        moment1 += colorYCoCg;
        moment2 += colorYCoCg * colorYCoCg;
        if (all(kTemporalNeighbourOffsets[i] != 0))
        {
            fallback += color;
        }
    }
    // Reference no-history cross/diagonal filter only; valid pixels use the raw
    // centre sample, with no extra per-frame Gaussian reconstruction blur.
    fallback *= 0.2;

    // The 3x3 footprint is for colour stability; a per-surface consumer pairs with radius 0.
    const TemporalMotionSelection motion = SelectTemporalMotion(
        view, minPx, maxPx, surface, g_Depth, g_Velocity, 1u);
    TemporalHistoryValidationSettings historySettings;
    historySettings.HistoryResourcesValid =
        g_ResetColorHistory == 0 && g_TemporalAAHistoryValid != 0 && g_PreviousDepthValid != 0;
    historySettings.DepthRejectionBias = g_TemporalAADepthRejectionBias;
    historySettings.MotionRejectionPixels = g_TemporalAAMotionRejectionPixels;
    const TemporalHistoryValidation validation = ValidateTemporalHistory(
        view, minPx, maxPx, surface, motion, g_Depth, g_Velocity, g_PreviousDepth, historySettings);
    [branch]
    if (!validation.Valid)
    {
        return EncodeResult(fallback, 0.5);
    }

    const float4 rawHistory = SampleHistory(view, validation.HistoryViewUV, minPx, maxPx);
    const float3 mean = moment1 * (1.0 / 9.0);
    const float3 sigma = sqrt(max(moment2 * (1.0 / 9.0) - mean * mean, 0.0));
    const float motionConfidence = validation.MotionConfidence;
    const float gamma = lerp(g_TemporalAAMinVarianceGamma, g_TemporalAAMaxVarianceGamma,
                             motionConfidence * motionConfidence);
    const float3 history = ToPerceptual(rawHistory.rgb);
    const float3 clippedHistory = YCoCgToRGB(ClipHistoryColor(
        RGBToYCoCg(history), RGBToYCoCg(current), mean, sigma, gamma));
    const float stillness = 1.0 - smoothstep(0.0, kEdgeClipMotionLimit * kEdgeClipMotionLimit,
                                             validation.Motion.NeighbourhoodMotionSquared);
    const float clipRelaxation = kMaxEdgeClipRelaxation * validation.EdgeStrength * stillness;
    const float3 relaxedHistory = lerp(clippedHistory, history, clipRelaxation);
    const float weight = rawHistory.a * motionConfidence;
    const float nextWeight = saturate(rcp(2.0 - weight));
    return EncodeResult(lerp(current, relaxedHistory, weight), nextWeight);
}

struct VSOutput
{
    float4 position : SV_Position;
};

VSOutput VSMain(uint vertexId : SV_VertexID)
{
    const float2 uv = float2((vertexId << 1) & 2, vertexId & 2);
    VSOutput output;
    output.position = float4(uv * 2.0 - 1.0, 0.0, 1.0);
    return output;
}

float4 PSMain(VSOutput input) : SV_Target0
{
    return TemporalAA(int2(input.position.xy));
}
