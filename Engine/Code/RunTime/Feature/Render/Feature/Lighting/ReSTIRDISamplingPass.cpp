#include "ReSTIRDISamplingPass.h"

#include "ReSTIRDIReservoir.h"

#include <Binding/Geometry/GeometryBinding.h>
#include <Binding/Instance/InstanceBinding.h>
#include <Binding/Material/MaterialBinding.h>
#include <Binding/Scene/SceneBinding.h>
#include <Binding/View/ViewBinding.h>
#include <Geometry/MeshGeometry.h>
#include <Log/ILogSystem.h>
#include <Pass/ComputePass.h>
#include <RayTracing/RayTracingScene.h>
#include <ReGIR/ReGIRParameters.h>
#include <Resource/AssetManagerInterface.h>
#include <Resource/Shader/ShaderAsset.h>
#include <RHI/Resource/Buffer/BufferViewDescriptor.h>
#include <View/MainView.h>
#include <View/ViewTags.h>

namespace Spark::Render
{
    namespace
    {
        constexpr uint32_t ReGIRSlotsPerCell = 64;
        // ReGIRLightSlot in ReGIRParameters.hlsli.
        constexpr uint32_t ReGIRLightSlotStride = 2 * sizeof(uint32_t) + sizeof(float);
    }

    void ReSTIRDISamplingPass::SetUp(PassContext& ctx)
    {
        auto* assets = Service<Resource::AssetManager>::Get();
        ASSERT(assets, "AssetManager is unregister.");
        if (assets == nullptr)
        {
            return;
        }
        const auto shader = assets->LoadAsset<Resource::ShaderAsset>(
            Resource::AssetId::Of<Resource::ShaderAsset>("engine://Shaders/Lighting/ReSTIRDISampling.hlsl"));
        if (!shader)
        {
            LOG_ERROR("[ReSTIRDISamplingPass] Failed to load shader ReSTIRDISampling.hlsl.");
            return;
        }

        SPARK_COMPUTE_PASS(ctx, "ReSTIRDISamplingPass")
            .Queue(RHI::HardwareQueueClass::Graphics)
            .ComputeShader(shader)
            .Build([](ComputePassScopes& p)
            {
                const auto size = p.GetRenderSize();
                if (size.x <= 0 || size.y <= 0)
                {
                    return;
                }

                // Created before readiness is known: a reader of last frame's copy runs only
                // while this pass creates the images (LinkPreviousFrameReads asserts otherwise).
                const auto width = static_cast<uint32_t>(size.x);
                const auto height = static_cast<uint32_t>(size.y);
                p.CreateImage(ReSTIRDIReservoirs::FinalSample,
                    ReSTIRDIReservoirs::FinalSampleDescriptor(width, height));
                p.CreateImage(ReSTIRDIReservoirs::FinalWeights,
                    ReSTIRDIReservoirs::FinalWeightsDescriptor(width, height));

                auto& rhiContext = *RHI::RHIExecuteContext::Current();
                const ViewIndex* viewRow = FindFirstViewComponent<MainViewTag, ViewIndex>(rhiContext);
                if (viewRow == nullptr)
                {
                    // Without a g_Views row there is no G-buffer mapping to sample against.
                    return;
                }

                p.ImportShared<ViewBufferTag>(RHI::AttachmentId("Views"));
                // Import independently: a missing startup resource must not prevent the
                // remaining imports from being registered this frame.
                const bool hasLights = p.ImportShared<LightBufferTag>(RHI::AttachmentId("SceneLights"));
                const bool hasLocalLights = p.ImportShared<ActiveLocalLightSlotBufferTag>(RHI::AttachmentId("ActiveLocalLightSlots"));
                const bool hasDirectionalLights = p.ImportShared<DirectionalLightSlotBufferTag>(RHI::AttachmentId("DirectionalLightSlots"));
                const bool hasScene = p.ImportShared<RayTracingSceneTag>(RHI::AttachmentId("LightingScene"));
                const bool hasInstances = p.ImportShared<InstancePoolTag>(RHI::AttachmentId("LightingInstances"));
                const bool hasGeometry = p.ImportShared<GeometryPoolTag>(RHI::AttachmentId("LightingGeometry"));
                const bool hasMesh = p.ImportShared<MeshGeometryPoolTag>(RHI::AttachmentId("LightingMesh"));
                const bool hasMaterials = p.ImportShared<MaterialPoolTag>(RHI::AttachmentId("LightingMaterials"));
                p.ImportSharedSet<MaterialTextureTag>(RHI::AttachmentId("MaterialTextures"));

                const RHI::AttachmentId parametersName("ReGIRParameters");
                const bool hasReGIRParameters = p.ImportShared<ReGIRParameterBufferTag>(parametersName);
                const bool ready = hasLights && hasLocalLights && hasDirectionalLights && hasScene
                    && hasInstances && hasGeometry && hasMesh && hasMaterials && hasReGIRParameters;

                auto scope = p.Scope();
                scope.ReadBuffer(RHI::AttachmentId("Views"));
                scope.ReadImage(RHI::AttachmentId("GBufferNormal"))
                    .Bind(RHI::InputName("g_GBufferNormal"));
                scope.ReadImage(RHI::AttachmentId("GBufferSurface"))
                    .Bind(RHI::InputName("g_GBufferSurface"));
                scope.ReadImage(RHI::AttachmentId("GBufferBaseColor"))
                    .Bind(RHI::InputName("g_GBufferBaseColor"));
                scope.ReadImage(RHI::AttachmentId("SceneDepth")).Format(RHI::Format::R32_FLOAT)
                    .Bind(RHI::InputName("g_Depth"));
                scope.ReadImage(RHI::AttachmentId("GBufferGeometricNormal"))
                    .Bind(RHI::InputName("g_GBufferGeometricNormal"));
                scope.ReadImage(RHI::AttachmentId("GBufferShadowOriginOffset"))
                    .Bind(RHI::InputName("g_GBufferShadowOriginOffset"));
                if (ready)
                {
                    scope.ReadBuffer(RHI::AttachmentId("SceneLights"));
                    scope.ReadBuffer(RHI::AttachmentId("ActiveLocalLightSlots"));
                    scope.ReadBuffer(RHI::AttachmentId("DirectionalLightSlots"));
                    scope.ReadAccelerationStructure(RHI::AttachmentId("LightingScene"));
                    scope.ReadBuffer(RHI::AttachmentId("LightingInstances"));
                    scope.ReadBuffer(RHI::AttachmentId("LightingGeometry"));
                    scope.ReadBuffer(RHI::AttachmentId("LightingMesh"));
                    scope.ReadBuffer(RHI::AttachmentId("LightingMaterials"));
                    // One read for every emissive mesh sample; a compute pass reads at its
                    // fixed stage, so no .Stage here.
                    scope.ReadSet(RHI::AttachmentId("MaterialTextures"));

                    const auto parameters = FindReadyResource<ReGIRParameterBufferTag>(rhiContext);
                    const uint32_t slotCount = rhiContext.Get<ReGIRCellCount>(parameters).m_count * ReGIRSlotsPerCell;
                    scope.ReadBuffer(parametersName);
                    scope.ReadBuffer(RHI::AttachmentId("ReGIRLightSlots"))
                        .View(RHI::BufferViewDescriptor::CreateStructured(0, slotCount, ReGIRLightSlotStride))
                        .Bind(RHI::InputName("g_ReGIRLightSlots"));
                }
                scope.WriteImage(ReSTIRDIReservoirs::FinalSample)
                    .Bind(RHI::InputName("g_ReservoirSample"));
                scope.WriteImage(ReSTIRDIReservoirs::FinalWeights)
                    .Bind(RHI::InputName("g_ReservoirWeights"));
                scope.Sampler(RHI::InputName("g_MaterialSampler"), RHI::SamplerState::Create(
                    RHI::FilterMode::Linear, RHI::FilterMode::Linear, RHI::AddressMode::Wrap));
                scope.Constant(RHI::InputName("viewIndex"), viewRow->m_index);
                scope.Constant(RHI::InputName("lightingReady"), ready ? 1u : 0u);
                scope.Constant(RHI::InputName("reGIRSlotsPerCell"), ReGIRSlotsPerCell);
                // The dispatch covers this many threads, not groups: the group count follows
                // the shader's 8x8 and the tail is bounds-checked there.
                scope.Dispatch(width, height);
                scope.Close();
            })
            .Finalize();
    }
}
