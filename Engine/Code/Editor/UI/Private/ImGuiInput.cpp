#include "ImGuiInput.h"

namespace Editor::ImGuiInput
{
    ImGuiMouseButton ToImGuiMouseButton(Spark::Input::MouseButton button)
    {
        switch (button)
        {
            case Spark::Input::MouseButton::Left:   return ImGuiMouseButton_Left;
            case Spark::Input::MouseButton::Right:  return ImGuiMouseButton_Right;
            case Spark::Input::MouseButton::Middle: return ImGuiMouseButton_Middle;
        }
        return ImGuiMouseButton_COUNT;
    }

    ImGuiKey ToImGuiKey(Spark::Input::Key key)
    {
        switch (key)
        {
            case Spark::Input::Key::AlphanumericA: return ImGuiKey_A;
            case Spark::Input::Key::AlphanumericD: return ImGuiKey_D;
            case Spark::Input::Key::AlphanumericE: return ImGuiKey_E;
            case Spark::Input::Key::AlphanumericQ: return ImGuiKey_Q;
            case Spark::Input::Key::AlphanumericR: return ImGuiKey_R;
            case Spark::Input::Key::AlphanumericS: return ImGuiKey_S;
            case Spark::Input::Key::AlphanumericW: return ImGuiKey_W;
            case Spark::Input::Key::Space:         return ImGuiKey_Space;
            case Spark::Input::Key::Invalid:       break;
        }
        return ImGuiKey_None;
    }
}
