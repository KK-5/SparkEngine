#include "RenderGraphExecuter.h"
#include "RenderGraphUtils.h"

#include <EASTL/algorithm.h>

#include <RHI/Command/CommandList.h>
#include <RHI/Command/CommandQueueContext.h>
#include <RHI/Command/AccelerationStructureBuildItem.h>
#include <RHI/Command/CopyItem.h>
#include <RHI/Command/DispatchItem.h>
#include <RHI/Command/DrawItem.h>
#include <RHI/Command/RenderPassBeginInfo.h>
#include <RHI/Factory.h>
#include <RHI/Resource/ShaderInput/ShaderBindings.h>

#include <Binding/View/ViewBinding.h>
#include <Pass/Component/PassComponents.h>
#include <Pass/Component/ScopeComponents.h>
#include <View/View.h>
#include <View/ViewComponents.h>

namespace Spark::Render
{
    namespace
    {
        RHI::Scissor ScissorFromViewport(const RHI::Viewport& viewport)
        {
            return RHI::Scissor(
                static_cast<int32_t>(viewport.m_minX), static_cast<int32_t>(viewport.m_minY),
                static_cast<int32_t>(viewport.m_maxX), static_cast<int32_t>(viewport.m_maxY));
        }

        void BindShaderInputs(
            RHI::CommandList* commandList, const RHI::PipelineState& pso, const RHI::ShaderBindings& bindings)
        {
            if (pso.GetType() == RHI::PipelineStateType::Dispatch)
            {
                commandList->BindShaderInputsForDispatch(bindings);
            }
            else
            {
                commandList->BindShaderInputsForDraw(bindings);
            }
        }

        //! What an item is, is decided by its components.
        void SubmitItem(RHI::CommandList* commandList, RHIContext& rhiContext, RHIHandle item, uint32_t submitIndex)
        {
            if (const auto* draw = rhiContext.TryGet<RHI::DrawItem>(item))
            {
                commandList->Submit(*draw, submitIndex);
                return;
            }
            if (const auto* dispatch = rhiContext.TryGet<RHI::DispatchItem>(item))
            {
                commandList->Submit(*dispatch, submitIndex);
                return;
            }
            if (const auto* copy = rhiContext.TryGet<RHI::CopyItem>(item))
            {
                commandList->Submit(*copy, submitIndex);
                return;
            }
            if (const auto* fill = rhiContext.TryGet<RHI::BufferClearRequest>(item))
            {
                if (fill->m_bufferView)
                {
                    commandList->ClearUnorderedAccess(*fill);
                }
                return;
            }
            if (const auto* build = rhiContext.TryGet<RHI::AccelerationStructureBuildItem>(item))
            {
                commandList->Submit(*build, submitIndex);
                return;
            }
            ASSERT(false, "[RenderGraphExecuter] Submit list entry {} is neither a view nor an item.", submitIndex);
        }

        //! Every fence the Scope waits for before it runs: its producers' on other queues, then
        //! the external ones on the attachments that first touch a resource.
        template<typename Visit>
        void ForEachScopeWait(
            RHIContext& rhiContext, RHIHandle scope, eastl::span<const RHIHandle> attachments, Visit&& visit)
        {
            if (const auto* wait = rhiContext.TryGet<ScopeWait>(scope))
            {
                for (const PendingSync& sync : wait->m_sync)
                {
                    if (sync.m_fence)
                    {
                        visit(sync);
                    }
                }
            }
            for (RHIHandle attachment : attachments)
            {
                if (const auto* external = rhiContext.TryGet<ExternalWait>(attachment))
                {
                    visit(external->m_sync);
                }
            }
        }

        //! The acquires of the uploads the Scope acquires (ScopeUpload), ahead of its attachments'
        //! barriers, which take an imported one on from what the acquire left.
        void QueueScopeUploadAcquires(RHI::CommandList* commandList, RHIContext& rhiContext, RHIHandle scope)
        {
            auto& events = *RHI::RHIEventExecuteContext::Current();
            for (RHI::RHIEvent request : GetScopeUploads(rhiContext, events, scope))
            {
                if (const auto* transfer = events.TryGet<RHI::BufferQueueTransfer>(request))
                {
                    commandList->QueueAcquire(*transfer);
                }
                else
                {
                    commandList->QueueAcquire(events.Get<RHI::ImageQueueTransfer>(request));
                }
            }
        }

        void QueueScopePreBarriers(
            RHI::CommandList* commandList, RHIContext& rhiContext, eastl::span<const RHIHandle> attachments)
        {
            for (RHIHandle attachment : attachments)
            {
                if (const auto* acquire = rhiContext.TryGet<PreImageAcquire>(attachment))
                {
                    for (const RHI::ImageQueueTransfer& transfer : acquire->m_transfers)
                    {
                        commandList->QueueAcquire(transfer);
                    }
                }
                if (const auto* acquire = rhiContext.TryGet<PreBufferAcquire>(attachment))
                {
                    commandList->QueueAcquire(acquire->m_transfer);
                }
                if (const auto* pre = rhiContext.TryGet<PreImageBarrier>(attachment))
                {
                    for (const RHI::ImageBarrier& barrier : pre->m_barriers)
                    {
                        commandList->QueueBarrier(barrier);
                    }
                }
                if (const auto* barrier = rhiContext.TryGet<PreBufferBarrier>(attachment))
                {
                    commandList->QueueBarrier(barrier->m_barrier);
                }
            }
        }

        void QueueScopePostBarriers(
            RHI::CommandList* commandList, RHIContext& rhiContext, eastl::span<const RHIHandle> attachments)
        {
            for (RHIHandle attachment : attachments)
            {
                if (const auto* post = rhiContext.TryGet<PostImageBarrier>(attachment))
                {
                    for (const RHI::ImageBarrier& barrier : post->m_barriers)
                    {
                        commandList->QueueBarrier(barrier);
                    }
                }
                if (const auto* release = rhiContext.TryGet<PostImageRelease>(attachment))
                {
                    for (const RHI::ImageQueueTransfer& transfer : release->m_transfers)
                    {
                        commandList->QueueRelease(transfer);
                    }
                }
                if (const auto* release = rhiContext.TryGet<PostBufferRelease>(attachment))
                {
                    commandList->QueueRelease(release->m_transfer);
                }
            }
        }
    }

    void RenderGraphExecuter::Begin(uint32_t frameIndex)
    {
        m_frameIndex = frameIndex;
    }

    void RenderGraphExecuter::End()
    {
        // The submit list is frame-scoped; clear() keeps the capacity so a steady frame
        // allocates nothing.
        m_submitList.clear();

        // Per-resource compile-time state cursor. First touch in CompileScopeBarriers
        // expects a fresh slate each frame — imported resources start at their backing's
        // state, transients at Uninitialized. Without this clear, frame N+1 inherits frame
        // N's state and emits wrong barriers.
        RHIExecuteContext::Current()->Clear<BufferStateTracker>();
        RHIExecuteContext::Current()->Clear<ImageStateTracker>();

        auto& passContext = *PassExecuteContext::Current();

        // Transient views are no longer separate entities: they live in the resource's
        // ImageViewCache / BufferViewCache. Both are released when the transient
        // RESOURCE entity is destroyed below (its cache component drops the owning
        // Ptr to the view), so no per-view cleanup is needed.
        {
            auto& rhiContext = *RHIExecuteContext::Current();

            // Attachment entities are the pass→resource edges. They live through
            // Build/Compile/Execute (Execute records their barriers) and are destroyed
            // here, after Execute, before next frame's Build.
            eastl::vector<RHIHandle> attachmentHandles;
            rhiContext.GetView<ImagePassAttachment>().each(
                [&](RHIHandle h, const ImagePassAttachment&) { attachmentHandles.push_back(h); });
            rhiContext.GetView<BufferPassAttachment>().each(
                [&](RHIHandle h, const BufferPassAttachment&) { attachmentHandles.push_back(h); });
            for (RHIHandle h : attachmentHandles)
            {
                rhiContext.DestoryEntity(h);
            }

            // Rebuilt every frame by the builder, as are the items they declared and those
            // lowering made of them per view; their attachments (destroyed above) carried
            // ScopeAttachment and are gone with them.
            eastl::vector<RHIHandle> scopeHandles;
            rhiContext.GetView<Scope>().each(
                [&](RHIHandle h, const Scope&) { scopeHandles.push_back(h); });
            rhiContext.GetView<ScopeItem>().each(
                [&](RHIHandle h, const ScopeItem&) { scopeHandles.push_back(h); });
            rhiContext.GetView<PerViewItemTag>().each(
                [&](RHIHandle h) { scopeHandles.push_back(h); });
            for (RHIHandle h : scopeHandles)
            {
                rhiContext.DestoryEntity(h);
            }

            // Transient resource entities are rebuilt every frame by the builder
            // (CreateTransientImageResource / CreateTransientBufferResource), so they
            // must be destroyed here too — otherwise they accumulate and next frame's
            // name→resource lookup in CompileTransientResources can bind to a stale
            // entity. The backing GPU memory is owned/recycled by the TransientResourcePool;
            // destroying the entity only drops the borrowed BackingImage/BackingBuffer
            // pointer. TransientTag is on resource entities only, so this view finds
            // exactly them (their views/attachments were already destroyed above).
            eastl::vector<RHIHandle> transientResourceHandles;
            rhiContext.GetView<TransientTag>().each(
                [&](RHIHandle h) { transientResourceHandles.push_back(h); });
            for (RHIHandle h : transientResourceHandles)
            {
                rhiContext.DestoryEntity(h);
            }
        }

        // Frame-scoped components on regular Pass entities. Pass entities themselves
        // persist across frames (created once in BuildPipeline); these components
        // are populated fresh each compile and must be cleared so next frame's
        // Add doesn't trip the entt 'slot not available' assert.
        passContext.Clear<PassGlobalTimeline>();
    }

    void RenderGraphExecuter::ExecuteScopes(
        PassContext& passContext, RHIContext& rhiContext, RHI::Factory& factory, RHI::Device& device,
        RHI::CommandQueueContext& queues)
    {
        eastl::array<RHI::CommandList*, RHI::HardwareQueueClassCount> recording {};

        auto open = [&](RHI::HardwareQueueClass queueClass)
        {
            RHI::CommandList*& commandList = recording[static_cast<uint32_t>(queueClass)];
            if (!commandList)
            {
                commandList = factory.CreateCommandList(device, queueClass);
                commandList->Open();
            }
            return commandList;
        };

        auto submit = [&](RHI::HardwareQueueClass queueClass)
        {
            RHI::CommandList*& commandList = recording[static_cast<uint32_t>(queueClass)];
            if (!commandList)
            {
                return;
            }
            commandList->FlushBarriers();
            commandList->Close();
            queues.GetCommandQueue(queueClass).ExecuteCommands({ &commandList, 1 });
            commandList = nullptr;
        };

        // A Scope is named after the pass that owns it, by the literal it was registered with:
        // ObjectName keeps its text only in debug builds, so its hash would label every region
        // the same way once NDEBUG is on.
        auto markerNameOf = [&](Pass pass) -> const char*
        {
            const auto* name = passContext.TryGet<PassName>(pass);
            if (name == nullptr)
            {
                return "Unnamed Pass";
            }
            return name->m_debugName != nullptr ? name->m_debugName : name->m_name.GetCStr();
        };

        for (auto [scope, data] : rhiContext.GetStorage<Scope>().each())
        {
            const eastl::span<const RHIHandle> attachments = GetScopeAttachments(rhiContext, scope);

            const auto queueClass = data.m_queue;
            auto&      queue      = queues.GetCommandQueue(queueClass);

            if (rhiContext.Has<WorkStartTag>(scope))
            {
                submit(queueClass);
            }

            // A wait holds back only what is submitted after it, so what came before goes first.
            ForEachScopeWait(rhiContext, scope, attachments, [&](const PendingSync& sync)
            {
                submit(queueClass);
                queue.Wait(*sync.m_fence, sync.m_fenceValue);
            });

            RHI::CommandList* commandList = open(queueClass);

            // One region per Scope, so a capture lists passes instead of a flat stream of
            // draws. It opens after the submits above and closes before the ones below: a
            // marker may not span a list that was closed underneath it.
            commandList->BeginMarker(markerNameOf(data.m_pass));

            QueueScopeUploadAcquires(commandList, rhiContext, scope);
            QueueScopePreBarriers(commandList, rhiContext, attachments);
            commandList->FlushBarriers();

            RecordScope(commandList, rhiContext, scope);

            // Flushed together with whatever comes next on this CommandList.
            QueueScopePostBarriers(commandList, rhiContext, attachments);

            commandList->EndMarker();

            if (const auto* signal = rhiContext.TryGet<ScopeSignal>(scope))
            {
                submit(queueClass);
                queue.Signal(*signal->m_fence, signal->m_value);
            }
        }

        for (uint32_t i = 0; i < RHI::HardwareQueueClassCount; ++i)
        {
            submit(static_cast<RHI::HardwareQueueClass>(i));
        }
    }

    void RenderGraphExecuter::RecordScope(RHI::CommandList* commandList, RHIContext& rhiContext, RHIHandle scope)
    {
        const auto* beginInfo = rhiContext.TryGet<RHI::RenderPassBeginInfo>(scope);
        if (beginInfo)
        {
            commandList->BeginRenderPass(*beginInfo);
        }

        const auto& state = rhiContext.Get<ScopeState>(scope);
        if (state.m_pso)
        {
            commandList->SetPipelineState(*state.m_pso);
            for (uint8_t i = 0; i < state.m_bindingCount; ++i)
            {
                BindShaderInputs(commandList, *state.m_pso, *state.m_bindings[i]);
            }
            if (const auto* rootConstants = rhiContext.TryGet<ScopeRootConstants>(scope))
            {
                commandList->SetRootConstants(rootConstants->m_bytes.data(), rootConstants->m_byteCount, 0);
            }
        }

        SubmitScopeRange(commandList, rhiContext, scope, state, beginInfo);

        if (beginInfo)
        {
            commandList->EndRenderPass();
        }
    }

    void RenderGraphExecuter::SubmitScopeRange(
        RHI::CommandList* commandList, RHIContext& rhiContext, RHIHandle scope,
        const ScopeState& state, const RHI::RenderPassBeginInfo* beginInfo)
    {
        RHI::Viewport targetViewport;
        RHI::Scissor  targetScissor;
        const bool    hasTarget = beginInfo && ResolveTargetViewport(*beginInfo, targetViewport, targetScissor);

        const auto& range         = rhiContext.Get<ScopeSubmitRange>(scope);
        const auto* execute       = rhiContext.TryGet<ScopeExecute>(scope);
        const auto* rootConstants = rhiContext.TryGet<ScopeRootConstants>(scope);
        const bool  writesView    = state.m_pso && rootConstants
            && rootConstants->m_viewIndexOffset != ScopeRootConstants::NoViewIndex;
        commandList->SetSubmitRange({ range.m_begin, range.m_end });

        // The PSO the list has, and the view index the Scope's root constants carry. An item of
        // a DrawGroup draws with its group's PSO, any other with the Scope's. After a switch the
        // bindings and root constants are written out again: whether they survived it is the
        // backend's business.
        const RHI::PipelineState* currentPso = state.m_pso;
        uint32_t                  viewIndex  = 0;
        auto switchPipelineState = [&](const RHI::PipelineState& pso)
        {
            commandList->SetPipelineState(pso);
            for (uint8_t b = 0; b < state.m_bindingCount; ++b)
            {
                BindShaderInputs(commandList, pso, *state.m_bindings[b]);
            }
            if (rootConstants)
            {
                commandList->SetRootConstants(rootConstants->m_bytes.data(), rootConstants->m_byteCount, 0);
            }
            if (writesView)
            {
                commandList->SetRootConstants(
                    reinterpret_cast<const uint8_t*>(&viewIndex), sizeof(viewIndex), rootConstants->m_viewIndexOffset);
            }
            currentPso = &pso;
        };

        ExecuteWork work;
        work.m_commandList = commandList;
        work.m_scopeIndex  = rhiContext.Get<Scope>(scope).m_index;
        auto submitSegment = [&](uint32_t begin, uint32_t end)
        {
            if (execute)
            {
                work.m_submitBase  = begin;
                work.m_itemHandles = eastl::span<const RHIHandle>(m_submitList.data() + begin, end - begin);
                (*execute->m_execute)(work, *this);
                return;
            }
            for (uint32_t i = begin; i < end; ++i)
            {
                const auto* itemPso = rhiContext.TryGet<ItemPipelineState>(m_submitList[i]);
                const RHI::PipelineState* pso = itemPso ? itemPso->m_pso : state.m_pso;
                if (pso && pso != currentPso)
                {
                    switchPipelineState(*pso);
                }
                SubmitItem(commandList, rhiContext, m_submitList[i], i);
            }
        };

        // A view handle closes the segment before it and sets up the one after it.
        uint32_t segmentBegin = range.m_begin;
        for (uint32_t i = range.m_begin; i < range.m_end; ++i)
        {
            const RHIHandle handle = m_submitList[i];
            const View*     view   = rhiContext.TryGet<View>(handle);
            if (!view)
            {
                continue;
            }

            if (i != range.m_begin)
            {
                submitSegment(segmentBegin, i);
            }

            if (hasTarget)
            {
                const auto&         rect     = view->m_rect;
                const RHI::Viewport viewport = targetViewport.GetScaled(rect.m_minX, rect.m_maxX, rect.m_minY, rect.m_maxY);
                commandList->SetViewport(viewport);
                commandList->SetScissor(ScissorFromViewport(viewport));
            }

            // Lowering kept only views with a row when the shader reads one.
            if (writesView)
            {
                viewIndex = rhiContext.Get<ViewIndex>(handle).m_index;
                commandList->SetRootConstants(
                    reinterpret_cast<const uint8_t*>(&viewIndex), sizeof(viewIndex), rootConstants->m_viewIndexOffset);
            }

            segmentBegin = i + 1;
        }
        submitSegment(segmentBegin, range.m_end);
    }
}
