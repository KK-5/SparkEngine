#include "CameraViewSystem.h"

#include <cmath>

#include <EASTL/fixed_vector.h>

#include <ECS/Common.h>
#include <CoreComponents/Tags.h>
#include <Log/ILogSystem.h>

#include <Feature/Camera/Components.h>
#include <Feature/AntiAliasing/Components.h>
#include <Feature/Bloom/Components.h>
#include <Feature/AmbientOcclusion/Components.h>
#include <Feature/ScreenSpaceReflection/Components.h>
#include <Feature/Tonemap/Components.h>
#include <Feature/PostProcess/Components.h>

#include "View.h"
#include "ViewComponents.h"
#include "ViewTags.h"
#include "ViewFactory.h"
#include "ViewportRenderSettings.h"

namespace Spark::Render
{
    namespace
    {
        //! Halton(2,3) in [-0.5, 0.5) pixels, converted to NDC. Starts at index 1: index 0 is
        //! the pixel centre in both bases. Pixel y runs down and NDC y up, hence the sign.
        Math::Vector2 TemporalJitter(uint64_t frameNumber, uint32_t sampleCount, const Math::Vector2Int& size)
        {
            const uint32_t index = static_cast<uint32_t>(frameNumber % sampleCount) + 1;
            const float    x     = Math::Halton(index, 2) - 0.5f;
            const float    y     = Math::Halton(index, 3) - 0.5f;
            return Math::Vector2(
                 2.0f * x / static_cast<float>(size.x),
                -2.0f * y / static_cast<float>(size.y));
        }

        ViewTemporalAA ValidateTemporalAA(const AntiAliasing::TemporalAAComponent& c)
        {
            ViewTemporalAA v;
            if (std::isfinite(c.m_minVarianceGamma))
            {
                v.m_minVarianceGamma = Math::Clamp(c.m_minVarianceGamma, 0.25f, 4.0f);
            }
            if (std::isfinite(c.m_maxVarianceGamma))
            {
                v.m_maxVarianceGamma = Math::Clamp(c.m_maxVarianceGamma, v.m_minVarianceGamma, 4.0f);
            }
            else
            {
                v.m_maxVarianceGamma = Math::Clamp(v.m_maxVarianceGamma, v.m_minVarianceGamma, 4.0f);
            }
            if (std::isfinite(c.m_motionRejectionPixels))
            {
                v.m_motionRejectionPixels = Math::Clamp(c.m_motionRejectionPixels, 1.0f, 1024.0f);
            }
            if (std::isfinite(c.m_depthRejectionBias))
            {
                v.m_depthRejectionBias = Math::Clamp(c.m_depthRejectionBias, 0.0f, 0.01f);
            }
            switch (c.m_jitterSamples)
            {
            case AntiAliasing::TemporalAAJitterSamples::Four:
                v.m_jitterSamples = 4;
                break;
            case AntiAliasing::TemporalAAJitterSamples::Sixteen:
                v.m_jitterSamples = 16;
                break;
            default:
                v.m_jitterSamples = 8;
                break;
            }
            return v;
        }

        ViewBloom ValidateBloom(const Bloom::BloomComponent& c)
        {
            ViewBloom v;
            v.m_intensity = Math::Clamp(c.m_intensity, 0.0f, 1.0f);
            return v;
        }

        ViewAmbientOcclusion ValidateAmbientOcclusion(const AmbientOcclusion::AmbientOcclusionComponent& c)
        {
            ViewAmbientOcclusion v;
            v.m_intensity = Math::Clamp(c.m_intensity, 0.0f, 1.0f);
            v.m_radius    = Math::Clamp(c.m_radius, 0.05f, 5.0f);
            // 3 slices is the source's High preset, 9 its Ultra.
            switch (c.m_quality)
            {
            case AmbientOcclusion::AmbientOcclusionQuality::Medium:
                v.m_sliceCount = 6;
                break;
            case AmbientOcclusion::AmbientOcclusionQuality::High:
                v.m_sliceCount = 9;
                break;
            default:
                v.m_sliceCount = 3;
                break;
            }
            return v;
        }

        ViewScreenSpaceReflection ValidateScreenSpaceReflection(
            const ScreenSpaceReflection::ScreenSpaceReflectionComponent& c)
        {
            ViewScreenSpaceReflection v;
            v.m_intensity    = Math::Clamp(c.m_intensity, 0.0f, 1.0f);
            v.m_maxRoughness = Math::Clamp(c.m_maxRoughness, 0.05f, 1.0f);
            // A hierarchical step crosses a whole cell of the depth chain, so these reach far.
            switch (c.m_quality)
            {
            case ScreenSpaceReflection::ScreenSpaceReflectionQuality::Low:
                v.m_maxSteps = 32;
                break;
            case ScreenSpaceReflection::ScreenSpaceReflectionQuality::High:
                v.m_maxSteps = 128;
                break;
            default:
                v.m_maxSteps = 64;
                break;
            }
            return v;
        }

        //! The look's parameters, as Blender's config.ocio defines its AgX looks: a log-style
        //! GradingPrimary contrast around middle grey with a saturation, or Greyscale's luminance.
        ViewTonemap ValidateTonemap(const Tonemap::TonemapComponent& c)
        {
            using Tonemap::AgXLook;

            ViewTonemap v;
            switch (c.m_look)
            {
            case AgXLook::VeryHighContrast:   v.m_contrast = 1.57f; v.m_saturation = 0.9f;  break;
            case AgXLook::HighContrast:       v.m_contrast = 1.4f;  v.m_saturation = 0.95f; break;
            case AgXLook::MediumHighContrast: v.m_contrast = 1.2f;                          break;
            case AgXLook::MediumLowContrast:  v.m_contrast = 0.9f;  v.m_saturation = 1.05f; break;
            case AgXLook::LowContrast:        v.m_contrast = 0.8f;  v.m_saturation = 1.1f;  break;
            case AgXLook::VeryLowContrast:    v.m_contrast = 0.7f;  v.m_saturation = 1.15f; break;
            case AgXLook::Greyscale:          v.m_greyscale = true;                         break;
            case AgXLook::BaseContrast:
            default:
                break;
            }
            return v;
        }

        //! The settings T of the highest-priority post-process volume that carries them, or null.
        //! Volumes are unbound, so the answer is the same for every view. `tieLogged` keeps a
        //! priority tie from being reported every frame.
        template<typename T>
        const T* FindVolumeSettings(WorldContext& world, const char* group, bool& tieLogged)
        {
            using Spark::PostProcess::PostProcessVolumeComponent;

            const T* best         = nullptr;
            int32_t  bestPriority = 0;
            bool     tie          = false;
            world.GetView<PostProcessVolumeComponent, T>(Exclude<DeadTag>).each(
                [&](Entity, const PostProcessVolumeComponent& volume, const T& settings)
            {
                if (best == nullptr || volume.m_priority > bestPriority)
                {
                    best         = &settings;
                    bestPriority = volume.m_priority;
                    tie          = false;
                }
                else if (volume.m_priority == bestPriority)
                {
                    tie = true;
                }
            });

            if (tie && !tieLogged)
            {
                LOG_WARN("[CameraViewSystem] Several post-process volumes set {} at priority {}; "
                         "which one applies is arbitrary. Give them different priorities.", group, bestPriority);
            }
            tieLogged = tie;
            return best;
        }

        template<typename Ref>
        void ReapOrphans(WorldContext& world)
        {
            eastl::fixed_vector<Entity, 4> orphans;
            world.GetView<Ref>().each([&](Entity e, const Ref&)
            {
                if (world.Has<DeadTag>(e) || !world.Has<Camera::CameraComponent>(e))
                {
                    orphans.push_back(e);
                }
            });
            for (Entity e : orphans)
            {
                world.Remove<Ref>(e);
            }
        }

        template<typename Tag, typename Ref>
        Ref* FindOrCreateView(WorldContext& world, RHI::RHIContext& rhiCtx, Entity source)
        {
            if (auto* ref = world.TryGet<Ref>(source))
            {
                return ref;
            }
            RHI::UniqueRHIHandle created = CreateViewEntity<Tag>(rhiCtx);
            if (!created.IsValid())
            {
                return nullptr;
            }
            return &world.Add<Ref>(source, Ref{ eastl::move(created) });
        }
    }

    void CameraViewSystem::Update(const Math::Vector2Int& renderSize,
                                  const Math::Vector2Int& outputOrigin, const Math::Vector2Int& outputSize,
                                  const Math::Vector2Int& outputBufferSize,
                                  const ViewportRenderSettings& viewportSettings,
                                  const AntiAliasing::AntiAliasingSettings* antiAliasingSettings,
                                  const FrameTime& time)
    {
        auto* world  = WorldExecuteContext::Current();
        auto* rhiCtx = RHI::RHIExecuteContext::Current();
        if (!world || !rhiCtx || renderSize.x <= 0 || renderSize.y <= 0 || outputSize.y <= 0
            || outputBufferSize.x <= 0 || outputBufferSize.y <= 0)
        {
            return;   // a minimized / zero framebuffer would divide by zero below
        }

        ReapOrphans<MainViewRef>(*world);
        ReapOrphans<OutputViewRef>(*world);

        // Projection is built HERE, not in CameraSystem: aspect is a render-target
        // property the world layer doesn't know.
        const float aspect = static_cast<float>(outputSize.x) / static_cast<float>(outputSize.y);

        const Bloom::BloomComponent* volumeBloom =
            FindVolumeSettings<Bloom::BloomComponent>(*world, "Bloom", m_bloomTieLogged);
        const AmbientOcclusion::AmbientOcclusionComponent* volumeAmbientOcclusion =
            FindVolumeSettings<AmbientOcclusion::AmbientOcclusionComponent>(
                *world, "Ambient Occlusion", m_ambientOcclusionTieLogged);
        const ScreenSpaceReflection::ScreenSpaceReflectionComponent* volumeScreenSpaceReflection =
            FindVolumeSettings<ScreenSpaceReflection::ScreenSpaceReflectionComponent>(
                *world, "Screen Space Reflection", m_screenSpaceReflectionTieLogged);
        const Tonemap::TonemapComponent* volumeTonemap =
            FindVolumeSettings<Tonemap::TonemapComponent>(*world, "Tonemap", m_tonemapTieLogged);
        const auto* globalTAA = (antiAliasingSettings
            && antiAliasingSettings->m_method == AntiAliasing::AntiAliasingSettings::Method::TAA)
            ? &antiAliasingSettings->m_temporalAA
            : nullptr;

        world->GetView<Camera::CameraComponent, Camera::CameraViewMatrix>(Exclude<DeadTag>).each(
            [&](Entity e, const Camera::CameraComponent& camera, const Camera::CameraViewMatrix& mats)
        {
            const bool hadMainView = world->Has<MainViewRef>(e);
            auto* mainRef   = FindOrCreateView<MainViewTag, MainViewRef>(*world, *rhiCtx, e);
            auto* outputRef = FindOrCreateView<OutputViewTag, OutputViewRef>(*world, *rhiCtx, e);
            if (!mainRef || !outputRef)
            {
                return;
            }
            const RHI::RHIHandle mainView   = mainRef->m_view.Get();
            const RHI::RHIHandle outputView = outputRef->m_view.Get();
            const auto* previousSettings = rhiCtx->TryGet<ViewportRenderSettings>(mainView);
            const bool lightingSourceChanged = previousSettings
                && previousSettings->UsesDenoisedLighting() != viewportSettings.UsesDenoisedLighting();
            rhiCtx->AddOrReplace<ViewportRenderSettings>(mainView, viewportSettings);
            rhiCtx->AddOrReplace<ViewportRenderSettings>(outputView, viewportSettings);
            if (!hadMainView)
            {
                rhiCtx->Add<ViewHistory>(mainView);
            }

            // Both views exist before either View is referenced: creating one grows the pool.
            View& view = rhiCtx->Get<View>(mainView);
            view.m_worldToView = mats.m_viewMatrix;
            view.m_viewToClip  = Math::PerspectiveFov(Math::Radians(camera.m_fov), aspect, camera.m_clipStart, camera.m_clipEnd);
            view.m_bufferSize  = renderSize;
            view.m_jitter      = Math::Vector2(0.0f, 0.0f);

            // Jitter only pays off with something accumulating it.
            // A global override can explicitly disable TAA for every camera.
            const auto* taa = antiAliasingSettings ? globalTAA : world->TryGet<AntiAliasing::TemporalAAComponent>(e);
            if (taa)
            {
                ViewTemporalAA validated = ValidateTemporalAA(*taa);
                validated.m_resetColorHistory = lightingSourceChanged;
                // Surface debug views need a stable raster sample grid.
                if (viewportSettings.m_mode != ViewportRenderMode::Normals
                    && viewportSettings.m_mode != ViewportRenderMode::ReGIRCells)
                {
                    view.m_jitter = TemporalJitter(time.m_frameNumber, validated.m_jitterSamples, renderSize);
                }
                rhiCtx->AddOrReplace<ViewTemporalAA>(mainView, validated);
            }
            else if (rhiCtx->Has<ViewTemporalAA>(mainView))
            {
                rhiCtx->Remove<ViewTemporalAA>(mainView);
            }

            // The camera's own settings override the volumes'. Zero intensity is off, so a volume
            // turns bloom off by setting it to zero, and later blending can fade it out.
            const Bloom::BloomComponent* bloom = world->TryGet<Bloom::BloomComponent>(e);
            if (bloom == nullptr)
            {
                bloom = volumeBloom;
            }
            const ViewBloom resolvedBloom = bloom != nullptr ? ValidateBloom(*bloom) : ViewBloom{ 0.0f };
            if (resolvedBloom.m_intensity > 0.0f)
            {
                rhiCtx->AddOrReplace<ViewBloom>(mainView, resolvedBloom);
            }
            else if (rhiCtx->Has<ViewBloom>(mainView))
            {
                rhiCtx->Remove<ViewBloom>(mainView);
            }

            // Resolved as bloom is: the camera's own first, zero intensity is off.
            const AmbientOcclusion::AmbientOcclusionComponent* ambientOcclusion =
                world->TryGet<AmbientOcclusion::AmbientOcclusionComponent>(e);
            if (ambientOcclusion == nullptr)
            {
                ambientOcclusion = volumeAmbientOcclusion;
            }
            const ViewAmbientOcclusion resolvedAmbientOcclusion = ambientOcclusion != nullptr
                ? ValidateAmbientOcclusion(*ambientOcclusion) : ViewAmbientOcclusion{ 0.0f };
            if (resolvedAmbientOcclusion.m_intensity > 0.0f)
            {
                rhiCtx->AddOrReplace<ViewAmbientOcclusion>(mainView, resolvedAmbientOcclusion);
            }
            else if (rhiCtx->Has<ViewAmbientOcclusion>(mainView))
            {
                rhiCtx->Remove<ViewAmbientOcclusion>(mainView);
            }

            // Resolved as bloom is: the camera's own first, zero intensity is off.
            const ScreenSpaceReflection::ScreenSpaceReflectionComponent* screenSpaceReflection =
                world->TryGet<ScreenSpaceReflection::ScreenSpaceReflectionComponent>(e);
            if (screenSpaceReflection == nullptr)
            {
                screenSpaceReflection = volumeScreenSpaceReflection;
            }
            const ViewScreenSpaceReflection resolvedScreenSpaceReflection = screenSpaceReflection != nullptr
                ? ValidateScreenSpaceReflection(*screenSpaceReflection) : ViewScreenSpaceReflection{ 0.0f };
            if (resolvedScreenSpaceReflection.m_intensity > 0.0f)
            {
                rhiCtx->AddOrReplace<ViewScreenSpaceReflection>(mainView, resolvedScreenSpaceReflection);
            }
            else if (rhiCtx->Has<ViewScreenSpaceReflection>(mainView))
            {
                rhiCtx->Remove<ViewScreenSpaceReflection>(mainView);
            }

            // Without one the view is not tone mapped, only clipped and display-encoded.
            const Tonemap::TonemapComponent* tonemap = world->TryGet<Tonemap::TonemapComponent>(e);
            if (tonemap == nullptr)
            {
                tonemap = volumeTonemap;
            }
            if (tonemap != nullptr)
            {
                rhiCtx->AddOrReplace<ViewTonemap>(mainView, ValidateTonemap(*tonemap));
            }
            else if (rhiCtx->Has<ViewTonemap>(mainView))
            {
                rhiCtx->Remove<ViewTonemap>(mainView);
            }

            rhiCtx->AddOrReplace<ViewFrustum>(mainView, ViewFrustum{ Math::Frustum::FromViewProjection(view.GetWorldToClip()) });

            // Same camera, placed in the displayed target instead of the render targets.
            View& output = rhiCtx->Get<View>(outputView);
            output = view;
            output.m_jitter          = Math::Vector2(0.0f, 0.0f);
            output.m_inputRect       = view.m_rect;
            output.m_inputBufferSize = view.m_bufferSize;
            output.m_bufferSize      = outputBufferSize;
            output.m_rect.m_minX = static_cast<float>(outputOrigin.x) / outputBufferSize.x;
            output.m_rect.m_maxX = static_cast<float>(outputOrigin.x + outputSize.x) / outputBufferSize.x;
            output.m_rect.m_minY = static_cast<float>(outputOrigin.y) / outputBufferSize.y;
            output.m_rect.m_maxY = static_cast<float>(outputOrigin.y + outputSize.y) / outputBufferSize.y;
        });
    }

    void CameraViewSystem::Shutdown()
    {
        // The refs own the views, so clearing them lets the views go too.
        if (auto* world = WorldExecuteContext::Current())
        {
            world->Clear<MainViewRef>();
            world->Clear<OutputViewRef>();
        }
    }
}
