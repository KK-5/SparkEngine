// Geometry-only shading helpers. No bindings or material evaluation, so raster,
// ray-hit and visibility-buffer callers can share the same calculations.
#ifndef SPARK_LIB_GEOMETRY_SHADING_HLSLI
#define SPARK_LIB_GEOMETRY_SHADING_HLSLI

// Pass derivatives of the primitive's interpolated world position, not samples
// from a depth texture: neighbouring depth texels can belong to other surfaces.
float3 ComputeGeometricNormal(float3 positionDdx, float3 positionDdy,
                              float3 fallbackNormal, float3 outgoingDirection)
{
    float3 normal = cross(positionDdx, positionDdy);
    const float lengthSquared = dot(normal, normal);
    normal = lengthSquared > 0.0 ? normal * rsqrt(lengthSquared) : fallbackNormal;
    return dot(normal, outgoingDirection) < 0.0 ? -normal : normal;
}

#endif // SPARK_LIB_GEOMETRY_SHADING_HLSLI
