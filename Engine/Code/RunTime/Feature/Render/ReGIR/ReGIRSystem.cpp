#include "ReGIRSystem.h"

#include <math.h>
#include <string.h>

#include <EASTL/algorithm.h>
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
