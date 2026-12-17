#include "ProjectSettingsPanel.h"

#include <EASTL/numeric_limits.h>
#include <imgui.h>

#include <Feature/AntiAliasing/Components.h>
#include <Reflection/TypeRegistry.h>
#include <Render/Feature/NRD/DenoisingSettings.h>

#include "EditorTheme.h"
#include "FieldWidgets.h"

namespace Editor
{
    namespace
    {
        constexpr ImGuiTreeNodeFlags kSettingsGroupFlags = ImGuiTreeNodeFlags_SpanAvailWidth
            | ImGuiTreeNodeFlags_FramePadding | ImGuiTreeNodeFlags_NoTreePushOnOpen;

        void DrawAntiAliasing(Spark::AntiAliasing::AntiAliasingSettings& settings, Spark::Entity settingsEntity,
                              float width, float indent)
        {
            using namespace Spark;
            using AntiAliasing::AntiAliasingSettings;
            using AntiAliasing::TemporalAAComponent;

            ImGui::SeparatorText("Anti-Aliasing");

            int method = settings.m_method == AntiAliasingSettings::Method::TAA ? 1 : 0;
            const auto methodLabel = DrawFieldLabel(width, "Method", indent);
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
            DrawFieldWidget(type, jitterSamplesId, jitterSamples, parameters, width, editEntity, indent);
            ImGui::EndDisabled();

            if (ImGui::TreeNodeEx("Advanced", kSettingsGroupFlags))
            {
                ImGui::BeginDisabled(taaDisabled);
                for (auto&& [id, field] : type.data())
                {
                    if (id != jitterSamplesId)
                    {
                        DrawFieldWidget(type, id, field, parameters, width, editEntity, 2.f * indent);
                    }
                }
                ImGui::EndDisabled();
            }
        }

        void DrawDenoising(Spark::Render::DenoisingSettings& settings, float width, float indent)
        {
            ImGui::PushID("Denoising");
            ImGui::SeparatorText("Denoising (NRD RELAX)");
            const float maxFloat = (eastl::numeric_limits<float>::max)();
            const float groupIndent = 2.f * indent;
            const auto drawFloat = [width](float labelIndent, const char* label, float& value, float speed,
                float minimum, float maximum, const char* format, const char* tooltip)
            {
                const auto id = DrawFieldLabel(width, label, labelIndent);
                ImGui::DragFloat(id.c_str(), &value, speed, minimum, maximum, format, ImGuiSliderFlags_AlwaysClamp);
                ImGui::SetItemTooltip("%s", tooltip);
            };

            drawFloat(indent, "Diffuse PrePass Radius (px)", settings.m_diffusePrepassBlurRadius, 0.5f, 0.f, maxFloat,
                "%.1f", "Spatial filtering before temporal accumulation. Zero disables it. The NRD SDK default is 30 px.");
            drawFloat(indent, "Specular PrePass Radius (px)", settings.m_specularPrepassBlurRadius, 0.5f, 0.f, maxFloat,
                "%.1f", "Pre-filters glossy lighting and its hit-distance guide. Zero disables it.");

            const auto iterationsId = DrawFieldLabel(width, "A-Trous Iterations", indent);
            ImGui::DragInt(iterationsId.c_str(), &settings.m_atrousIterations, 1.f, 2, 8, "%d", ImGuiSliderFlags_AlwaysClamp);
            ImGui::SetItemTooltip("Spatial-filter passes shared by diffuse and specular. More passes spread the filter farther.");

            if (ImGui::TreeNodeEx("Edge Stopping", kSettingsGroupFlags))
            {
                drawFloat(groupIndent, "Diffuse Luminance Phi", settings.m_diffusePhiLuminance, 0.05f, 0.f, maxFloat,
                    "%.2f", "Lower values reject larger luminance differences more strongly, preserving shadow edges.");
                drawFloat(groupIndent, "Specular Luminance Phi", settings.m_specularPhiLuminance, 0.05f, 0.f, maxFloat,
                    "%.2f", "Lower values preserve sharper highlights and reflection edges.");
                drawFloat(groupIndent, "Min Hit Distance Weight", settings.m_minHitDistanceWeight, 0.001f, 0.001f, 0.2f,
                    "%.3f", "Lower values reduce mixing between pixels with different hit distances in the PrePass.");
                drawFloat(groupIndent, "Depth Threshold", settings.m_depthThreshold, 0.0001f, 0.f, 1.f,
                    "%.4f", "Relative plane-distance tolerance for spatial filtering. 0.003 is 0.3 percent.");
                drawFloat(groupIndent, "Normal Lobe Fraction", settings.m_lobeAngleFraction, 0.01f, 0.f, 1.f,
                    "%.2f", "Controls how different surface normals can be before the spatial filter rejects a neighbor.");
                drawFloat(groupIndent, "Roughness Fraction", settings.m_roughnessFraction, 0.01f, 0.f, 1.f,
                    "%.2f", "Controls roughness-based sample rejection for specular lighting.");
                const auto roughnessId = DrawFieldLabel(width, "Roughness Edge Stopping", groupIndent);
                ImGui::Checkbox(roughnessId.c_str(), &settings.m_enableRoughnessEdgeStopping);
                const auto firefliesId = DrawFieldLabel(width, "Suppress Fireflies", groupIndent);
                ImGui::Checkbox(firefliesId.c_str(), &settings.m_enableAntiFirefly);
                ImGui::SetItemTooltip("Suppresses isolated bright outliers. Compare sharp highlights when enabling it.");
            }

            if (ImGui::TreeNodeEx("Temporal History", kSettingsGroupFlags))
            {
                drawFloat(groupIndent, "Diffuse History (s)", settings.m_diffuseHistorySeconds, 0.01f, 0.f, maxFloat,
                    "%.2f", "Longer history reduces diffuse noise but can react more slowly to changing light. Minimum one frame.");
                drawFloat(groupIndent, "Specular History (s)", settings.m_specularHistorySeconds, 0.01f, 0.f, maxFloat,
                    "%.2f", "Longer history stabilizes glossy lighting but can leave trails. Minimum one frame.");
                drawFloat(groupIndent, "Diffuse Fast History (s)", settings.m_diffuseFastHistorySeconds, 0.01f, 0.f, maxFloat,
                    "%.2f", "Tracks diffuse lighting changes. Limited to one frame minimum and the diffuse history maximum.");
                drawFloat(groupIndent, "Specular Fast History (s)", settings.m_specularFastHistorySeconds, 0.01f, 0.f, maxFloat,
                    "%.2f", "Tracks moving highlights. Limited to one frame minimum and the specular history maximum.");
                drawFloat(groupIndent, "Fast History Clamp Sigma", settings.m_fastHistoryClampingSigmaScale, 0.05f, 1.f, 3.f,
                    "%.2f", "Lower values constrain the long history more tightly to the fast history.");

                const auto historyFixId = DrawFieldLabel(width, "History Fix Frames", groupIndent);
                ImGui::DragInt(historyFixId.c_str(), &settings.m_historyFixFrames, 1.f, 0, 3, "%d", ImGuiSliderFlags_AlwaysClamp);
                ImGui::SetItemTooltip("Spatial reconstruction after history rejection. Kept below the shorter fast history.");
            }

            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + width - FieldInputWidth(width));
            if (ImGui::Button("Reset Denoising Defaults"))
            {
                settings = Spark::Render::DenoisingSettings{};
            }
            ImGui::PopID();
        }
    }

    void DrawProjectSettings(bool& open, Spark::AntiAliasing::AntiAliasingSettings& antiAliasing,
                             Spark::Render::DenoisingSettings& denoising, Spark::Entity settingsEntity)
    {
        Theme::Scoped style;
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Theme::Px(14.f), Theme::Px(12.f)));
        ImGui::SetNextWindowSize(ImVec2(Theme::Px(560.f), Theme::Px(300.f)), ImGuiCond_FirstUseEver);
        constexpr ImGuiWindowFlags windowFlags = ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_AlwaysVerticalScrollbar;
        if (ImGui::Begin("Project Settings", &open, windowFlags))
        {
            {
                Theme::ScopedFont font(Theme::Face::Bold, Theme::kSizeTitle);
                ImGui::TextUnformatted("Rendering");
            }
            ImGui::TextDisabled("Applies to the current editor session.");
            ImGui::Spacing();

            const ImGuiStyle& style = ImGui::GetStyle();
            const float width = ImGui::GetContentRegionAvail().x;
            // Match the label inset of an unframed tree node, including the arrow gutter.
            const float indent = ImGui::GetFontSize() + 2.f * style.FramePadding.x;
            ImGui::PushStyleVar(ImGuiStyleVar_SeparatorTextPadding, ImVec2(0.f, style.SeparatorTextPadding.y));
            DrawAntiAliasing(antiAliasing, settingsEntity, width, indent);
            ImGui::Spacing();
            DrawDenoising(denoising, width, indent);
            ImGui::PopStyleVar();
        }
        ImGui::End();
        ImGui::PopStyleVar();
    }
}
