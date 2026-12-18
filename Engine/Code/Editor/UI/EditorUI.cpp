#include "EditorUI.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <Log/ILogSystem.h>

#include <Feature/AntiAliasing/Components.h>
#include <Render/Feature/NRD/DenoisingSettings.h>
#include <Render/View/ViewportRenderSettings.h>

#include "Private/EditorTheme.h"
#include "Private/ImGuiInput.h"
#include "Private/ProjectSettingsPanel.h"

namespace Editor
{
    using namespace Spark;

    void EditorUI::InitInternal()
    {
        Spark::UI::SparkImGui::InitInternal();
        Theme::Apply();

        auto& world = *WorldExecuteContext::Current();
        // An entity outside the scene hierarchy survives opening or clearing the scene.
        m_renderSettingsEntity = world.CreateEntity();
        world.Add<Render::ViewportRenderSettings>(m_renderSettingsEntity);
        world.Add<AntiAliasing::AntiAliasingSettings>(m_renderSettingsEntity);
        world.Add<Render::DenoisingSettings>(m_renderSettingsEntity);

        m_dockLayoutInit = false;
        m_menuBar = eastl::make_unique<MenuBar>();
        m_toolbar = eastl::make_unique<Toolbar>();
        m_bottomPanel = eastl::make_unique<BottomPanel>();
        m_sceneView = eastl::make_unique<SceneView>();
        m_inspector = eastl::make_unique<Inspector>();
        m_componentView = eastl::make_unique<ComponentView>();
        m_materialWindow = eastl::make_unique<MaterialWindow>();
        m_fileDialog = eastl::make_unique<FileDialog>();
        m_welcomeScreen = eastl::make_unique<WelcomeScreen>(m_windowChrome);

        Spark::Input::InputEventBus::Handler::BusConnect(Spark::Input::InputBusId::EditorUI);
    }

    void EditorUI::ShutdownInternal()
    {
        if (auto* world = WorldExecuteContext::Current(); world && world->Valid(m_renderSettingsEntity))
        {
            world->DestoryEntity(m_renderSettingsEntity);
        }
        m_renderSettingsEntity = NullEntity;

        if (Spark::Input::InputEventBus::Handler::BusIsConnectedId(Spark::Input::InputBusId::EditorUI))
        {
            Spark::Input::InputEventBus::Handler::BusDisconnect(Spark::Input::InputBusId::EditorUI);
        }

        Spark::UI::SparkImGui::ShutdownInternal();
    }

    void EditorUI::SetupDefaultLayout(ImGuiID dockspaceId)
    {
        if (!m_dockLayoutInit) {
            ImGui::DockBuilderRemoveNode(dockspaceId);
            ImGui::DockBuilderAddNode(dockspaceId, ImGuiDockNodeFlags_DockSpace);
            ImGui::DockBuilderSetNodeSize(dockspaceId, ImGui::GetMainViewport()->WorkSize);
            
            // 分割 DockSpace
            ImGuiID dockMain = dockspaceId;
            ImGuiID dockRight = ImGui::DockBuilderSplitNode(dockMain, ImGuiDir_Right, 0.25f, nullptr, &dockMain);
            ImGuiID dockRightTop = ImGui::DockBuilderSplitNode(dockRight, ImGuiDir_Up, 0.45f, nullptr, &dockRight);
            ImGuiID dockRightDown = dockRight;
            ImGuiID dockBottom = ImGui::DockBuilderSplitNode(dockMain, ImGuiDir_Down, 0.25f, nullptr, &dockMain);

            ImGui::DockBuilderDockWindow("Scene View", dockMain);
            ImGui::DockBuilderDockWindow("Inspector", dockRightTop);
            ImGui::DockBuilderDockWindow("Component View", dockRightDown);
            ImGui::DockBuilderDockWindow("Browser", dockBottom);

            // Hide tab bar on all leaf dock nodes — no tab bar, no triangle
            for (ImGuiID id : {dockMain, dockRightTop, dockRightDown, dockBottom}) {
                if (ImGuiDockNode* node = ImGui::DockBuilderGetNode(id)) {
                    node->LocalFlags |= ImGuiDockNodeFlags_NoTabBar;
                }
            }

            ImGui::DockBuilderFinish(dockspaceId);

            m_dockLayoutInit = true;
        }
    }

    void EditorUI::DrawUI()
    {
        // Every panel below reads assets; the preload this drives is what makes that safe.
        if (!m_welcomeScreen->IsDismissed())
        {
            m_welcomeScreen->Draw();
            return;
        }

        ImGuiViewport* viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(viewport->WorkPos);
        ImGui::SetNextWindowSize(viewport->WorkSize);
        ImGui::SetNextWindowViewport(viewport->ID);
        
        ImGuiWindowFlags window_flags = ImGuiWindowFlags_MenuBar | ImGuiWindowFlags_NoDocking;
        window_flags |= ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove;
        window_flags |= ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus;
        
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        // Read at Begin for the menu bar's height and at BeginMenuBar for its text: the
        // mockup's bar is 30 tall, the style's frame is 20.
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(Theme::Px(10.f), Theme::Px(9.f)));
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0,0,0,0));
        ImGui::Begin("Main Window", nullptr, window_flags);

        m_menuBar->Draw(m_windowChrome, m_projectSettingsOpen);
        ImGui::PopStyleVar();

        auto& world = *WorldExecuteContext::Current();
        auto& viewportSettings = world.Get<Render::ViewportRenderSettings>(m_renderSettingsEntity);
        viewportSettings.m_mode = m_toolbar->Draw(viewportSettings.m_mode);

        // The splitters between docked panels paint with Separator; this makes them the gap.
        ImGui::PushStyleColor(ImGuiCol_Separator, Theme::kAppBg);
        ImGuiID dockspaceId = ImGui::GetID("DockSpace");
        ImGui::DockSpace(dockspaceId, ImVec2(0.0f, 0.0f), ImGuiDockNodeFlags_PassthruCentralNode | ImGuiDockNodeFlags_AutoHideTabBar);
        SetupDefaultLayout(dockspaceId);
        ImGui::PopStyleColor();

        ImGui::End();
        ImGui::PopStyleVar(3);
        ImGui::PopStyleColor();

        m_bottomPanel->Draw();
        m_sceneView->Draw();
        m_inspector->Draw();
        m_componentView->Draw();
        m_materialWindow->Draw();
        if (m_projectSettingsOpen)
        {
            auto& antiAliasingSettings = world.Get<AntiAliasing::AntiAliasingSettings>(m_renderSettingsEntity);
            auto& denoisingSettings = world.Get<Render::DenoisingSettings>(m_renderSettingsEntity);
            DrawProjectSettings(m_projectSettingsOpen, antiAliasingSettings, denoisingSettings, m_renderSettingsEntity);
        }
        m_fileDialog->Draw();
    }

    Math::Vector2Int EditorUI::GetFrameBufferSize() const
    {
        ImGuiWindow* window = ImGui::FindWindowByName("Scene View");
        if (window && window->DockNode)
        {
            const Math::Vector2Int size(static_cast<int>(window->DockNode->Size.x),
                                        static_cast<int>(window->DockNode->Size.y));
            if (size.x > 0 && size.y > 0)
            {
                m_lastFrameBufferSize = size;
            }
        }

        return m_lastFrameBufferSize;
    }

    Math::Vector2Int EditorUI::GetFrameBufferPos() const
    {
        ImGuiWindow* window = ImGui::FindWindowByName("Scene View");
        if (window && window->DockNode)
        {
            ImVec2 dockPos = window->DockNode->Pos;
            return Math::Vector2Int(static_cast<int>(dockPos.x), static_cast<int>(dockPos.y));
        }

        return Math::Vector2Int(0, 0);
    }

    bool EditorUI::WantCaptureMouse() const
    {
        // The scene is drawn into an imgui window too, so io.WantCaptureMouse is true over it
        // as well. That window is the single exception -- and whether the cursor is really on
        // it, rather than on something floating above it, is imgui's answer to give.
        if (m_sceneView->IsHovered())
        {
            return false;
        }
        return ImGui::GetIO().WantCaptureMouse;
    }

    namespace
    {
        bool IsInputDown(Spark::Input::InputState state)
        {
            return state != Spark::Input::InputState::Release;
        }

        void SyncInputModifiers(Spark::Input::InputMode mode)
        {
            ImGuiIO& io = ImGui::GetIO();
            io.AddKeyEvent(ImGuiMod_Shift, mode == Spark::Input::InputMode::Shift);
            io.AddKeyEvent(ImGuiMod_Ctrl, mode == Spark::Input::InputMode::Control);
            io.AddKeyEvent(ImGuiMod_Alt, mode == Spark::Input::InputMode::Alt);
        }
    }

    void EditorUI::OnMouseButtonEvent(Spark::Input::MouseButtonEvent event)
    {
        SyncInputModifiers(event.mode);
        const ImGuiMouseButton button = ImGuiInput::ToImGuiMouseButton(event.button);
        if (button < ImGuiMouseButton_COUNT)
        {
            ImGui::GetIO().AddMouseButtonEvent(button, IsInputDown(event.state));
        }
    }

    void EditorUI::OnMouseCursorPosEvent(Spark::Input::MouseCursorPosEvent event)
    {
        ImGui::GetIO().AddMousePosEvent(event.xPos, event.yPos);
    }

    void EditorUI::OnMouseScrollEvent(Spark::Input::MouseScrollEvent event)
    {
        ImGui::GetIO().AddMouseWheelEvent(event.xOffset, event.yOffset);
    }

    void EditorUI::OnKeyboardEvent(Spark::Input::KeyboardEvent event)
    {
        SyncInputModifiers(event.mode);
        const ImGuiKey key = ImGuiInput::ToImGuiKey(event.button);
        if (key != ImGuiKey_None)
        {
            ImGui::GetIO().AddKeyEvent(key, IsInputDown(event.state));
        }
    }
}
