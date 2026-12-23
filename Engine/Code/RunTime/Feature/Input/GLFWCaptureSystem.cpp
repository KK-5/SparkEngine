#include "GLFWCaptureSystem.h"

#include <EASTL/utility.h>

#include <ECS/WorldContext.h>
#include <Log/ILogSystem.h>
#include <Service/Service.h>

#include "../Window/IWindowSystem.h"

#include "InputEventQueue.h"

namespace Spark::Input
{
    namespace
    {
        template <typename EventT>
        void PushInputEvent(InputEventType type, EventT&& payload)
        {
            auto* world = WorldExecuteContext::Current();
            if (!world)
            {
                return;
            }

            auto view = world->GetView<InputEventQueue>();
            if (view.empty())
            {
                return;
            }

            InputEventQueue& queue = world->Get<InputEventQueue>(*view.begin());
            InputEvent event;
            event.type = type;
            event.data = eastl::forward<EventT>(payload);
            queue.m_events.push_back(eastl::move(event));
        }
    }

    void GLFWCaptureSystem::InitInternal()
    {
        using namespace Spark::Window;
        InputCaptureSystem::InitInternal();

        if (Service<IWindowSystem>::Get()->GetWindowBackend() != WindowBackend::GLFW)
        {
            ASSERT(false, "[GLFWCaptureSystem] The window backend does not match");
        }

        if (void* window = Service<IWindowSystem>::Get()->GetWindowHandle())
        {
            m_windowCache = static_cast<GLFWwindow*>(window);
        }
        ASSERT(m_windowCache, "[GLFWCaptureSystem] Get glfw window failed!");
        glfwSetWindowUserPointer(m_windowCache, this);

        CaptureMouseButtonEvent();
        CaptureMouseCursorPosEvent();
        CaptureMouseScrollEvent();
        CaptureKeyboardEvent();
        CaptureWindowCloseEvent();
        CaptureWindowResizeEvent();
    }

    void GLFWCaptureSystem::CaptureMouseButtonEvent()
    {
        glfwSetMouseButtonCallback(
            m_windowCache,
            [](GLFWwindow* window, int button, int action, int mods)
        {
            MouseButtonEvent event;
            event.button = s_mouseButtonMap[button];
            event.state  = s_inputStateMap[action];
            event.mode   = s_inputModMap.find(mods) != s_inputModMap.end() ? s_inputModMap[mods] : InputMode::Invalid;

            double x, y;
            glfwGetCursorPos(window, &x, &y);
            event.xPos = static_cast<float>(x);
            event.yPos = static_cast<float>(y);

            PushInputEvent(InputEventType::MouseButton, event);
        });
    }

    void GLFWCaptureSystem::CaptureMouseCursorPosEvent()
    {
        glfwSetCursorPosCallback(
            m_windowCache,
            [](GLFWwindow*, double x, double y)
        {
            MouseCursorPosEvent event;
            event.xPos = static_cast<float>(x);
            event.yPos = static_cast<float>(y);

            PushInputEvent(InputEventType::MouseCursorPos, event);
        });
    }

    void GLFWCaptureSystem::CaptureMouseScrollEvent()
    {
        glfwSetScrollCallback(
            m_windowCache,
            [](GLFWwindow*, double xOffset, double yOffset)
        {
            MouseScrollEvent event;
            event.xOffset = static_cast<float>(xOffset);
            event.yOffset = static_cast<float>(yOffset);

            PushInputEvent(InputEventType::MouseScroll, event);
        });
    }

    void GLFWCaptureSystem::CaptureKeyboardEvent()
    {
        glfwSetKeyCallback(
            m_windowCache,
            [](GLFWwindow*, int key, int, int action, int mods)
        {
            KeyboardEvent event;
            event.button = s_inputKeyMap.find(key) != s_inputKeyMap.end() ? s_inputKeyMap[key] : Key::Invalid;
            event.state  = s_inputStateMap[action];
            event.mode   = s_inputModMap.find(mods) != s_inputModMap.end() ? s_inputModMap[mods] : InputMode::Invalid;

            PushInputEvent(InputEventType::Keyboard, event);
        });
    }

    void GLFWCaptureSystem::CaptureWindowCloseEvent()
    {
        glfwSetWindowCloseCallback(
            m_windowCache,
            [](GLFWwindow*)
        {
            PushInputEvent(InputEventType::WindowClose, WindowCloseEvent{});
        });
    }

    void GLFWCaptureSystem::CaptureWindowResizeEvent()
    {
        glfwSetWindowSizeCallback(
            m_windowCache,
            [](GLFWwindow*, int width, int height)
        {
            WindowResizeEvent event;
            event.width = width;
            event.height = height;

            PushInputEvent(InputEventType::WindowResize, event);
        });
    }
}
