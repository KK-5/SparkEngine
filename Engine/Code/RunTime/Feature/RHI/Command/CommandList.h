/*
 * Copyright (c) Contributors to the Open 3D Engine Project.
 * For complete copyright and license terms please see the LICENSE at the root of this distribution.
 *
 * SPDX-License-Identifier: Apache-2.0 OR MIT
 *
 */

/*
 * Modified by SparkEngine in 2025
 *  -- Add QueueBarrier (BufferBarrier/ImageBarrier) and FlushBarriers virtual interface.
 *  -- BeginRenderPass / EndRenderPass: dynamic render pass API (replaces SetRenderTargets).
 *     Carries AttachmentLoadStoreAction so Vulkan dynamic rendering and DX12 RenderPass
 *     API can both drive tile-memory-correct load/store behavior.
 *  -- ClearRenderTarget / ClearUnorderedAccess / DiscardImage on RHI CommandList (ClearRequest.h).
 * Modified by SparkEngine in 2026
 *  -- Add SetPipelineState virtual interface; PSO binding separated from Submit path.
 *  -- SetShaderResourceForDraw / SetShaderResourceForDispatch changed from slot-assign
 *     to direct-bind semantics (CommitShaderResources removed).
 */
#pragma once

#include <EASTL/string_view.h>

#include <RHI/Attachment/AttachmentEnums.h>
#include <RHI/Device/DeviceObject.h>
#include <RHI/Viewport/Viewport.h>
#include <RHI/Scissor/Scissor.h>
#include <RHI/Resource/ShaderInput/ShaderBindings.h>
#include <RHI/Resource/ResourceState.h>

#include "ClearRequest.h"
#include "DrawItem.h"
#include "CopyItem.h"
#include "DispatchItem.h"
#include "AccelerationStructureBuildItem.h"
#include "RenderPassBeginInfo.h"

namespace Spark::RHI
{
    class Image;
    class PipelineState;

    //! Supported operations for rendering predication.
    enum class PredicationOp : uint32_t
    {
        EqualZero = 0,  ///< Enables predication if predication value is zero.
        NotEqualZero,   ///< Enables predication if predication value is not zero.
        Count
    };

    class CommandList
    {
    public:
        /// Assigns a list of viewports to the raster stage of the graphics pipe.
        virtual void SetViewports(const Viewport* viewports, uint32_t count) = 0;

        /// Assigns a list of scissors to the raster stage of the graphics pipe.
        virtual void SetScissors(const Scissor* scissors, uint32_t count) = 0;

        /// Assigns a scissor to the raster stage of the graphics pipe.
        void SetScissor(const Scissor& scissor)
        {
            SetScissors(&scissor, 1);
        }

        /// Assigns a viewport to the raster stage of the graphics pipe
        void SetViewport(const Viewport& viewport)
        {
            SetViewports(&viewport, 1);
        }

        /// Opens the command list for recording commands.
        virtual void Open() = 0;

        /// Closes the command list after recording commands.
        /// @note: This should be called after all commands have been recorded.
        virtual void Close() = 0;

        //! Opens a named debug-marker region on this command list. Regions nest, and each
        //! BeginMarker is closed by the matching EndMarker. A backend or a run without a
        //! capture tool attached is free to record nothing.
        //! @param name  Shown by tools (PIX, RenderDoc) as the region's label. It does not
        //!              have to outlive the call.
        //! @param color An optional colour a tool may use to draw the region.
        virtual void BeginMarker(eastl::string_view name, uint32_t color = 0) = 0;

        //! Closes the innermost marker opened by BeginMarker on this command list.
        virtual void EndMarker() = 0;

        //! Sets the pipeline state object for subsequent draw/dispatch calls.
        //! Must be called before BindShaderInputsForDraw/Dispatch.
        //! @param pso The pipeline state to bind.
        virtual void SetPipelineState(const PipelineState& pso) = 0;

        //! Binds a per-space ShaderBindings on the graphics pipe. The ShaderBindings must
        //! have been compiled (Compile()) prior to this call and the active pipeline
        //! state's layout must match the layout the ShaderBindings was Init'd with.
        virtual void BindShaderInputsForDraw(const ShaderBindings& bindings) = 0;

        //! Compute equivalent of BindShaderInputsForDraw.
        virtual void BindShaderInputsForDispatch(const ShaderBindings& bindings) = 0;

        //! Sets bytes [byteOffset, byteOffset + byteCount) of the active pipeline state's root
        //! constants (both multiples of 4); the rest keep their values. Must be called after
        //! SetPipelineState, and again after any later one.
        virtual void SetRootConstants(const uint8_t* data, uint32_t byteCount, uint32_t byteOffset) = 0;

        /// Submits a single copy item for processing on the command list.
        virtual void Submit(const CopyItem& copyItem, uint32_t submitIndex = 0) = 0;

        /// Submits a single draw item for processing on the command list.
        virtual void Submit(const DrawItem& drawItem, uint32_t submitIndex = 0) = 0;

        /// Submits a single dispatch item for processing on the command list.
        virtual void Submit(const DispatchItem& dispatchItem, uint32_t submitIndex = 0) = 0;

        /// Submits a single acceleration structure build on a graphics or compute command list.
        virtual void Submit(const AccelerationStructureBuildItem& buildItem, uint32_t submitIndex = 0) = 0;

        /// Submits a single dispatch rays item for processing on the command list.
        /// virtual void Submit(const DeviceDispatchRaysItem& dispatchRaysItem, uint32_t submitIndex = 0) = 0;

        /// Starts predication on the command list.
        virtual void BeginPredication(const Buffer& buffer, uint64_t offset, PredicationOp operation) = 0;

        /// End predication on the command list.
        virtual void EndPredication() = 0;

        /// Queues a buffer barrier for batched submission. Call FlushBarriers to submit all queued barriers.
        virtual void QueueBarrier(const BufferBarrier& barrier) = 0;

        /// Queues an image barrier for batched submission. Call FlushBarriers to submit all queued barriers.
        virtual void QueueBarrier(const ImageBarrier& barrier) = 0;

        /// The two halves of a resource changing queues (see BufferQueueTransfer): the release on the
        /// queue it leaves, the acquire on the queue that takes it, into the transfer's dst state.
        /// Queued like barriers.
        virtual void QueueRelease(const BufferQueueTransfer& transfer) = 0;
        virtual void QueueRelease(const ImageQueueTransfer& transfer) = 0;
        virtual void QueueAcquire(const BufferQueueTransfer& transfer) = 0;
        virtual void QueueAcquire(const ImageQueueTransfer& transfer) = 0;

        /// Submits all queued barriers to the command list in a single batched call.
        virtual void FlushBarriers() = 0;

        /// Opens a dynamic render pass. Attachments, load/store actions, render area
        /// and (optionally) resolve / shading-rate / multiview are all carried in @a info.
        /// Must be paired with EndRenderPass before submitting the command list or
        /// beginning another render pass. No VkRenderPass / VkFramebuffer object is
        /// implied — backends use vkCmdBeginRendering or ID3D12GraphicsCommandList4::BeginRenderPass.
        virtual void BeginRenderPass(const RenderPassBeginInfo& info) = 0;

        /// Closes the render pass opened by the previous BeginRenderPass, triggering
        /// any pending StoreOp / resolve work declared at BeginRenderPass time.
        virtual void EndRenderPass() = 0;

        /// Clears a color render-target view or a depth-stencil view (see @a ImageClearRequest::m_clearValue).
        virtual void ClearRenderTarget(const ImageClearRequest& request) = 0;

        /// Clears an image UAV (uint or float clear value per @a ImageClearRequest::m_clearValue).
        virtual void ClearUnorderedAccess(const ImageClearRequest& request) = 0;

        /// Clears a buffer UAV (uint or float clear value per @a BufferClearRequest::m_clearValue).
        virtual void ClearUnorderedAccess(const BufferClearRequest& request) = 0;

        /// Hints that the image contents need not be preserved (backend may no-op if unsupported).
        virtual void DiscardImage(const Image& image) = 0;

        /// Defines the submit range for a CommandList
        /// Note: the default is 0 items, which disables validation for items submitted outside of the framegraph
        struct SubmitRange
        {
            // the zero-based start index of the range
            uint32_t m_startIndex = 0;

            // the end index of the range
            // Note: this is an exclusive index, meaning submitted item indices should be less than this index
            uint32_t m_endIndex = 0;

            // returns the number of items in the range
            uint32_t GetCount() const { return m_endIndex - m_startIndex; }
        };

        /// Sets the submit range for this command list
        void SetSubmitRange(const SubmitRange& submitRange) { m_submitRange = submitRange; }
        
        /// Gets the submit range for this command list
        const SubmitRange& GetSubmitRange() const { return m_submitRange; }

        /// Validates a submit index against the range for this command list, and tracks the total number of submits
        void ValidateSubmitIndex(uint32_t submitIndex);

        /// Validates the total number of submits against the expected number
        /// void ValidateTotalSubmits(const ScopeProducer* scopeProducer);

        /// Resets the total number of submits
        void ResetTotalSubmits() { m_totalSubmits = 0; }

        /// Default value of shading rate combinator operations.
        static const ShadingRateCombinators DefaultShadingRateCombinators;

        /// Sets the Per-Draw shading rate value. This rate will be used for all subsequent draw calls of this command list.
        /// Combinators can also be specified as part of setting the rate. For ShadingRateCombinators = { Op1, Op2 },
        /// the final value is calculated as Op2(Op1(PerDraw, PerPrimitive), PerRegion)
        virtual void SetFragmentShadingRate(
            ShadingRate rate,
            const ShadingRateCombinators& combinators = DefaultShadingRateCombinators) = 0;

    protected:
        /// Updates the tracked resource state after a barrier. For use by backend implementations.
        static void SetResourceState(Buffer& buffer, ResourceState state);
        static void SetResourceState(Image& image, const ImageSubresourceRange& range, ResourceState state);

    private:
        SubmitRange m_submitRange;
        uint32_t m_totalSubmits = 0;
    };

    inline void CommandList::ValidateSubmitIndex([[maybe_unused]] uint32_t submitIndex)
    {
        if (m_submitRange.GetCount())
        {
            ASSERT((submitIndex >= m_submitRange.m_startIndex) && (submitIndex < m_submitRange.m_endIndex),
                "Submit index {} is not in the valid submission range for this CommandList ({}, {}). "
                "Call FrameGraphExecuteContext::GetSubmitRange() to retrieve the range when submitting items to the CommandList.",
                submitIndex,
                m_submitRange.m_startIndex,
                m_submitRange.m_endIndex - 1);

            m_totalSubmits++;
        }
    }
}