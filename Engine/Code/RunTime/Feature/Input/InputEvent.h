#pragma once

#include <EASTL/variant.h>

namespace Spark::Input
{
    enum class InputDevivce
    {
        Invalid,
        Mouse,
        Keyboard
    };

    enum class InputState
    {
        Press,
        Release,
        Repeat
    };

    enum class InputMode
    {
        Invalid,
        Shift,
        Control,
        Alt
    };

    enum class MouseButton
    {
        Left,
        Right,
        Middle,
    };

    enum class Key
    {
        Invalid,
        AlphanumericA,
        AlphanumericD,
        AlphanumericE,
        AlphanumericQ,
        AlphanumericR,
        AlphanumericS,
        AlphanumericW,
        Space,
        Count
    };

    struct MouseButtonEvent
    {
        MouseButton button;
        InputState  state;
        InputMode   mode;
        float       xPos = 0.f;
        float       yPos = 0.f;
    };

    struct MouseCursorPosEvent
    {
        float xPos, yPos;
    };

    struct MouseScrollEvent
    {
        float xOffset, yOffset;
    };

    struct KeyboardEvent
    {
        Key        button;
        InputState state;
        InputMode  mode;
    };

    struct WindowCloseEvent
    {
    };

    struct WindowResizeEvent
    {
        int width, height;
    };

    enum class InputEventType
    {
        MouseButton,
        MouseCursorPos,
        MouseScroll,
        Keyboard,
        WindowClose,
        WindowResize,
    };

    struct InputEvent
    {
        InputEventType type = InputEventType::MouseButton;
        eastl::variant<
            MouseButtonEvent,
            MouseCursorPosEvent,
            MouseScrollEvent,
            KeyboardEvent,
            WindowCloseEvent,
            WindowResizeEvent> data;
    };
}