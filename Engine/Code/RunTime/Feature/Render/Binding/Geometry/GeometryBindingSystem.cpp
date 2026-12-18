#include "GeometryBindingSystem.h"

#include <EASTL/vector.h>

#include <Log/ILogSystem.h>
#include <ECS/Common.h>
#include <Service/Service.h>

#include <RHI/HardwareQueue.h>
#include <RHI/RHIInterface.h>
#include <RHI/Device/Device.h>
#include <RHI/ResourceBuilder.h>
#include <RHI/Pipeline/PipelineLayoutDescriptor.h>
#include <RHI/Resource/Buffer/BufferViewDescriptor.h>
#include <RHI/Resource/ShaderInput/ShaderBindings.h>

#include <Resource/AssetManagerInterface.h>

#include <Binding/BindingSpaces.h>
#include <Binding/ShaderUsage.h>
#include <Binding/SharedBindings.h>
#include <Binding/SharedGroupLayouts.h>
#include <Pass/ComputePass.h>
#include <RenderGraph/PassScopes.h>
#include <RayTracing/RayTracingBottomLevel.h>

namespace Spark::Render
{
    namespace
    {
    }

    GeometryData EncodeGeometryData(const MeshGeometry& geometry)
    {
        GeometryData data;
        data.m_firstIndex    = geometry.m_firstIndex;
        data.m_indexCount    = geometry.m_indexCount;
        data.m_vertexOffset  = static_cast<int32_t>(geometry.m_vertexOffset);
        data.m_indexByteStride = RHI::GetIndexFormatSize(geometry.m_indexFormat);
        const uint32_t vertexCount = geometry.m_vertexByteStride != 0
            ? static_cast<uint32_t>(geometry.m_vertices.GetSize() / geometry.m_vertexByteStride) : 0;
        data.m_triangleCount = (data.m_indexByteStride != 0 ? geometry.m_indexCount : vertexCount) / 3u;
        data.m_boundsCenter  = geometry.m_localBounds.Center();
        data.m_boundsExtents = geometry.m_localBounds.Extents();
        data.m_localSurfaceArea = geometry.m_localSurfaceArea;
        return data;
    }

    void GeometryBindingSystem::Init(RHI::RHIContext& rhiCtx)
    {
        // The group itself belongs to the render graph (SharedBindingPool), built from the
        // declaration in SharedGroupLayouts.h; this system only fills what the shaders read.
        RHI::Device& device = *Service<RHI::RHIInterface>::Get()->GetDevice();
        DeviceArray::Descriptor arrayDesc;
        arrayDesc.m_name        = ObjectName(SharedInput::Geometries);
        arrayDesc.m_elementSize = sizeof(GeometryData);
        arrayDesc.m_capacity    = Capacity;
        arrayDesc.m_inputName   = RHI::InputName(SharedInput::Geometries);
        arrayDesc.m_spaceId     = kGeometrySpaceId;
        if (m_geometries.Init(rhiCtx, device, arrayDesc))
        {
            rhiCtx.Add<GeometryPoolTag>(m_geometries.GetResource());
        }

        // MeshGeometrySystem initializes the stable pool before this binding system.
        // Its address space stays fixed as physical pages are mapped and unmapped.
        for (auto [entity, buffer] : rhiCtx.GetView<MeshGeometryPoolTag, RHI::Components::Buffer>().each())
        {
            rhiCtx.Add<ShaderBufferUsage>(entity, ShaderBufferUsage{
                ShaderInputBinding{ kGeometrySpaceId, RHI::InputName(SharedInput::MeshGeometry), 0 },
                RHI::BufferViewDescriptor::CreateRaw(
                    0, static_cast<uint32_t>(buffer.m_buffer->GetDescriptor().m_byteCount)) });
        }
    }

    void GeometryBindingSystem::SetUp(PassContext& passContext)
    {
        auto* assetManager = Service<Resource::AssetManager>::Get();
        ASSERT(assetManager, "AssetManager is unregister.");

        Resource::AssetId assetId = assetManager->MakeAssetId("engine://Shaders/ElementUpdate/ElementUpdate.hlsl");
        if (!assetId.IsValid())
        {
            LOG_ERROR("[GeometryBindingSystem] Failed to load shader ElementUpdate.hlsl.");
            return;
        }
        auto shaderAsset = assetManager->LoadAsset<Resource::ShaderAsset>(assetId);

        SPARK_COMPUTE_PASS(passContext, "GeometryUpdate")
            .Queue(RHI::HardwareQueueClass::Graphics)
            .ComputeShader(shaderAsset)
            .Build([this](ComputePassScopes& p)
            {
                const ElementUpdateBuffer& updates     = m_geometries.GetUpdates();
                const uint32_t             updateCount = updates.GetUpdateCount();
                if (updateCount == 0)
                {
                    return;
                }

                const RHI::AttachmentId updatesName("GeometryUpdate");
                const RHI::AttachmentId geometriesName("Geometries");
                p.Import(updatesName, updates.GetResource());
                p.Import(geometriesName, m_geometries.GetResource());

                const uint32_t elementWords = updates.GetElementSize() / sizeof(uint32_t);

                auto scope = p.Scope();
                scope.ReadBuffer(updatesName)
                    .View(RHI::BufferViewDescriptor::CreateRaw(0, static_cast<uint32_t>(updates.GetByteCount())))
                    .Bind(RHI::InputName("g_Updates"));
                // Read too: the records not updated stay.
                scope.ReadWriteBuffer(geometriesName)
                    .View(RHI::BufferViewDescriptor::CreateRaw(0, static_cast<uint32_t>(m_geometries.GetByteCount())))
                    .Bind(RHI::InputName("g_Elements"));
                scope.Constant(RHI::InputName("updateCount"), updateCount);
                scope.Constant(RHI::InputName("elementWords"), elementWords);
                scope.Constant(RHI::InputName("indicesOffset"), static_cast<uint32_t>(updates.GetIndicesOffset()));
                scope.Constant(RHI::InputName("elementsOffset"), static_cast<uint32_t>(updates.GetElementsOffset()));
                scope.Dispatch(updateCount * elementWords);
                scope.Close();
            })
            .Finalize();
    }

    void GeometryBindingSystem::Update()
    {
        auto* world = WorldExecuteContext::Current();
        if (!world)
        {
            return;
        }

        AllocateSlots(*world);
        m_geometries.BeginUpdate();
        world->GetView<GeometrySlot, MeshGeometry>().each(
            [&](Entity entity, const GeometrySlot& slot, const MeshGeometry& geometry)
        {
            GeometryData data = EncodeGeometryData(geometry);
            const auto* bottomLevel = world->TryGet<RayTracingBottomLevel>(entity);
            const auto* input = world->TryGet<RayTracingGeometryBuildInput>(entity);
            if (bottomLevel && bottomLevel->m_structure && input && bottomLevel->m_input == *input)
            {
                // New BLAS objects are created after this update and enter the table next frame.
                data.m_bottomLevelAddress = bottomLevel->m_structure->GetDeviceAddress();
            }
            m_geometries.Set(slot.Get(), data);
        });
        m_geometries.EndUpdate();
    }

    void GeometryBindingSystem::AllocateSlots(WorldContext& world)
    {
        // Collected first: GeometrySlot is the pool being iterated.
        eastl::vector<Entity> lostGeometry;
        world.GetView<GeometrySlot>(Exclude<MeshGeometry>).each([&](Entity entity, const GeometrySlot&)
        {
            lostGeometry.push_back(entity);
        });
        for (Entity entity : lostGeometry)
        {
            world.Remove<GeometrySlot>(entity);
        }

        // Structural write inside iteration: GeometrySlot is only in the exclude set.
        world.GetView<MeshGeometry>(Exclude<GeometrySlot, DeadTag>).each(
            [&](Entity entity, const MeshGeometry&)
        {
            Suballocation range = m_geometries.Allocate();
            if (!range.IsValid())
            {
                LOG_ERROR("[GeometryBindingSystem] All {} geometry slots are taken; a mesh is not drawn.", Capacity);
                return;
            }
            world.Add<GeometrySlot>(entity, GeometrySlot{ eastl::move(range) });
        });
    }

    void GeometryBindingSystem::Shutdown(RHI::RHIContext& rhiCtx)
    {
        if (auto* world = WorldExecuteContext::Current())
        {
            world->Clear<GeometrySlot>();
        }
        m_geometries.Shutdown(rhiCtx);
    }
}
