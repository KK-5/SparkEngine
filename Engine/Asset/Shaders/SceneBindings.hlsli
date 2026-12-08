// Per-scene shader inputs (the "SceneBindings" group), reserved at register space0 —
// the lowest-frequency, most-global tier (one value per frame, shared across all views
// and passes). Shared engine header — any shader that needs scene lights does:
//     #include <Shaders/SceneBindings.hlsli>
// and the engine fills g_Lights / g_LightSlotCount via SceneBindingSystem.
//
// The spaces of all binding tiers are listed in Render/Binding/BindingSpaces.h.
#ifndef SPARK_SCENE_BINDINGS_HLSL
#define SPARK_SCENE_BINDINGS_HLSL

#include "LightData.hlsli"
#include <Shaders/Lib/Sample/ReGIRParameters.hlsli>
#include <Shaders/Lib/Shadow/ShadowViewData.hlsli>

// The group's layout in SharedGroupLayouts.cpp must match these declarations.
StructuredBuffer<LightRecord> g_Lights : register(t0, space0);

// Indexed by a shadow map: LightData::shadowIndex plus a cube face. A shadow map nobody holds
// reads as unshadowed, but never read one without checking shadowIndex >= 0 first.
StructuredBuffer<ShadowViewData> g_ShadowViews : register(t4, space0);

// Indexed by a view's g_Views row: the shadow map a shadow view renders into. ShadowDepth.hlsl
// reads it to pick its layer; rows of other views hold nothing meaningful.
StructuredBuffer<uint> g_ViewShadowMaps : register(t7, space0);

// This frame's world-space Onion layout and center.
StructuredBuffer<ReGIRParameters> g_ReGIRParams : register(t8, space0);

// One original g_Lights slot per active local light, including emissive meshes.
StructuredBuffer<uint> g_ActiveLocalLightSlots : register(t9, space0);

// One original g_Lights slot per active directional light.
StructuredBuffer<uint> g_DirectionalLightSlots : register(t10, space0);

// The active skybox's baked environment. g_PrefilteredCube's mips are a ROUGHNESS axis
// (mip n == roughness n/(mipCount-1)), not a detail chain — always sample it with an
// explicit LOD.
TextureCube  g_IrradianceCube  : register(t1, space0);
TextureCube  g_PrefilteredCube : register(t2, space0);

// Pre-integrated split-sum BRDF (DFG) table, baked offline by SandBox BRDFLutGen.
// uv = (NoV, perceptualRoughness), .rg = (scale, bias) applied to F0. Scene-independent,
// but it shares this group because it is bound once and read by every shading path.
Texture2D    g_BRDFLut         : register(t3, space0);

// Linearly Transformed Cosines tables for rect lights, imported by SandBox LTCLutGen.
// uv = (perceptualRoughness, sqrt(1 - NoV)); g_LTC1 is the inverse matrix, g_LTC2.xy the
// amplitude and its Fresnel part. Not part of the environment: gated on HasAreaLightLut,
// never on HasEnvironmentIBL.
Texture2D    g_LTC1            : register(t5, space0);
Texture2D    g_LTC2            : register(t6, space0);

// Linear clamp. Named for its first user; every table in this group is read through it.
SamplerState g_IBLSampler      : register(s0, space0);

cbuffer SceneConstants : register(b0, space0)
{
    uint  g_LightSlotCount;           // exclusive upper bound of current slots, including holes
    uint  g_IBLPrefilteredMipCount;   // 0 == no environment bound; see HasEnvironmentIBL
    float g_EnvIntensity;             // SkyboxComponent::m_intensity, or 1 with no skybox
    float g_ShadowMapTexelSize;       // 1 / a shadow map layer's width; the PCF step in UV

    // Engine clock (Core FrameTime), also mirrored into ViewBindings for shaders that bind
    // only the per-view group. Both copies come from the same source and always agree; the
    // g_Scene prefix is only here because cbuffer members share one global namespace, so a
    // shader including both headers would otherwise see a redefinition.
    uint  g_SceneFrameNumber;
    float g_SceneGameTime;            // seconds; stops under pause, stretches under time scale
    float g_ScenePrevGameTime;
    float g_SceneDeltaTime;           // game time step

    uint  g_AreaLightLutReady;        // 0 == g_LTC1 / g_LTC2 unbound; see HasAreaLightLut
    uint  g_ActiveLocalLightCount;   // 0 == empty, shader must not read the list
    uint  g_DirectionalLightCount;   // 0 == empty, shader must not read the list
};

// A slot from a current or immediately previous light sample remains addressable.
// LIGHT_TYPE_INVALID means that light is absent on the requested side.
LightData GetLightBySlot(uint slot, bool previousFrame)
{
    if (previousFrame)
    {
        return g_Lights[slot].previous;
    }
    return g_Lights[slot].current;
}

LightData GetLight(uint slot)
{
    return GetLightBySlot(slot, false);
}

ShadowViewData GetShadowView(int i)
{
    return g_ShadowViews[i];
}

//! EVERY read of the two cubes must be gated on this: they share one descriptor table with
//! g_Lights, so when lights are bound and the environment is not, their slots hold stale
//! descriptors rather than nothing.
bool HasEnvironmentIBL()
{
    return g_IBLPrefilteredMipCount > 0;
}

//! The irradiance a surface takes without an environment (no skybox, or its bake still
//! uploading), times its base colour.
static const float3 g_Ambient = float3(0.03, 0.03, 0.03);

//! The same rule for g_LTC1 / g_LTC2, on a gate of their own: a scene with no skybox still
//! has rect lights.
bool HasAreaLightLut()
{
    return g_AreaLightLutReady != 0;
}

//! Mip to sample g_PrefilteredCube at for a given roughness. The ladder is deliberately
//! non-uniform (levels bunch up at low roughness), so this is NOT
//! perceptualRoughness * (mipCount - 1).
//!
//! MUST remain the exact inverse of EnvironmentBaker::LodToRoughness (C++). Those are two
//! independent copies in two languages; if they drift apart nothing fails -- every
//! reflection simply comes out uniformly too sharp or too blurred.
float RoughnessToLod(float perceptualRoughness, uint mipCount)
{
    float t = 1.0 - perceptualRoughness;
    return float(mipCount - 1) * (1.0 - t * t);
}

#endif // SPARK_SCENE_BINDINGS_HLSL
