#include "ReGIRSystem.h"

#include <math.h>
#include <string.h>

#include <EASTL/algorithm.h>
#include <EASTL/sort.h>
#include <Math/MathUtils.h>

#include <View/MainView.h>
#include <View/View.h>

namespace Spark::Render
{
    namespace
    {
        // RTXDI Onion defaults. The UI size in RTXDI is a diameter.
        constexpr float Pi = 3.14159265359f;
        constexpr float BaseRadius = 0.5f;
        constexpr uint32_t DetailLayers = 5;
        constexpr uint32_t CoverageLayers = 10;

        void FitOnionJitterCurve(ReGIRParameters& parameters)
        {
            // Fit the RTXDI curve in units of the central cell radius.
            eastl::array<float, DetailLayers - 1> cubicRootFactors{};
            for (uint32_t groupIndex = 0; groupIndex < DetailLayers; ++groupIndex)
            {
                const auto& group = parameters.m_layerGroups[groupIndex];
                const float innerRadius = group.m_innerRadius / parameters.m_baseRadius;
                const float outerRadius = innerRadius * group.m_radiusScale;
                const float middleRadius = 0.5f * (innerRadius + outerRadius);
                const float halfElevationStep = 0.5f * group.m_elevationStep;

                float maxCellRadius = 0.0f;
                for (uint32_t latitude = 0; latitude < group.m_ringCount; ++latitude)
                {
                    const float elevation = static_cast<float>(latitude) * group.m_elevationStep;
                    const float cornerElevation = latitude == 0 ? halfElevationStep : elevation - halfElevationStep;
                    // The jitter fit measures a full azimuth step.
                    const float cornerAzimuth = parameters.m_rings[group.m_firstRing + latitude].m_azimuthStep;
                    const float cornerHorizontal = outerRadius * Math::Cos(cornerElevation);
                    const Math::Vector3 center(middleRadius * Math::Cos(elevation),
                        middleRadius * Math::Sin(elevation), 0.0f);
                    const Math::Vector3 corner(cornerHorizontal * Math::Cos(cornerAzimuth),
                        outerRadius * Math::Sin(cornerElevation), cornerHorizontal * Math::Sin(cornerAzimuth));
                    maxCellRadius = eastl::max(maxCellRadius, Math::Distance(center, corner));
                }

                if (groupIndex < DetailLayers - 1)
                {
                    cubicRootFactors[groupIndex] = maxCellRadius / Math::Pow(middleRadius, 1.0f / 3.0f);
                }
                else
                {
                    // The outer shells are scaled copies, so this ratio is the same for each.
                    parameters.m_jitterLinearFactor = maxCellRadius / middleRadius;
                }
            }

            eastl::sort(cubicRootFactors.begin(), cubicRootFactors.end());
            parameters.m_jitterCubicRootFactor = cubicRootFactors[cubicRootFactors.size() / 2];
        }

        ReGIRParameters BuildOnionLayout()
        {
            // https://github.com/NVIDIA-RTX/RTXDI-Library/blob/main/Source/ReGIR.cpp#L62-L115
            ReGIRParameters parameters;
            parameters.m_baseRadius = BaseRadius;
            parameters.m_layerGroupCount = DetailLayers;
            parameters.m_cellCount = 1; // Cell 0 is the sphere at the center.

            float innerRadius = 1.0f;
            uint32_t nextRing = 0;
            for (uint32_t groupIndex = 0; groupIndex < parameters.m_layerGroupCount; ++groupIndex)
            {
                const uint32_t equatorCells = 8 + 4 * groupIndex;
                const float angularStep = (2.0f * Pi) / static_cast<float>(equatorCells);
                const float radiusScale = (static_cast<float>(equatorCells) + Pi)
                    / (static_cast<float>(equatorCells) - Pi);
                const bool outerGroup = groupIndex + 1 == parameters.m_layerGroupCount;
                const uint32_t shellCount = outerGroup ? 1 + CoverageLayers : 1;
                const float outerRadius = innerRadius * Math::Pow(radiusScale, static_cast<float>(shellCount));

                auto& group = parameters.m_layerGroups[groupIndex];
                group.m_innerRadius = innerRadius * BaseRadius;
                group.m_outerRadius = outerRadius * BaseRadius;
                group.m_radiusScale = radiusScale;
                group.m_invLogRadiusScale = 1.0f / logf(radiusScale);
                group.m_shellCount = shellCount;
                group.m_elevationStep = angularStep;
                group.m_invElevationStep = 1.0f / angularStep;
                group.m_firstRing = nextRing;
                group.m_ringCount = equatorCells / 4 + 1;
                group.m_firstCell = parameters.m_cellCount;

                for (uint32_t latitude = 0; latitude < group.m_ringCount; ++latitude)
                {
                    const float elevation = static_cast<float>(latitude) * angularStep;
                    const auto ringCells = static_cast<uint32_t>(eastl::max(1.0f, Math::Floor(
                        static_cast<float>(equatorCells) * Math::Cos(elevation))));

                    auto& ring = parameters.m_rings[nextRing++];
                    ring.m_invAzimuthStep = static_cast<float>(ringCells) / (2.0f * Pi);
                    ring.m_azimuthStep = 1.0f / ring.m_invAzimuthStep;
                    ring.m_cellOffset = group.m_cellsPerShell;
                    ring.m_cellCount = ringCells;
                    // Non-equatorial rings have a separate range in each hemisphere.
                    group.m_cellsPerShell += latitude == 0 ? ringCells : 2 * ringCells;
                }

                parameters.m_cellCount += group.m_cellsPerShell * shellCount;
                innerRadius = outerRadius;
            }
            FitOnionJitterCurve(parameters);
            return parameters;
        }
    }

    void ReGIRSystem::Init(RHI::Device& device)
    {
        m_parameters = BuildOnionLayout();

        StagingBuffer::Descriptor descriptor;
        descriptor.m_name = ObjectName("ReGIRParameters");
        descriptor.m_bindFlags = RHI::BufferBindFlags::ShaderRead;
        descriptor.m_initialCapacity = sizeof(ReGIRParameters);
        m_parameterBuffer.Init(device, descriptor);
    }

    void ReGIRSystem::Update(RHI::RHIContext& context)
    {
        context.Clear<ReGIRParameterBufferTag>();

        const View* view = FindFirstViewComponent<MainViewTag, View>(context);
        if (!view || m_parameterBuffer.GetResource() == RHI::NullHandle)
        {
            return;
        }

        const auto viewToWorld = Math::Inverse(view->m_worldToView);
        m_parameters.m_center = Math::Vector3(viewToWorld[3]);
        m_parameterBuffer.Begin(sizeof(m_parameters));
        const auto allocation = m_parameterBuffer.Allocate(sizeof(m_parameters));
        if (!allocation.m_data)
        {
            return;
        }

        memcpy(allocation.m_data, &m_parameters, sizeof(m_parameters));
        const auto resource = m_parameterBuffer.GetResource();
        context.AddOrReplace<ReGIRCellCount>(resource, ReGIRCellCount{ m_parameters.m_cellCount });
        context.Add<ReGIRParameterBufferTag>(resource);
    }

    void ReGIRSystem::Shutdown()
    {
        m_parameterBuffer.Shutdown();
    }
}
