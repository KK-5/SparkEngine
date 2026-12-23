#pragma once

#include <cstdint>

#include <EASTL/array.h>
#include <EASTL/vector.h>

#include <ECS/ISystem.h>
#include <Tick/TickBus.h>

#include <Input/InputEvent.h>

namespace Spark::UI
{
    //! Bit mask of the gameplay targets that received the press for an input.
    enum class InputOwner : uint8_t
    {
        None   = 0,
        Editor = 1u << 0,
        Game   = 1u << 1,
    };

    //! Single point that turns captured engine input into routed consumer events.
    //! It reads the InputEventQueue component from the world, queries UI capture state
    //! and dispatches to the consumer addresses of InputEventBus.
    class InputRouterSystem final : public ISystem,
                                    public TickBus::Handler
    {
    public:
        // ISystem
        void InitInternal() override;
        void ShutdownInternal() override;

        eastl::vector<HashString> Request() const override
        {
            return {"InputSystem"_hs, "UISystem"_hs};
        }

        HashString GetName() const override
        {
            return "InputRouterSystem"_hs;
        }

        // TickBus
        void OnTick(const FrameTime& time) override;

        inline unsigned int GetTickOrder() const override
        {
            return static_cast<unsigned int>(TickOrder::TICK_INPUT) + 1;
        }

    private:
        void Route(const Spark::Input::InputEvent& event);
        void RouteMouseButtonEvent(const Spark::Input::MouseButtonEvent& event);
        void RouteMouseCursorPosEvent(const Spark::Input::MouseCursorPosEvent& event);
        void RouteMouseScrollEvent(const Spark::Input::MouseScrollEvent& event);
        void RouteKeyboardEvent(const Spark::Input::KeyboardEvent& event);

        eastl::array<InputOwner, 3> m_mouseOwner{};
        eastl::array<InputOwner, static_cast<size_t>(Spark::Input::Key::Count)> m_keyOwner{};
        eastl::vector<Spark::Input::InputEvent> m_events;
    };
}
