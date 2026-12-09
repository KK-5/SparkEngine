#pragma once

#include <cstddef>
#include <cstdint>

#include <EASTL/array.h>
#include <Math/Vector3.h>

namespace Spark::Render
{
    inline constexpr uint32_t MaxReGIRLayerGroups = 8;
    inline constexpr uint32_t MaxReGIRRings = 52;

    //! The staging buffer containing this frame's ReGIR parameters.
    struct ReGIRParameterBufferTag {};

    //! CPU-side dispatch count on the tagged parameter buffer.
    struct ReGIRCellCount
    {
        uint32_t m_count = 0;
    };

    struct ReGIROnionLayerGroup
    {
        float    m_innerRadius;
        float    m_outerRadius;
        float    m_invLogRadiusScale;
        uint32_t m_shellCount;

        float    m_invElevationStep;
        uint32_t m_cellsPerShell;
        uint32_t m_firstRing;
        uint32_t m_ringCount;

        float    m_elevationStep;
        float    m_radiusScale;
        uint32_t m_firstCell;
        uint32_t m_padding;
    };

    struct ReGIROnionRing
    {
        float    m_azimuthStep;
        float    m_invAzimuthStep;
        uint32_t m_cellOffset;
        uint32_t m_cellCount;
    };

    // Matches Shaders/Lib/Sample/ReGIRParameters.hlsli.
    struct ReGIRParameters
    {
        Math::Vector3 m_center{0.0f, 0.0f, 0.0f};
        float         m_baseRadius = 0.0f;

        uint32_t m_layerGroupCount = 0;
        uint32_t m_cellCount = 0;
        float    m_jitterCubicRootFactor = 0.0f;
        float    m_jitterLinearFactor = 0.0f;

        eastl::array<ReGIROnionLayerGroup, MaxReGIRLayerGroups> m_layerGroups{};
        eastl::array<ReGIROnionRing, MaxReGIRRings> m_rings{};
    };

    static_assert(sizeof(ReGIROnionLayerGroup) == 48);
    static_assert(sizeof(ReGIROnionRing) == 16);
    static_assert(offsetof(ReGIRParameters, m_baseRadius) == 12
        && offsetof(ReGIRParameters, m_jitterCubicRootFactor) == 24
        && offsetof(ReGIRParameters, m_jitterLinearFactor) == 28
        && offsetof(ReGIRParameters, m_layerGroups) == 32
        && offsetof(ReGIRParameters, m_rings) == 416
        && sizeof(ReGIRParameters) == 1248);
}
