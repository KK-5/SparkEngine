#include "InputRouterSystem.h"

#include <EASTL/algorithm.h>

#include <Service/Service.h>

#include <ECS/Common.h>
#include <ECS/WorldContext.h>

#include <Input/InputEventQueue.h>
#include <Input/Bus/InputEventBus.h>

#include <UI/UIBaseSystem.h>

namespace Spark::UI
{
    using namespace Spark::Input;

    namespace
    {
        struct GameplayTarget
        {
            InputBusId id;
            InputOwner owner;
        };

        constexpr GameplayTarget kGameplayTargets[] = {
            { InputBusId::Editor, InputOwner::Editor },
            { InputBusId::Game,   InputOwner::Game   },
        };

        uint8_t OwnerBits(InputOwner owner)
        {
            return static_cast<uint8_t>(owner);
        }

        bool HasOwner(InputOwner set, InputOwner target)
        {
            return (OwnerBits(set) & OwnerBits(target)) != 0;
        }

        InputOwner AddOwner(InputOwner set, InputOwner target)
        {
            return static_cast<InputOwner>(OwnerBits(set) | OwnerBits(target));
        }

        InputOwner RemoveOwner(InputOwner set, InputOwner target)
        {
            return static_cast<InputOwner>(OwnerBits(set) & ~OwnerBits(target));
        }

        size_t MouseButtonIndex(MouseButton button)
        {
            switch (button)
            {
                case MouseButton::Left:   return 0;
                case MouseButton::Right:  return 1;
                case MouseButton::Middle: return 2;
            }
            return 3;
        }

        bool IsMouseCapturedByUI()
        {
            auto* ui = Service<UIBaseSystem>::Get();
            return ui && ui->WantCaptureMouse();
        }

        bool IsKeyboardCapturedByUI()
        {
            auto* ui = Service<UIBaseSystem>::Get();
            return ui && ui->WantCaptureKeyboard();
        }
    }

    void InputRouterSystem::InitInternal()
    {
        m_mouseOwner.fill(InputOwner::None);
        m_keyOwner.fill(InputOwner::None);
        m_events.clear();

        TickBus::Handler::BusConnect();
    }

    void InputRouterSystem::ShutdownInternal()
    {
        TickBus::Handler::BusDisconnect();

        m_mouseOwner.fill(InputOwner::None);
        m_keyOwner.fill(InputOwner::None);
        m_events.clear();
    }

    void InputRouterSystem::OnTick(const FrameTime& /*time*/)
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

        m_events.clear();
        m_events.swap(queue.m_events);

        for (const InputEvent& event : m_events)
        {
            Route(event);
        }
    }

    void InputRouterSystem::Route(const InputEvent& event)
    {
        switch (event.type)
        {
            case InputEventType::MouseButton:
                RouteMouseButtonEvent(eastl::get<MouseButtonEvent>(event.data));
                break;
            case InputEventType::MouseCursorPos:
                RouteMouseCursorPosEvent(eastl::get<MouseCursorPosEvent>(event.data));
                break;
            case InputEventType::MouseScroll:
                RouteMouseScrollEvent(eastl::get<MouseScrollEvent>(event.data));
                break;
            case InputEventType::Keyboard:
                RouteKeyboardEvent(eastl::get<KeyboardEvent>(event.data));
                break;
            case InputEventType::WindowClose:
                InputEventBus::Broadcast(&InputEventBus::Events::OnWindowCloseEvnet);
                break;
            case InputEventType::WindowResize:
                InputEventBus::Broadcast(&InputEventBus::Events::OnWindowResizeEvent,
                    eastl::get<WindowResizeEvent>(event.data));
                break;
        }
    }

    void InputRouterSystem::RouteMouseButtonEvent(const MouseButtonEvent& event)
    {
        const size_t buttonIndex = MouseButtonIndex(event.button);
        if (buttonIndex >= m_mouseOwner.size())
        {
            return;
        }

        const bool captured = IsMouseCapturedByUI();

        // Phase 1: UI still receives its input from ImGui_ImplGlfw, so the router only
        // dispatches to the gameplay targets. UI addresses join routing once the ImGui
        // backend's input callbacks are removed.
        for (const GameplayTarget& target : kGameplayTargets)
        {
            if (event.state == InputState::Release)
            {
                if (!HasOwner(m_mouseOwner[buttonIndex], target.owner))
                {
                    continue;
                }

                InputEventBus::Event(target.id, &InputEventBus::Events::OnMouseButtonEvent, event);
                m_mouseOwner[buttonIndex] = RemoveOwner(m_mouseOwner[buttonIndex], target.owner);
            }
            else
            {
                if (captured)
                {
                    continue;
                }

                InputEventBus::Event(target.id, &InputEventBus::Events::OnMouseButtonEvent, event);
                m_mouseOwner[buttonIndex] = AddOwner(m_mouseOwner[buttonIndex], target.owner);
            }
        }
    }

    void InputRouterSystem::RouteMouseCursorPosEvent(const MouseCursorPosEvent& event)
    {
        const bool captured = IsMouseCapturedByUI();

        for (const GameplayTarget& target : kGameplayTargets)
        {
            const bool owned = eastl::any_of(m_mouseOwner.begin(), m_mouseOwner.end(),
                [&target](InputOwner owner) { return HasOwner(owner, target.owner); });

            if (!captured || owned)
            {
                InputEventBus::Event(target.id, &InputEventBus::Events::OnMouseCursorPosEvent, event);
            }
        }
    }

    void InputRouterSystem::RouteMouseScrollEvent(const MouseScrollEvent& event)
    {
        if (IsMouseCapturedByUI())
        {
            return;
        }

        for (const GameplayTarget& target : kGameplayTargets)
        {
            InputEventBus::Event(target.id, &InputEventBus::Events::OnMouseScrollEvent, event);
        }
    }

    void InputRouterSystem::RouteKeyboardEvent(const KeyboardEvent& event)
    {
        if (event.button == Key::Invalid)
        {
            return;
        }

        const size_t keyIndex = static_cast<size_t>(event.button);
        if (keyIndex >= m_keyOwner.size())
        {
            return;
        }

        const bool captured = IsKeyboardCapturedByUI();

        for (const GameplayTarget& target : kGameplayTargets)
        {
            switch (event.state)
            {
                case InputState::Press:
                    if (!captured)
                    {
                        InputEventBus::Event(target.id, &InputEventBus::Events::OnKeyboardEvent, event);
                        m_keyOwner[keyIndex] = AddOwner(m_keyOwner[keyIndex], target.owner);
                    }
                    break;
                case InputState::Repeat:
                    if (HasOwner(m_keyOwner[keyIndex], target.owner))
                    {
                        InputEventBus::Event(target.id, &InputEventBus::Events::OnKeyboardEvent, event);
                    }
                    break;
                case InputState::Release:
                    if (HasOwner(m_keyOwner[keyIndex], target.owner))
                    {
                        InputEventBus::Event(target.id, &InputEventBus::Events::OnKeyboardEvent, event);
                        m_keyOwner[keyIndex] = RemoveOwner(m_keyOwner[keyIndex], target.owner);
                    }
                    break;
            }
        }
    }
}
