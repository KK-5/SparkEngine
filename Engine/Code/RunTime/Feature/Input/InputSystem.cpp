#include "InputSystem.h"

#include <ECS/Common.h>

#include "GLFWCaptureSystem.h"
#include "InputEventQueue.h"

namespace Spark::Input
{
    void InputSystem::InitInternal()
    {
        if (auto* world = WorldExecuteContext::Current())
        {
            m_eventQueueEntity = world->CreateEntity("InputEventQueue");
            world->Add<InputEventQueue>(m_eventQueueEntity);
        }

        m_capturer = CreateSystem<GLFWCaptureSystem>();
        m_capturer->Init();

        TickBus::Handler::BusConnect();
    }

    void InputSystem::ShutdownInternal()
    {
        TickBus::Handler::BusDisconnect();

        if (auto* world = WorldExecuteContext::Current(); world && world->Valid(m_eventQueueEntity))
        {
            world->DestoryEntity(m_eventQueueEntity);
        }
        m_eventQueueEntity = NullEntity;
    }

    void InputSystem::OnTick(const FrameTime& /*time*/)
    {
        m_capturer->CaptureWindowEvent();
    }
}
