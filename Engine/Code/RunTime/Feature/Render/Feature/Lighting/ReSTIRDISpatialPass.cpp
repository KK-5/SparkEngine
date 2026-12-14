#include "ReSTIRDISpatialPass.h"

#include "ReSTIRDIReservoir.h"

#include <Binding/Material/MaterialBinding.h>
#include <Binding/Scene/SceneBinding.h>
#include <Binding/View/ViewBinding.h>
#include <Geometry/MeshGeometry.h>
#include <Log/ILogSystem.h>
#include <Pass/ComputePass.h>
#include <RayTracing/RayTracingScene.h>
#include <Resource/AssetManagerInterface.h>
#include <Resource/Shader/ShaderAsset.h>
#include <View/MainView.h>
#include <View/ViewTags.h>

namespace Spark::Render
{
    void ReSTIRDISpatialPass::SetUp(PassContext& ctx)
    {
        auto* assets = Service<Resource::AssetManager>::Get();
        ASSERT(assets, "AssetManager is unregister.");
        if (!assets)
        {
            return;
        }
        const auto shader = assets->LoadAsset<Resource::ShaderAsset>(
            Resource::AssetId::Of<Resource::ShaderAsset>("engine://Shaders/Lighting/ReSTIRDISpatial.hlsl"));
        if (!shader)
        {
            LOG_ERROR("[ReSTIRDISpatialPass] Failed to load shader ReSTIRDISpatial.hlsl.");
            return;
        }

        SPARK_COMPUTE_PASS(ctx, "ReSTIRDISpatialPass")
            .Queue(RHI::HardwareQueueClass::Graphics)
            .ComputeShader(shader)
            .Build([](ComputePassScopes& pass)
            {
                namespace Reservoirs = ReSTIRDIReservoirs;
                const auto size = pass.GetRenderSize();
                if (size.x <= 0 || size.y <= 0)
                {
                    return;
                }

                // Previous-frame readers require a current declaration even on a history reset.
                const auto width = static_cast<uint32_t>(size.x);
                const auto height = static_cast<uint32_t>(size.y);
                pass.CreateImage(Reservoirs::FinalSample, Reservoirs::SampleDescriptor(width, height));
                pass.CreateImage(Reservoirs::FinalWeights, Reservoirs::WeightsDescriptor(width, height));

                auto& context = *RHI::RHIExecuteContext::Current();
                const auto* view = FindFirstViewComponent<MainViewTag, ViewIndex>(context);
                if (!view)
                {
                    return;
                }

                const RHI::AttachmentId views("Views");
                const RHI::AttachmentId lights("SceneLights");
                const RHI::AttachmentId mesh("LightingMesh");
                const RHI::AttachmentId textures("MaterialTextures");
                const RHI::AttachmentId scene("LightingScene");
                pass.ImportShared<ViewBufferTag>(views);
                const bool hasLights = pass.ImportShared<LightBufferTag>(lights);
                const bool hasMesh = pass.ImportShared<MeshGeometryPoolTag>(mesh);
                pass.ImportSharedSet<MaterialTextureTag>(textures);
                const bool trace = kUseRayTracedBiasCorrection && pass.ImportShared<RayTracingSceneTag>(scene);

                auto scope = pass.Scope();
                scope.ReadBuffer(views);
                if (hasLights && hasMesh)
                {
                    scope.ReadBuffer(lights);
                    scope.ReadBuffer(mesh);
                    scope.ReadSet(textures);
                }
                if (trace)
                {
                    scope.ReadAccelerationStructure(scene);
                }
                scope.Sampler(RHI::InputName("g_MaterialSampler"), RHI::SamplerState::Create(
                    RHI::FilterMode::Linear, RHI::FilterMode::Linear, RHI::AddressMode::Wrap));
                scope.ReadImage(Reservoirs::TemporalSample).Bind(RHI::InputName("g_TemporalSample"));
                scope.ReadImage(Reservoirs::TemporalWeights).Bind(RHI::InputName("g_TemporalWeights"));
                scope.ReadImage(RHI::AttachmentId("SceneDepth")).Format(RHI::Format::R32_FLOAT)
                    .Bind(RHI::InputName("g_Depth"));
                scope.ReadImage(RHI::AttachmentId("GBufferNormal")).Bind(RHI::InputName("g_Normal"));
                scope.ReadImage(RHI::AttachmentId("GBufferSurface")).Bind(RHI::InputName("g_Surface"));
                scope.ReadImage(RHI::AttachmentId("GBufferBaseColor")).Bind(RHI::InputName("g_BaseColor"));
                scope.ReadImage(RHI::AttachmentId("GBufferGeometricNormal")).Bind(RHI::InputName("g_GeometricNormal"));
                scope.ReadImage(RHI::AttachmentId("GBufferShadowOriginOffset")).Bind(RHI::InputName("g_ShadowOriginOffset"));
                scope.WriteImage(Reservoirs::FinalSample).Bind(RHI::InputName("g_FinalSample"));
                scope.WriteImage(Reservoirs::FinalWeights).Bind(RHI::InputName("g_FinalWeights"));
                scope.Constant(RHI::InputName("viewIndex"), view->m_index);
                scope.Constant(RHI::InputName("lightsReady"), hasLights && hasMesh ? 1u : 0u);
                scope.Constant(RHI::InputName("useRayTracedCorrection"), trace ? 1u : 0u);
                scope.Dispatch(width, height);
                scope.Close();
            })
            .Finalize();
    }
}
