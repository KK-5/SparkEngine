#include <Shaders/ViewBindings.hlsli>
#include <Shaders/Lib/DeferredShadingCommon.hlsli>
#include <Shaders/Material/MaterialTemplate.hlsli>
#include <Shaders/VertexFactory/LocalVertexFactory.hlsli>
#include <Shaders/Lib/Velocity.hlsli>
#include <Shaders/Lib/SpecularAA.hlsli>

struct ScopeParameters
{
    uint viewIndex;
};

#include <Shaders/ScopeBindings.hlsli>

// Deferred base pass. Geometry comes from the vertex factory and the surface from the material
// template; this file places the vertex and encodes the GBuffer. It depth-tests Equal against
// DepthPrePass's SceneDepth, so the position must be computed exactly as DepthOnly.hlsl does.

SamplerState g_MatSampler : register(s0, space2);

struct VSOutput
{
    precise float4 Position : SV_Position;
    VertexFactoryInterpolantsVSToPS Interpolants;
    float4 ClipPosition     : CLIP_POSITION;        // unjittered
    float4 PrevClipPosition : PREV_CLIP_POSITION;   // last frame, unjittered
    precise float3 WorldMotion : WORLD_MOTION;
    float2 ViewDepths       : VIEW_DEPTHS; // current/previous viewZ of the same model-space point
    nointerpolation uint MotionHistoryValid : MOTION_HISTORY_VALID;
};

struct PSOutput
{
    float4 sceneColor : SV_Target0;  // emissive; the lighting passes blend onto it
    float4 normal     : SV_Target1;  // GBufferNormal, see Lib/DeferredShadingCommon.hlsli
    float4 surface    : SV_Target2;  // GBufferSurface
    float4 baseColor  : SV_Target3;  // GBufferBaseColor
    float4 velocity   : SV_Target4;  // rg NDC motion, b viewZ delta, a validity; see Lib/Velocity.hlsli
    float4 worldMotion : SV_Target5; // xyz: current minus previous, w: valid
};

VSOutput VSMain(VertexFactoryInput input)
{
    VertexFactoryIntermediates intermediates = GetVertexFactoryIntermediates(input);

    precise float4 worldPosition = VertexFactoryGetWorldPosition(input, intermediates);
    MaterialVertexParameters vertexParameters = GetMaterialVertexParameters(input, intermediates, worldPosition.xyz);
    worldPosition.xyz += GetMaterialWorldPositionOffset(vertexParameters);

    // The offset takes no time yet, so evaluating it at last frame's position is the whole
    // of last frame's offset.
    precise float4 prevWorldPosition = VertexFactoryGetPreviousWorldPosition(input, intermediates);
    MaterialVertexParameters prevVertexParameters = GetMaterialVertexParameters(input, intermediates, prevWorldPosition.xyz);
    prevWorldPosition.xyz += GetMaterialWorldPositionOffset(prevVertexParameters);

    const ViewData view = GetView(g_Scope.viewIndex);

    VSOutput output;
    output.Position         = mul(view.viewProjection, worldPosition);
    output.Interpolants     = VertexFactoryGetInterpolantsVSToPS(input, intermediates);
    output.ClipPosition     = mul(view.viewProjectionNoAA, worldPosition);
    output.PrevClipPosition = mul(view.prevViewProjection, prevWorldPosition);
    // Interpolate the displacement of corresponding vertices, independent of the camera.
    output.WorldMotion = worldPosition.xyz - prevWorldPosition.xyz;
    output.ViewDepths = float2(mul(view.view, worldPosition).z, mul(view.prevView, prevWorldPosition).z);
    output.MotionHistoryValid = intermediates.Instance.MotionHistoryValid & view.temporalHistoryValid;
    return output;
}

PSOutput EncodeGBuffer(MaterialPixelParameters parameters, PixelMaterialInputs inputs)
{
    PSOutput output = (PSOutput)0;
    // normal.a is PerObjectGBufferData in UE; nothing produces it here yet.
    output.normal    = float4(EncodeNormal(parameters.WorldNormal), 0.0);
    output.surface   = float4(inputs.Metallic, inputs.Specular, inputs.Roughness,
                              EncodeShadingModel(SHADINGMODELID_DEFAULT_LIT, 0));
    output.baseColor = float4(inputs.BaseColor, inputs.AmbientOcclusion);
    output.sceneColor = float4(inputs.EmissiveColor * GetView(g_Scope.viewIndex).preExposure, 1.0);
    return output;
}

PSOutput PSMain(VSOutput input, bool isFrontFace : SV_IsFrontFace)
{
    // A single-sided surface's back is culled, so only a double-sided one reaches here back-facing.
    MaterialPixelParameters parameters = GetMaterialPixelParameters(input.Interpolants, input.Position, isFrontFace);

    PixelMaterialInputs inputs;
    CalcMaterialParameters(parameters, inputs, g_MatSampler);

    // Here, not in the lighting pass: the derivatives must span one surface, and neighbouring
    // GBuffer texels may belong to different objects. The filter works on alpha^2; the GBuffer
    // stores perceptual roughness, whose square is alpha.
    float roughnessA2 = inputs.Roughness * inputs.Roughness;
    roughnessA2 *= roughnessA2;
    inputs.Roughness = sqrt(sqrt(CalculateSpecularAA(parameters.WorldNormal, roughnessA2)));

    PSOutput output = EncodeGBuffer(parameters, inputs);
    output.velocity = CalcSurfaceVelocity(input.ClipPosition, input.PrevClipPosition,
        input.ViewDepths, input.MotionHistoryValid != 0u);
    const bool validMotion = input.MotionHistoryValid != 0u && all(isfinite(input.WorldMotion))
        && all(abs(input.WorldMotion) <= 65504.0);
    output.worldMotion = validMotion ? float4(input.WorldMotion, 1.0) : float4(0.0, 0.0, 0.0, 0.0);
    return output;
}
