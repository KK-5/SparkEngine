#pragma once

#include <imgui.h>

#include <Feature/Input/InputEvent.h>

namespace Editor::ImGuiInput
{
    //! Pure enum mappings from engine input types to Dear ImGui types. Event handling
    //! (press/release, modifier state, queue calls) stays in EditorUI.
    ImGuiMouseButton ToImGuiMouseButton(Spark::Input::MouseButton button);
    ImGuiKey ToImGuiKey(Spark::Input::Key key);
}
