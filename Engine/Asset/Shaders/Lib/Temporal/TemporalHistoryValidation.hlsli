// Previous-frame surface validation shared by the temporal consumers: the footprint's motion
// representative, the current/history 2x2 depth envelope, and the previous-frame coordinates
// the envelope validated. Consumers own their textures, history resources and signal policy.
//
// Reference behaviour is TAA's (Document/TODO_TemporalHistoryValidationPlan.md, 7.8). Radius 0
// keeps the pixel's own motion, which a per-surface consumer needs to pair its own records.
#ifndef SPARK_LIB_TEMPORAL_HISTORY_VALIDATION_HLSLI
#define SPARK_LIB_TEMPORAL_HISTORY_VALIDATION_HLSLI

#include <Shaders/Lib/Temporal/TemporalReprojection.hlsli>
#include <Shaders/Lib/DeferredShadingCommon.hlsli>
#include <Shaders/Lib/Sample/MurmurHash3.hlsli>

// 3x3 footprint; index 4 is the centre.
static const int2 kTemporalNeighbourOffsets[9] = {
    int2(-1, -1), int2(0, -1), int2(1, -1),
    int2(-1,  0), int2(0,  0), int2(1,  0),
    int2(-1,  1), int2(0,  1), int2(1,  1),
};

// A relative depth span this wide across the footprint is a silhouette.
static const float kTemporalEdgeStrengthStart = 0.02;
static const float kTemporalEdgeStrengthEnd   = 0.10;

struct TemporalSurface
{
    int2   Pixel;
    float  DeviceZ;  //!< Reversed-Z raster depth; 0 is the sky/background.
    float4 Velocity; //!< Resolved RGBA: RG NDC motion, B depth motion, A depth-motion valid.
};

struct TemporalMotionSelection
{
    TemporalSurface Surface;                    //!< The pixel the motion came from.
    bool            CentreMotionValid;
    float           LongestMotionSquared;       //!< pixels^2
    float           NeighbourhoodMotionSquared; //!< pixels^2
};

struct TemporalHistoryValidationSettings
{
    //! The consumer's BindValid flags and explicit resets.
    bool HistoryResourcesValid;
    //! Fraction of the previous far viewZ, not a world unit (see 7.6).
    float DepthRejectionBias;
    //! Pixels per frame at 1080p. Zero disables motion rejection.
    float MotionRejectionPixels;
};

struct TemporalHistoryValidation
{
    bool   Valid;
    float2 HistoryViewUV;        //!< Previous unjittered view UV of the output grid.
    float2 PreviousRasterViewUV; //!< Where that frame's per-pixel records were written.
    float  EdgeStrength;         //!< 0..1 relative depth span across a silhouette.
    float  MotionConfidence;     //!< 1 when motion rejection is off.
    TemporalMotionSelection Motion;
};

TemporalSurface LoadTemporalSurface(Texture2D<float> depth, Texture2D<float4> velocity, int2 pixel)
{
    TemporalSurface surface;
    surface.Pixel = pixel;
    surface.DeviceZ = depth.Load(int3(pixel, 0));
    surface.Velocity = velocity.Load(int3(pixel, 0));
    return surface;
}

bool IsTemporalSurfaceMotionValid(TemporalSurface surface)
{
    // GBuffer/VelocityResolve provide valid depth and finite depth motion. Read their
    // invalid-motion sentinel and A flag instead of revalidating the data.
    return IsTemporalMotionValid(surface.Velocity.xy)
        && (surface.DeviceZ == 0.0 || surface.Velocity.w > 0.5);
}

float TemporalExpectedPreviousViewZ(ViewData view, TemporalSurface surface, float previousFarViewZ)
{
    // Sky carries rotation-only RG, with no finite depth motion in B/A.
    return surface.DeviceZ == 0.0
        ? previousFarViewZ
        : ConvertFromDeviceZ(view, surface.DeviceZ) + surface.Velocity.z;
}

//! The longest-motion pixel of the footprint. radius 0 keeps the centre's own motion.
TemporalMotionSelection SelectTemporalMotion(ViewData view, int2 minPx, int2 maxPx,
    TemporalSurface center, Texture2D<float> depth, Texture2D<float4> velocity, uint radius)
{
    TemporalMotionSelection selection;
    selection.Surface = center;
    const bool centerMotionValid = IsTemporalSurfaceMotionValid(center);
    selection.CentreMotionValid = centerMotionValid;
    const float2 centerMotionPixels = TemporalNDCToUVDelta(center.Velocity.xy) * view.viewSizeAndInvSize.xy;
    selection.LongestMotionSquared = centerMotionValid ? dot(centerMotionPixels, centerMotionPixels) : 0.0;
    selection.NeighbourhoodMotionSquared = selection.LongestMotionSquared;

    // A centre without usable motion cannot borrow a neighbour's.
    [branch]
    if (radius == 0u || !centerMotionValid)
    {
        return selection;
    }

    [unroll]
    for (int i = 0; i < 9; ++i)
    {
        if (i == 4)
        {
            continue;
        }
        const int2 samplePx = clamp(center.Pixel + kTemporalNeighbourOffsets[i], minPx, maxPx);
        const TemporalSurface candidate = LoadTemporalSurface(depth, velocity, samplePx);
        if (!IsTemporalSurfaceMotionValid(candidate))
        {
            continue;
        }
        const float2 motionPixels = TemporalNDCToUVDelta(candidate.Velocity.xy) * view.viewSizeAndInvSize.xy;
        const float motionSquared = dot(motionPixels, motionPixels);
        // Motion on either side of the edge should reduce relaxation.
        selection.NeighbourhoodMotionSquared = max(selection.NeighbourhoodMotionSquared, motionSquared);
        // Sky and finite geometry never take each other's motion.
        if ((candidate.DeviceZ == 0.0) == (center.DeviceZ == 0.0) && motionSquared > selection.LongestMotionSquared)
        {
            selection.Surface = candidate;
            selection.LongestMotionSquared = motionSquared;
        }
    }
    return selection;
}

//! Intel's nearest-current / farthest-previous depth envelope, adapted to our B depth motion.
//! Each current sample predicts its own previous Z before taking the minimum. Both 2x2
//! footprints follow the unjittered output/history grid, comparing local coverage rather
//! than the jittered centre's surface identity.
bool ValidateTemporalDepthEnvelope(ViewData view, int2 minPx, int2 maxPx, TemporalSurface center,
    float2 previousRasterViewUV, float depthRejectionBias,
    Texture2D<float> currentDepth, Texture2D<float4> currentVelocity, Texture2D<float> previousDepth,
    out float edgeStrength)
{
    edgeStrength = 0.0;
    const float2 outputUV = TemporalBufferPixelToViewUV(view, float2(center.Pixel) + 0.5);
    const float2 currentDepthUV = outputUV + TemporalNDCToUVDelta(view.temporalAAJitter.xy);
    if (!IsTemporalViewUVValid(previousRasterViewUV))
    {
        return false;
    }

    // MiniEngine's bias is in viewZ / farZ. The main view has a finite far clip.
    // Sky uses this same far depth instead of a separate point-validity test.
    const float previousFarViewZ = ConvertFromDeviceZ(view.prevInvDeviceZToViewZ, 0.0);
    const float2 currentPosition = view.viewRectMin.xy + currentDepthUV * view.viewSizeAndInvSize.xy;
    const int2 currentBasePx = int2(floor(currentPosition - 0.5));

    // The centre is always inside this 2x2 footprint for our +/- half-pixel jitter, and the
    // caller has checked its motion validity. It supplies the initial candidate; invalid
    // neighbours cannot contribute depth motion.
    float nearestViewZ = TemporalExpectedPreviousViewZ(view, center, previousFarViewZ);
    float farthestPredictedViewZ = nearestViewZ;
    float nearestDepthError = center.DeviceZ == 0.0 ? 0.0 : VelocityDepthQuantizationError(center.Velocity.z);
    [unroll]
    for (int y = 0; y < 2; ++y)
    {
        [unroll]
        for (int x = 0; x < 2; ++x)
        {
            const int2 samplePx = clamp(currentBasePx + int2(x, y), minPx, maxPx);
            if (any(samplePx != center.Pixel))
            {
                const TemporalSurface candidate = LoadTemporalSurface(currentDepth, currentVelocity, samplePx);
                if (IsTemporalSurfaceMotionValid(candidate))
                {
                    const float expectedViewZ = TemporalExpectedPreviousViewZ(view, candidate, previousFarViewZ);
                    farthestPredictedViewZ = max(farthestPredictedViewZ, expectedViewZ);
                    if (expectedViewZ < nearestViewZ)
                    {
                        nearestViewZ = expectedViewZ;
                        nearestDepthError = candidate.DeviceZ == 0.0
                            ? 0.0 : VelocityDepthQuantizationError(candidate.Velocity.z);
                    }
                }
            }
        }
    }

    const float2 previousPosition = view.viewRectMin.xy + previousRasterViewUV * view.viewSizeAndInvSize.xy;
    const int2 previousBasePx = int2(floor(previousPosition - 0.5));
    float nearestHistoryViewZ = previousFarViewZ;
    float farthestViewZ = 0.0;
    [unroll]
    for (int y = 0; y < 2; ++y)
    {
        [unroll]
        for (int x = 0; x < 2; ++x)
        {
            // Match the reference clamp sampler within this view's rectangle.
            const int2 samplePx = clamp(previousBasePx + int2(x, y), minPx, maxPx);
            const float previousDeviceZ = previousDepth.Load(int3(samplePx, 0));
            // Reversed device Z=0 maps to the finite far clip and participates in the
            // envelope, matching the reference normalized depth buffer.
            const float previousViewZ = ConvertFromDeviceZ(view.prevInvDeviceZToViewZ, previousDeviceZ);
            nearestHistoryViewZ = min(nearestHistoryViewZ, previousViewZ);
            farthestViewZ = max(farthestViewZ, previousViewZ);
        }
    }

    const float bias = depthRejectionBias * previousFarViewZ + nearestDepthError;

    // The edge can be missing from either footprint in one jitter phase.
    // Measure the relative depth span on both frames to keep it detectable.
    // The predicted depth can round to zero when a large FP16 B cancels viewZ.
    const float currentSpan = farthestPredictedViewZ > 0.0
        ? (farthestPredictedViewZ - nearestViewZ) / farthestPredictedViewZ : 0.0;
    const float historySpan = 1.0 - nearestHistoryViewZ / farthestViewZ;
    edgeStrength = smoothstep(kTemporalEdgeStrengthStart, kTemporalEdgeStrengthEnd, max(currentSpan, historySpan));
    return nearestViewZ <= farthestViewZ + bias;
}

TemporalHistoryValidation ValidateTemporalHistory(ViewData view, int2 minPx, int2 maxPx,
    TemporalSurface center, TemporalMotionSelection motion,
    Texture2D<float> currentDepth, Texture2D<float4> currentVelocity, Texture2D<float> previousDepth,
    TemporalHistoryValidationSettings settings)
{
    TemporalHistoryValidation result;
    result.Valid = false;
    result.HistoryViewUV = 0.0;
    result.PreviousRasterViewUV = 0.0;
    result.EdgeStrength = 0.0;
    result.Motion = motion;

    // Ungjittered for the colour and lighting histories; the previous jitter is where that
    // frame's per-pixel records were written.
    const float2 outputViewUV = TemporalBufferPixelToViewUV(view, float2(center.Pixel) + 0.5);
    result.HistoryViewUV = ReprojectTemporalHistoryUV(outputViewUV, motion.Surface.Velocity.xy);
    result.PreviousRasterViewUV = result.HistoryViewUV + TemporalNDCToUVDelta(view.temporalAAJitter.zw);

    if (!(settings.MotionRejectionPixels > 0.0))
    {
        result.MotionConfidence = 1.0;
    }
    else
    {
        const float motionLimit = settings.MotionRejectionPixels * (view.viewSizeAndInvSize.y / 1080.0);
        result.MotionConfidence = saturate(1.0 - sqrt(motion.LongestMotionSquared) / motionLimit);
    }

    result.Valid = settings.HistoryResourcesValid
        && view.temporalHistoryValid != 0
        && motion.CentreMotionValid
        && result.MotionConfidence > 0.0
        && IsTemporalViewUVValid(result.HistoryViewUV);

    [branch]
    if (!result.Valid)
    {
        return result;
    }
    result.Valid = ValidateTemporalDepthEnvelope(view, minPx, maxPx, center, result.PreviousRasterViewUV,
        settings.DepthRejectionBias, currentDepth, currentVelocity, previousDepth, result.EdgeStrength);
    return result;
}

// Single-source search for resampling. Pixel is absolute and remains valid for a fallback,
// which may supply a reservoir but cannot establish a correspondence for temporal gradients.
struct TemporalSurfaceMatch
{
    int2 Pixel;
    bool Fallback;
};

struct TemporalSurfaceSearchSettings
{
    float NormalThreshold;
    float DepthThreshold;
    bool EnablePermutation;
    bool EnableFallback;
};

bool IsTemporalSurfaceSimilar(float3 normal, float3 candidateNormal, float expectedZ, float candidateZ,
    TemporalSurfaceSearchSettings settings)
{
    const float depthTolerance = settings.DepthThreshold * max(expectedZ, candidateZ);
    return dot(normal, candidateNormal) >= settings.NormalThreshold
        && (settings.DepthThreshold <= 0.0 || abs(expectedZ - candidateZ) <= depthTolerance);
}

// Spark's G-buffer has no curvature-adjusted roughness. Avoid permuting thin features and
// silhouettes when the current pixel's immediate neighbors disagree in depth or normal.
bool CanPermuteTemporalHistory(ViewData view, TemporalSurface center, float3 normal,
    Texture2D<float> depthTexture, Texture2D<float4> normalTexture, TemporalSurfaceSearchSettings settings)
{
    int2 minPx, maxPx;
    TemporalViewPixelBounds(view, minPx, maxPx);
    const float viewZ = ConvertFromDeviceZ(view, center.DeviceZ);
    [unroll]
    for (int i = 1; i < 9; i += 2)
    {
        const int2 pixel = clamp(center.Pixel + kTemporalNeighbourOffsets[i], minPx, maxPx);
        const float depth = depthTexture.Load(int3(pixel, 0));
        const float3 neighborNormal = normalize(DecodeNormal(normalTexture.Load(int3(pixel, 0)).xyz));
        if (depth <= 0.0 || !IsTemporalSurfaceSimilar(normal, neighborNormal, viewZ,
            ConvertFromDeviceZ(view, depth), settings))
        {
            return false;
        }
    }
    return true;
}

// One common translation per frame keeps the 4x4 reflection a permutation.
int2 PermuteTemporalPixel(int2 pixel, uint frameRandom)
{
    const int2 phase = int2(frameRandom & 3u, (frameRandom >> 2u) & 3u);
    return ((pixel + phase) ^ int2(3, 3)) - phase;
}

float2 TemporalSearchRandom(uint seed, uint attempt)
{
    return float2(MurmurHash3Random(seed, 2u * attempt), MurmurHash3Random(seed, 2u * attempt + 1u));
}

TemporalSurfaceMatch FindTemporalSurface(ViewData view, TemporalSurface center, float3 normal,
    Texture2D<float> previousDepth, Texture2D<float4> previousNormal, Texture2D<float4> previousSurface,
    uint shadingModel, TemporalSurfaceSearchSettings settings, uint frameRandom, uint pixelSeed)
{
    TemporalSurfaceMatch result;
    result.Pixel = int2(-1, -1);
    result.Fallback = false;
    if (view.temporalHistoryValid == 0 || center.DeviceZ <= 0.0 || !IsTemporalSurfaceMotionValid(center))
    {
        return result;
    }

    const float expectedZ = TemporalExpectedPreviousViewZ(view, center, 0.0);
    if (!(expectedZ > 0.0) || !isfinite(expectedZ))
    {
        return result;
    }

    int2 minPx, maxPx;
    TemporalViewPixelBounds(view, minPx, maxPx);
    // Same motion and jitter as ReprojectTemporalDepthUV. Round the displacement alone
    // so a half-pixel shift cannot collapse adjacent pixels before permutation.
    const float2 deltaNDC = view.temporalAAJitter.zw - view.temporalAAJitter.xy - center.Velocity.xy;
    float2 pixelOffset = TemporalNDCToUVDelta(deltaNDC) * view.viewSizeAndInvSize.xy;
    if (!settings.EnablePermutation)
    {
        pixelOffset += TemporalSearchRandom(pixelSeed, 0u) - 0.5;
    }
    const int2 basePixel = (center.Pixel - minPx) + int2(round(pixelOffset));
    const uint regularAttempts = 9u;
    const uint attempts = regularAttempts + (settings.EnableFallback ? 1u : 0u);
    [loop]
    for (uint i = 0u; i < attempts; ++i)
    {
        const bool fallback = i == regularAttempts;
        int2 localPixel = basePixel;
        if (fallback)
        {
            localPixel = PermuteTemporalPixel(center.Pixel - minPx, frameRandom);
        }
        else if (i == 0u)
        {
            if (settings.EnablePermutation)
            {
                localPixel = PermuteTemporalPixel(basePixel, frameRandom);
            }
        }
        else
        {
            // RTXDI's full-resolution offsets truncate towards zero and favor the center.
            localPixel += int2((TemporalSearchRandom(pixelSeed, i) - 0.5) * 4.0);
        }

        const int2 pixel = minPx + localPixel;
        if (any(pixel < minPx) || any(pixel > maxPx))
        {
            continue;
        }
        const float deviceZ = previousDepth.Load(int3(pixel, 0));
        uint model, mask;
        DecodeShadingModel(previousSurface.Load(int3(pixel, 0)).a, model, mask);
        if (deviceZ <= 0.0 || model != shadingModel)
        {
            continue;
        }
        if (!fallback)
        {
            const float candidateZ = ConvertFromDeviceZ(view.prevInvDeviceZToViewZ, deviceZ);
            const float3 candidateNormal = normalize(DecodeNormal(previousNormal.Load(int3(pixel, 0)).xyz));
            if (!IsTemporalSurfaceSimilar(normal, candidateNormal, expectedZ, candidateZ, settings))
            {
                continue;
            }
        }

        result.Pixel = pixel;
        result.Fallback = fallback;
        break;
    }
    return result;
}

#endif // SPARK_LIB_TEMPORAL_HISTORY_VALIDATION_HLSLI
