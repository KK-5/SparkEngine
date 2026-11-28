#include "ProjectSettingsPanel.h"

#include <imgui.h>

#include <Feature/AntiAliasing/Components.h>
#include <Reflection/TypeRegistry.h>

#include "EditorTheme.h"
#include "FieldWidgets.h"

namespace Editor
{
    namespace
    {
        void DrawAntiAliasing(Spark::AntiAliasing::AntiAliasingSettings& settings, Spark::Entity settingsEntity)
        {
            using namespace Spark;
            using AntiAliasing::AntiAliasingSettings;
            using AntiAliasing::TemporalAAComponent;

            ImGui::SeparatorText("Anti-Aliasing");
            const float width = ImGui::GetContentRegionAvail().x;

            int method = settings.m_method == AntiAliasingSettings::Method::TAA ? 1 : 0;
            const auto methodLabel = DrawFieldLabel(width, "Method");
            if (ImGui::Combo(methodLabel.c_str(), &method, "Off\0TAA\0"))
            {
                settings.m_method = method == 1 ? AntiAliasingSettings::Method::TAA : AntiAliasingSettings::Method::Off;
            }

            const bool taaDisabled = settings.m_method == AntiAliasingSettings::Method::Off;
            const MetaType type = TypeRegistry::GetContext().Resolve<TemporalAAComponent>();
            MetaAny parameters = type.from_void(&settings.m_temporalAA);
            const auto editEntity = static_cast<uint32_t>(settingsEntity);
            constexpr TypeId jitterSamplesId = "Jitter Samples"_hs;

            ImGui::BeginDisabled(taaDisabled);
            auto jitterSamples = type.data(jitterSamplesId);
            DrawFieldWidget(type, jitterSamplesId, jitterSamples, parameters, width, editEntity);
            ImGui::EndDisabled();

            if (ImGui::CollapsingHeader("Advanced"))
            {
                ImGui::BeginDisabled(taaDisabled);
                for (auto&& [id, field] : type.data())
                {
                    if (id != jitterSamplesId)
                    {
                        DrawFieldWidget(type, id, field, parameters, width, editEntity);
                    }
                }
                ImGui::EndDisabled();
            }
        }
    }

    void DrawProjectSettings(bool& open, Spark::AntiAliasing::AntiAliasingSettings& settings,
                             Spark::Entity settingsEntity)
    {
        Theme::Scoped style;
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Theme::Px(14.f), Theme::Px(12.f)));
        ImGui::SetNextWindowSize(ImVec2(Theme::Px(560.f), Theme::Px(300.f)), ImGuiCond_FirstUseEver);
        if (ImGui::Begin("Project Settings", &open, ImGuiWindowFlags_NoDocking))
        {
            if (ImGui::BeginTabBar("##ProjectSettingsTabs"))
            {
                if (ImGui::BeginTabItem("Rendering"))
                {
                    ImGui::TextDisabled("Applies to the current editor session.");
                    DrawAntiAliasing(settings, settingsEntity);
                    ImGui::EndTabItem();
                }
                ImGui::EndTabBar();
            }
        }
        ImGui::End();
        ImGui::PopStyleVar();
    }
}
