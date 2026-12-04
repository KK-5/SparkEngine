#pragma once

#include <EASTL/optional.h>
#include <EASTL/vector.h>

#include <Base.h>
#include <RHI/Context/RHIContext.h>

#include "PickingBus.h"

namespace Spark::RHI
{
    class BufferPool;
    class Device;
}

namespace Spark::Render
{
    class PassContext;

    //! Picks what a click points at: one compute pass traces one ray against this frame's TLAS
    //! and writes the hit's g_Instances slot; a copy puts that in a host-readable buffer, and the
    //! CPU reads it back frameCountMax - 1 frames later and tags the entity.
    //!
    //! No fence of its own: CommandQueueContext::End waits every frame for the fences of a frame
    //! that old, so a buffer a pick wrote is complete by then.
    class PickingSystem final : public PickingBus::Handler
    {
    public:
        void Init(RHI::RHIContext& rhiCtx);
        //! Registers the pick and its readback copy. After the ray tracing scene's own passes.
        void SetUp(PassContext& passContext);
        //! Latches this frame's request. Before the graph runs.
        void Update();
        //! Reads back what is due, tags the picked entity, and records what this frame traced.
        void EndFrame(RHI::RHIContext& rhiCtx);
        //! After the GPU is idle.
        void Shutdown(RHI::RHIContext& rhiCtx);

        //! What this frame traces and where its answer goes; the passes read these.
        bool               HasPick() const { return m_index != kNoIndex; }
        const PickRequest& GetRequest() const { return m_request; }
        RHI::RHIHandle     GetResultResource() const { return m_resultResource; }
        RHI::RHIHandle     GetReadbackResource() const { return m_readbacks[m_index]; }
        uint32_t           GetReadbackIndex() const { return m_index; }

        //! False when the trace declared nothing (no TLAS): the copy must not read back the
        //! previous trace's slot as if it were this one's.
        bool Traced() const { return m_traced; }
        void SetTraced() { m_traced = true; }

        // PickingBus::Handler
        void OnPickRequest(const PickRequest& request) override;

    private:
        static constexpr uint32_t kNoIndex = ~0u;
        static constexpr uint32_t kNoSlot  = ~0u;

        void Resolve(RHI::RHIContext& rhiCtx, uint32_t index);

        RHI::Device* m_device = nullptr;

        Ptr<RHI::BufferPool> m_resultPool;
        RHI::RHIHandle       m_resultResource = RHI::NullHandle;

        //! frameCountMax of them, so a pick's copy is read back frameCountMax - 1 frames later
        //! without colliding with a newer one.
        Ptr<RHI::BufferPool>          m_readbackPool;
        eastl::vector<RHI::RHIHandle> m_readbacks;
        eastl::vector<uint8_t>        m_awaiting;

        //! The request this frame's graph traces; kNoIndex when the frame picks nothing.
        PickRequest m_request {};
        uint32_t    m_index  = kNoIndex;
        bool        m_traced = false;

        //! The latest click until the next frame's Update latches it; a newer one replaces it.
        eastl::optional<PickRequest> m_pending;

        bool m_unsupportedWarned = false;
        bool m_importFailedWarned = false;
        bool m_mapFailedWarned = false;
    };
}
