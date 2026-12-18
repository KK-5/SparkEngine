#include "PickingSystem.h"

#include <EASTL/optional.h>
#include <EASTL/vector.h>

#include <ECS/WorldContext.h>
#include <Log/ILogSystem.h>
#include <Math/Vector4.h>
#include <Service/Service.h>

#include <CoreComponents/Tags.h>

#include <RHI/Component/Component.h>
#include <RHI/Context/RHIContext.h>
#include <RHI/Device/Device.h>
#include <RHI/Factory.h>
#include <RHI/RHIInterface.h>
#include <RHI/Resource/Buffer/Buffer.h>
#include <RHI/Resource/Buffer/BufferPool.h>
#include <RHI/Resource/Buffer/BufferViewDescriptor.h>

#include <Pass/ComputePass.h>
#include <Pass/CopyPass.h>
#include <Pass/PassContext.h>

#include <RenderGraph/RenderGraphBuilder.h>

#include <Binding/Instance/InstanceBinding.h>
#include <RayTracing/RayTracingScene.h>

#include <Resource/AssetManagerInterface.h>
#include <Resource/Shader/ShaderAsset.h>

namespace Spark::Render
{
    namespace
    {
        const RHI::AttachmentId kResultName("PickingResult");
        const RHI::AttachmentId kReadbackName("PickingReadback");
        const RHI::AttachmentId kSceneName("PickingScene");

        constexpr uint64_t kValueByteCount = sizeof(uint32_t);

        //! One buffer of `pool`, put in `rhiCtx` under `name` as an imported resource.
        RHI::RHIHandle CreateBufferResource(RHI::RHIContext& rhiCtx, RHI::Factory& factory,
            RHI::BufferPool& pool, const char* name, RHI::BufferBindFlags bindFlags)
        {
            Ptr<RHI::Buffer> buffer = factory.CreateBuffer();
            RHI::BufferDescriptor descriptor(bindFlags, kValueByteCount);
            descriptor.m_sharedQueueMask = RHI::HardwareQueueClassMask::Graphics;
            if (!buffer || pool.InitBuffer(RHI::BufferInitRequest(*buffer, descriptor)) != RHI::ResultCode::Success)
            {
                LOG_ERROR("[PickingSystem] Failed to create the buffer {}.", name);
                return RHI::NullHandle;
            }
            buffer->SetName(ObjectName(name));

            const RHI::RHIHandle resource = rhiCtx.CreateEntity();
            rhiCtx.Add<RHI::ResourceName>(resource, RHI::ResourceName{ ObjectName(name) });
            rhiCtx.Add<RHI::ImportedTag>(resource);
            rhiCtx.Add<RHI::Components::Buffer>(resource, RHI::Components::Buffer{ eastl::move(buffer) });
            return resource;
        }
    }

    void PickingSystem::Init(RHI::RHIContext& rhiCtx)
    {
        auto* rhi = Service<RHI::RHIInterface>::Get();
        if (rhi == nullptr || rhi->GetDevice() == nullptr || rhi->GetRHIFactory() == nullptr)
        {
            return;
        }
        m_device        = rhi->GetDevice();
        RHI::Factory& factory = *rhi->GetRHIFactory();

        RHI::BufferPoolDescriptor resultPoolDescriptor;
        resultPoolDescriptor.m_heapMemoryLevel  = RHI::HeapMemoryLevel::Device;
        resultPoolDescriptor.m_bindFlags        = RHI::BufferBindFlags::ShaderWrite | RHI::BufferBindFlags::CopyRead;
        resultPoolDescriptor.m_sharedQueueMask   = RHI::HardwareQueueClassMask::Graphics;
        m_resultPool = factory.CreateBufferPool();
        if (!m_resultPool || m_resultPool->Init(*m_device, resultPoolDescriptor) != RHI::ResultCode::Success)
        {
            LOG_ERROR("[PickingSystem] Failed to initialize the pick result pool.");
            m_resultPool.reset();
            return;
        }
        m_resultResource = CreateBufferResource(rhiCtx, factory, *m_resultPool, "PickingResult",
            RHI::BufferBindFlags::ShaderWrite | RHI::BufferBindFlags::CopyRead);
        if (m_resultResource == RHI::NullHandle)
        {
            return;
        }

        //! One per frame in flight: a copy lands in one and is read back frameCountMax - 1
        //! frames later.
        RHI::BufferPoolDescriptor readbackPoolDescriptor;
        readbackPoolDescriptor.m_heapMemoryLevel   = RHI::HeapMemoryLevel::Host;
        readbackPoolDescriptor.m_hostMemoryAccess  = RHI::HostMemoryAccess::Read;
        readbackPoolDescriptor.m_bindFlags         = RHI::BufferBindFlags::CopyWrite;
        readbackPoolDescriptor.m_sharedQueueMask   = RHI::HardwareQueueClassMask::Graphics;
        m_readbackPool = factory.CreateBufferPool();
        if (!m_readbackPool || m_readbackPool->Init(*m_device, readbackPoolDescriptor) != RHI::ResultCode::Success)
        {
            LOG_ERROR("[PickingSystem] Failed to initialize the pick readback pool.");
            m_readbackPool.reset();
            return;
        }

        const uint32_t frameCount = eastl::max(m_device->GetDescriptor().m_frameCountMax, 2u);
        m_readbacks.resize(frameCount, RHI::NullHandle);
        m_awaiting.resize(frameCount, 0);
        for (uint32_t i = 0; i < frameCount; ++i)
        {
            eastl::string name;
            name.sprintf("PickingReadback%u", i);
            m_readbacks[i] = CreateBufferResource(rhiCtx, factory, *m_readbackPool, name.c_str(),
                RHI::BufferBindFlags::CopyWrite);
        }

        PickingBus::Handler::BusConnect();
    }

    void PickingSystem::SetUp(PassContext& passContext)
    {
        auto* assetManager = Service<Resource::AssetManager>::Get();
        ASSERT(assetManager, "AssetManager is unregister.");
        const Resource::AssetId assetId = assetManager->MakeAssetId("engine://Shaders/Picking/Pick.hlsl");
        if (!assetId.IsValid())
        {
            LOG_ERROR("[PickingSystem] Failed to load shader Pick.hlsl.");
            return;
        }
        auto shader = assetManager->LoadAsset<Resource::ShaderAsset>(assetId);

        SPARK_COMPUTE_PASS(passContext, "PickingPass")
            .Queue(RHI::HardwareQueueClass::Graphics)
            .ComputeShader(shader)
            .Build([this](ComputePassScopes& p)
            {
                if (!HasPick())
                {
                    return;
                }
                // No TLAS this frame: nothing to trace, and the copy must not run either.
                if (!p.ImportShared<RayTracingSceneTag>(kSceneName))
                {
                    if (!m_importFailedWarned)
                    {
                        m_importFailedWarned = true;
                        LOG_WARN("[PickingSystem] The ray tracing scene is not ready: clicking cannot pick.");
                    }
                    return;
                }
                p.Import(kResultName, m_resultResource);

                auto scope = p.Scope();
                scope.ReadAccelerationStructure(kSceneName);
                scope.WriteBuffer(kResultName)
                    .View(RHI::BufferViewDescriptor::CreateStructured(0, 1, sizeof(uint32_t)))
                    .Bind(RHI::InputName("g_PickResult"));
                scope.Constant(RHI::InputName("origin"), Math::Vector4(m_request.m_origin, 1.0f));
                scope.Constant(RHI::InputName("direction"), Math::Vector4(m_request.m_direction, 0.0f));
                scope.Constant(RHI::InputName("maxDistance"), m_request.m_maxDistance);
                scope.Dispatch(1);
                scope.Close();

                SetTraced();
            })
            .Finalize()
        ;

        SPARK_COPY_PASS(passContext, "PickingReadbackPass")
            .Queue(RHI::HardwareQueueClass::Graphics)
            .Build([this](CopyPassScopes& p)
            {
                if (!Traced())
                {
                    // Reading back a slot the trace did not write would resolve a stale pick.
                    return;
                }
                p.Import(kResultName, m_resultResource);
                p.Import(kReadbackName, m_readbacks[m_index]);

                auto scope = p.Scope();
                const Attachment source      = scope.CopySource(kResultName);
                const Attachment destination = scope.CopyDestination(kReadbackName);
                scope.CopyBuffer(source, 0, destination, 0, kValueByteCount);
                scope.Close();
            })
            .Finalize()
        ;
    }

    void PickingSystem::Update()
    {
        m_index   = kNoIndex;
        m_traced  = false;
        m_request = PickRequest{};

        if (!m_pending)
        {
            return;
        }
        const PickRequest request = *m_pending;
        m_pending.reset();

        if (m_device == nullptr || !m_device->GetFeatures().m_rayTracing || m_readbacks.empty())
        {
            // Dropped rather than answered: without a trace, "clicked an object" and "clicked
            // nothing" look the same, and clearing the selection on the latter would be wrong.
            if (!m_unsupportedWarned)
            {
                m_unsupportedWarned = true;
                LOG_WARN("[PickingSystem] Ray tracing is unavailable: clicking cannot pick anything.");
            }
            return;
        }

        m_request = request;
        m_index   = m_device->GetFrameIndex() % static_cast<uint32_t>(m_readbacks.size());
    }

    void PickingSystem::EndFrame(RHI::RHIContext& rhiCtx)
    {
        if (m_device == nullptr || m_readbacks.empty())
        {
            return;
        }

        // Its frame's fences were waited for before this call, so the copy is complete.
        const uint32_t count = static_cast<uint32_t>(m_readbacks.size());
        const uint32_t due   = (m_device->GetFrameIndex() + 1) % count;
        if (m_awaiting[due] != 0)
        {
            Resolve(rhiCtx, due);
            m_awaiting[due] = 0;
        }

        if (m_traced && m_index != kNoIndex)
        {
            m_awaiting[m_index] = 1;
        }
        m_index  = kNoIndex;
        m_traced = false;
    }

    void PickingSystem::Shutdown(RHI::RHIContext& rhiCtx)
    {
        PickingBus::Handler::BusDisconnect();

        // Buffers first: a resource routes its release through the pool it belongs to.
        for (RHI::RHIHandle resource : m_readbacks)
        {
            if (resource != RHI::NullHandle)
            {
                rhiCtx.DestoryEntity(resource);
            }
        }
        m_readbacks.clear();
        m_awaiting.clear();
        if (m_resultResource != RHI::NullHandle)
        {
            rhiCtx.DestoryEntity(m_resultResource);
            m_resultResource = RHI::NullHandle;
        }
        m_readbackPool.reset();
        m_resultPool.reset();
        m_device = nullptr;
    }

    void PickingSystem::OnPickRequest(const PickRequest& request)
    {
        // Latest wins: a second click before the next frame replaces the first.
        m_pending = request;
    }

    void PickingSystem::Resolve(RHI::RHIContext& rhiCtx, uint32_t index)
    {
        if (index >= m_readbacks.size() || m_readbacks[index] == RHI::NullHandle || !m_readbackPool)
        {
            return;
        }

        auto& buffer = *rhiCtx.Get<RHI::Components::Buffer>(m_readbacks[index]).m_buffer;
        RHI::BufferMapResponse mapped;
        if (m_readbackPool->MapBuffer(RHI::BufferMapRequest(buffer, 0, kValueByteCount), mapped)
                != RHI::ResultCode::Success || mapped.m_data == nullptr)
        {
            if (!m_mapFailedWarned)
            {
                m_mapFailedWarned = true;
                LOG_ERROR("[PickingSystem] Could not map the pick readback.");
            }
            return;
        }
        const uint32_t slot = *static_cast<const uint32_t*>(mapped.m_data);
        m_readbackPool->UnmapBuffer(buffer);

        WorldContext* world = WorldExecuteContext::Current();
        if (world == nullptr)
        {
            return;
        }

        // The slot is the g_Instances one; the world entity holding it is the renderable.
        Entity picked = NullEntity;
        if (slot != kNoSlot)
        {
            for (auto [entity, instance] : world->GetView<InstanceSlot>(Exclude<DeadTag>).each())
            {
                if (instance.Get() == slot)
                {
                    picked = entity;
                    break;
                }
            }
        }

        //! A miss clears the selection and leaves the active entity alone: the two are separate
        //! on purpose.
        eastl::vector<Entity> selected;
        for (Entity entity : world->GetView<SelectTag>())
        {
            selected.push_back(entity);
        }
        for (Entity entity : selected)
        {
            world->Remove<SelectTag>(entity);
        }

        if (picked == NullEntity)
        {
            return;
        }

        eastl::vector<Entity> active;
        for (Entity entity : world->GetView<ActiveTag>())
        {
            active.push_back(entity);
        }
        for (Entity entity : active)
        {
            world->Remove<ActiveTag>(entity);
        }

        world->Add<SelectTag>(picked);
        world->Add<ActiveTag>(picked);
    }
}
