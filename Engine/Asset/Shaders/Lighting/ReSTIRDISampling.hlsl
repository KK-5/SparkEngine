// ReSTIR DI light sampling, one initial reservoir per G-buffer pixel for temporal reuse.
// Every pixel in the view writes a record, including surfaces without a selected light.
// Section 3.2 of Document/ReSTIR_DI_RIS.md.
#include <Shaders/ViewBindings.hlsli>
#include "DirectLightingCommon.hlsli"

struct ScopeParameters
{
    uint viewIndex;
    uint lightingReady;
    uint reGIRSlotsPerCell;
};
#include <Shaders/ScopeBindings.hlsli>

Texture2D         g_GBufferNormal             : register(t0, space2);
Texture2D         g_GBufferSurface            : register(t1, space2);
Texture2D         g_GBufferBaseColor          : register(t2, space2);
Texture2D         g_Depth                     : register(t3, space2);
Texture2D         g_GBufferGeometricNormal    : register(t4, space2);
Texture2D<float4> g_GBufferShadowOriginOffset : register(t5, space2);
StructuredBuffer<ReGIRLightSlot> g_ReGIRLightSlots : register(t6, space2);
SamplerState      g_MaterialSampler           : register(s0, space2);

RWTexture2D<uint4> g_ReservoirSample          : register(u0, space2);
RWTexture2D<uint4> g_ReservoirWeights         : register(u1, space2);

[numthreads(8, 8, 1)]
void CSMain(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    const ViewData view = GetView(g_Scope.viewIndex);
    // The dispatch is rounded up to whole thread groups and covers the render target, not
    // the view rect: only pixels the view draws into own a record.
    const int2 viewMin = int2(view.viewRectMin.xy);
    const int2 viewMax = viewMin + int2(view.viewSizeAndInvSize.xy);
    const int2 pixel = int2(dispatchThreadId.xy);
    if (any(pixel < viewMin) || any(pixel >= viewMax))
    {
        return;
    }

    ReSTIRDIReservoir reservoir = EmptyReSTIRDIReservoir();
    const GBufferData gbuffer = GetGBufferData(
        g_GBufferNormal, g_GBufferSurface, g_GBufferBaseColor, g_Depth, pixel);
    if (gbuffer.Depth > 0.0 && gbuffer.ShadingModelID == SHADINGMODELID_DEFAULT_LIT
        && g_Scope.lightingReady != 0u)
    {
        const float3 worldPosition = SvPositionToWorld(view,
            float4(float2(pixel) + 0.5, gbuffer.Depth, 1.0));
        const float3 eye = mul(view.invView, float4(0.0, 0.0, 0.0, 1.0)).xyz;
        const DirectLightingSurface surface = MakeDirectLightingSurface(gbuffer, worldPosition,
            DecodeNormal(g_GBufferGeometricNormal.Load(int3(pixel, 0)).xyz),
            g_GBufferShadowOriginOffset.Load(int3(pixel, 0)).xyz, eye);
        const RayTracingLightingSettings settings = MakeDirectLightingSettings(worldPosition);

        // The same pixel seed and Sobol sequence the single-pass version used, so a frame
        // that still runs both paths samples identical candidates.
        SobolSampleSequence sequence;
        sequence.FrameNumber = view.frameNumber;
        sequence.Seed = MakeSobolBurleyPixelSeed(uint2(pixel - viewMin), g_Scope.viewIndex);

        const WeightedDirectLightSample selected = SampleReSTIRDI(surface, settings,
            g_ReGIRLightSlots, g_Scope.reGIRSlotsPerCell, g_MaterialSampler, sequence);
        reservoir = MakeReservoirFromSelected(selected);
        if (IsValidReSTIRDIReservoir(reservoir))
        {
            // The BRDF ray already hit this emitter at the current receiver.
            bool visible = selected.FoundByBrdf;
            if (!visible)
            {
                LightSample light;
                if (ReconstructReservoirLight(surface, reservoir, g_MaterialSampler, light))
                {
                    visible = TestDirectLightVisibility(g_RayTracingScene, surface, light, settings, false);
                }
            }
            if (visible)
            {
                reservoir.visibility = kReSTIRDIReservoirVisibleBit;
            }
            else
            {
                // This zero estimate still participates in temporal normalization.
                reservoir = EmptyReSTIRDIReservoir(reservoir.M);
            }
        }
    }

    StoreReSTIRDIReservoir(g_ReservoirSample, g_ReservoirWeights, pixel, reservoir);
}
