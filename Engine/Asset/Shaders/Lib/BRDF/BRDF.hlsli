// Cook-Torrance BRDF library — pure surface response, no light and no bindings.
// Given the shading frame (N, V, L) and material params it returns an outgoing
// radiance factor; the caller scales by the light's incident radiance. Reusable by
// any pass that shades a surface (deferred lighting, forward, IBL reuses D/V/F).
#ifndef SPARK_LIB_BRDF_HLSLI
#define SPARK_LIB_BRDF_HLSLI

#include "Diffuse.hlsli"
#include "Distribution.hlsli"
#include "Schlick.hlsli"
#include "Visibility.hlsli"

// Cook-Torrance BRDF for one light. L points toward the light; returns the outgoing
// diffuse and specular factors, each including NoL, to be scaled by the light's radiance.
// Precondition: perceptualRoughness must be clamped to >= 0.045 by the caller (matches
// Filament — the material stage clamps, the BRDF assumes valid input). Below that the
// visibility term's 0.5 / (GGXV + GGXL) can divide by zero at grazing angles.
struct BRDFResult
{
    float3 Diffuse;
    float3 Specular;
};

// Both components include NoL. Keeping them separate lets lighting signals be denoised
// independently without changing the BRDF used by the reference integrator.
BRDFResult EvaluateBRDF(float3 N, float3 V, float3 L, float3 diffuseColor, float3 F0, float perceptualRoughness)
{
    float3 H = normalize(V + L);
    float NoV = max(abs(dot(N, V)), 1e-4);   // floor to avoid division by zero
    float NoL = saturate(dot(N, L));
    float NoH = saturate(dot(N, H));
    float LoH = saturate(dot(L, H));

    float roughness = perceptualRoughness * perceptualRoughness;

    float D = D_GGX(NoH, roughness);
    float3 F = F_Schlick(LoH, F0);
    float Vis = V_SmithGGXCorrelated(NoV, NoL, roughness);

    // specular BRDF
    float3 Fr = (D * Vis) * F;

    // Keep the base of Burley's Schlick pow() non-negative if the dot product rounds above 1.
    float3 Fd = diffuseColor * Fd_Burley(min(NoV, 1.0), NoL, LoH, roughness);

    BRDFResult result;
    result.Diffuse = Fd * NoL;
    result.Specular = Fr * NoL;
    return result;
}

#endif // SPARK_LIB_BRDF_HLSLI
