// Pick.hlsl — one ray against this frame's TLAS, for a click in the editor viewport.
//
// The ray arrives as root constants, already built by the caller (see PickRequest), so a
// CPU-side query and this trace use the same one. Nothing here reads a view or a GBuffer.

#include <Shaders/Lib/RayTracing/RayTracing.hlsli>

struct ScopeParameters
{
    // float4, not float3: a root constant may only hold 32-bit scalars and 2- or 4-component
    // vectors, which are laid out the same on every backend.
    float4 origin;        // xyz: where the ray starts
    float4 direction;     // xyz: normalized
    float  maxDistance;
};

#include <Shaders/ScopeBindings.hlsli>

//! The picked instance's g_Instances slot, or ~0 when the ray hit nothing.
RWStructuredBuffer<uint> g_PickResult : register(u0, space2);

[numthreads(1, 1, 1)]
void CSMain()
{
    RayDesc ray;
    ray.Origin    = g_Scope.origin.xyz;
    ray.Direction = g_Scope.direction.xyz;
    ray.TMin      = 0.0;
    ray.TMax      = g_Scope.maxDistance;

    // The shared trace is opaque on purpose: alpha-tested and translucent surfaces are hit as
    // solid, which is what "the thing under the cursor" means for picking.
    RayTracingHit hit;
    g_PickResult[0] = TraceClosestOpaqueTriangle(ray, 0xFF, hit) ? hit.InstanceIndex : 0xFFFFFFFFu;
}
