#include "MaterialBindingSystem.h"

#include <Log/ILogSystem.h>
#include <CoreComponents/Tags.h>
#include <Service/Service.h>

#include <RHI/HardwareQueue.h>
#include <RHI/RHIInterface.h>
#include <RHI/Device/Device.h>
#include <RHI/Resource/Buffer/BufferViewDescriptor.h>

#include <RHI/Component/Component.h>
#include <RHI/ResourceBuilder.h>
#include <RHI/Pipeline/PipelineLayoutDescriptor.h>
#include <RHI/Resource/Image/ImageView.h>
#include <RHI/Resource/Image/ImageViewDescriptor.h>
#include <RHI/Resource/ShaderInput/ShaderBindings.h>

#include <EASTL/fixed_vector.h>

#include <Binding/BindingSpaces.h>
#include <Binding/ShaderUsage.h>
#include <Binding/SharedBindings.h>
#include <Binding/SharedGroupLayouts.h>

#include <ECS/ExecuteContext.h>
#include <ECS/WorldContext.h>

#include <Material/MaterialContext.h>
#include <Material/MaterialUtils.h>

#include <Pass/ComputePass.h>
#include <Pass/Component/RHIComponents.h>
#include <RenderGraph/PassScopes.h>

#include <Resource/AssetManagerInterface.h>

namespace Spark::Render
{
    Material::MaterialHandle ResolveInstanceMaterial(WorldContext& world, Material::MaterialContext& materials,
        Entity entity)
    {
        Material::MaterialHandle material = Material::NullMaterial;
        if (const auto* ref = world.TryGet<MaterialOverrideRef>(entity))
        {
            material = ref->m_material;
        }
        else if (const auto* component = world.TryGet<Material::MaterialComponent>(entity))
        {
            material = component->m_material;
        }
        return materials.Valid(material) && materials.Has<Resource::StandardPBR>(material)
            ? material : Material::GetDefaultMaterial(materials);
    }

    const Resource::StandardPBR* GetEmissiveMaterial(const Material::MaterialContext& materials,
        Material::MaterialHandle material)
    {
        const auto* params = materials.TryGet<Resource::StandardPBR>(material);
        if (!params || !materials.Has<MaterialSlot>(material))
        {
            return nullptr;
        }
        const Math::Vector3 emission = Math::Vector3(params->m_emissive) * params->m_emissiveStrength;
        return (emission.x > 0.0f || emission.y > 0.0f || emission.z > 0.0f) ? params : nullptr;
    }

    namespace
    {
        uint32_t ResolveTexIndex(RHI::RHIContext& rhiCtx, const Material::MaterialContext& materials,
            Material::MaterialHandle material, size_t slot)
        {
            const auto* textures = materials.TryGet<MaterialGPUTextures>(material);
            if (!textures)
            {
                return InvalidTextureIndex;
            }
            const RHI::RHIHandle handle = textures->m_handles[slot];
            if (!RHI::IsResourceReady(rhiCtx, handle))
            {
                return InvalidTextureIndex;
            }

            // The same view imported for the graph's bindless reads.
            const auto* usage = rhiCtx.TryGet<ShaderImageUsage>(handle);
            ASSERT(usage != nullptr && usage->m_binding.m_mode == ShaderBindingMode::Bindless,
                "[MaterialBindingSystem] Material texture publishes no bindless usage.");
            if (usage == nullptr)
            {
                return InvalidTextureIndex;
            }

            RHI::ImageView* view = RHI::GetOrCreateImageView(
                rhiCtx, handle, *rhiCtx.Get<RHI::Components::Image>(handle).m_image, usage->m_view);
            return view ? view->GetBindlessReadIndex() : InvalidTextureIndex;
        }
    }

    void MaterialBindingSystem::Init(RHI::RHIContext& rhiCtx)
    {
        RHI::Device& device = *Service<RHI::RHIInterface>::Get()->GetDevice();
        m_textureSystem.Init(device);
        DeviceArray::Descriptor arrayDesc;
        arrayDesc.m_name        = ObjectName(SharedInput::Materials);
        arrayDesc.m_elementSize = sizeof(MaterialData);
        arrayDesc.m_capacity    = Capacity;
        arrayDesc.m_inputName   = RHI::InputName(SharedInput::Materials);
        arrayDesc.m_spaceId     = kMaterialSpaceId;
        if (m_materials.Init(rhiCtx, device, arrayDesc))
        {
            rhiCtx.Add<MaterialPoolTag>(m_materials.GetResource());
        }

        EntityEventBus::Handler::BusConnect();
    }

    void MaterialBindingSystem::SetUp(PassContext& passContext)
    {
        auto* assetManager = Service<Resource::AssetManager>::Get();
        ASSERT(assetManager, "AssetManager is unregister.");

        Resource::AssetId assetId = assetManager->MakeAssetId("engine://Shaders/ElementUpdate/ElementUpdate.hlsl");
        if (!assetId.IsValid())
        {
            LOG_ERROR("[MaterialBindingSystem] Failed to load shader ElementUpdate.hlsl.");
            return;
        }
        auto shaderAsset = assetManager->LoadAsset<Resource::ShaderAsset>(assetId);

        SPARK_COMPUTE_PASS(passContext, "MaterialUpdate")
            .Queue(RHI::HardwareQueueClass::Graphics)
            .ComputeShader(shaderAsset)
            .Build([this](ComputePassScopes& p)
            {
                const ElementUpdateBuffer& updates     = m_materials.GetUpdates();
                const uint32_t             updateCount = updates.GetUpdateCount();
                if (updateCount == 0)
                {
                    return;
                }

                const RHI::AttachmentId updatesName("MaterialUpdate");
                const RHI::AttachmentId materialsName("Materials");
                p.Import(updatesName, updates.GetResource());
                p.Import(materialsName, m_materials.GetResource());

                const uint32_t elementWords = updates.GetElementSize() / sizeof(uint32_t);

                auto scope = p.Scope();
                scope.ReadBuffer(updatesName)
                    .View(RHI::BufferViewDescriptor::CreateRaw(0, static_cast<uint32_t>(updates.GetByteCount())))
                    .Bind(RHI::InputName("g_Updates"));
                // Read too: the records not updated stay.
                scope.ReadWriteBuffer(materialsName)
                    .View(RHI::BufferViewDescriptor::CreateRaw(0, static_cast<uint32_t>(m_materials.GetByteCount())))
                    .Bind(RHI::InputName("g_Elements"));
                scope.Constant(RHI::InputName("updateCount"), updateCount);
                scope.Constant(RHI::InputName("elementWords"), elementWords);
                scope.Constant(RHI::InputName("indicesOffset"), static_cast<uint32_t>(updates.GetIndicesOffset()));
                scope.Constant(RHI::InputName("elementsOffset"), static_cast<uint32_t>(updates.GetElementsOffset()));
                scope.Dispatch(updateCount * elementWords);
                scope.Close();
            })
            .Finalize();
    }

    void MaterialBindingSystem::OnEntityDestory(Entity entity)
    {
        auto* world  = WorldExecuteContext::Current();
        auto* matCtx = Material::MaterialExecuteContext::Current();
        if (!world || !matCtx)
        {
            return;
        }

        // Read-only on the world: this fires from inside DestoryEntity, which is walking
        // the registry's storage. The mark lands in the material context instead.
        if (const auto* ref = world->TryGet<MaterialOverrideRef>(entity))
        {
            if (matCtx->Valid(ref->m_material))
            {
                matCtx->AddOrReplace<DeadTag>(ref->m_material);
            }
        }
    }

    void SyncOverrideMaterials()
    {
        auto* world  = WorldExecuteContext::Current();
        auto* matCtx = Material::MaterialExecuteContext::Current();
        if (!world || !matCtx)
        {
            return;
        }

        world->GetView<Material::StandardPBROverride>().each(
            [&](Entity entity, const Material::StandardPBROverride& params)
        {
            auto* ref = world->TryGet<MaterialOverrideRef>(entity);
            if (!ref || !matCtx->Valid(ref->m_material))
            {
                const Material::MaterialHandle h = Material::CreateMaterial(*matCtx, params);
                world->AddOrReplace<MaterialOverrideRef>(entity, MaterialOverrideRef{h});
                return;
            }

            // Rewritten every frame rather than tracked: it is one 68-byte copy per
            // override, and it makes an edit -- to the override or to the material it
            // shadows -- need no notification at all.
            matCtx->Get<Resource::StandardPBR>(ref->m_material) = params;
        });

        // Collected first: the link is the pool being iterated, and this repo does not
        // write into one.
        eastl::fixed_vector<Entity, 8> stale;
        world->GetView<MaterialOverrideRef>(Exclude<Material::StandardPBROverride>).each(
            [&](Entity entity, const MaterialOverrideRef& ref)
        {
            if (matCtx->Valid(ref.m_material))
            {
                matCtx->AddOrReplace<DeadTag>(ref.m_material);
            }
            stale.push_back(entity);
        });
        for (Entity entity : stale)
        {
            world->Remove<MaterialOverrideRef>(entity);
        }
    }

    void ReapDeadMaterials()
    {
        auto* matCtx = Material::MaterialExecuteContext::Current();
        if (!matCtx)
        {
            return;
        }

        eastl::vector<Material::MaterialHandle> dead;
        for (Material::MaterialHandle h : matCtx->GetView<DeadTag>())
        {
            dead.push_back(h);
        }
        if (!dead.empty())
        {
            matCtx->DestoryEntity(dead.begin(), dead.end());
        }
    }

    void MaterialBindingSystem::Update()
    {
        auto* matCtx = Material::MaterialExecuteContext::Current();
        auto* rhiCtx = RHI::RHIExecuteContext::Current();
        if (!matCtx || !rhiCtx)
        {
            return;
        }

        SyncOverrideMaterials();
        m_textureSystem.Update();
        AllocateSlots(*matCtx);
        m_materials.BeginUpdate();
        matCtx->GetView<MaterialSlot, Resource::StandardPBR>(Exclude<DeadTag>).each(
            [&](Material::MaterialHandle h, MaterialSlot& slot, const Resource::StandardPBR& params)
        {
            MaterialData d;
            d.m_baseColor   = params.m_baseColor;
            d.m_metallic    = params.m_metallic;
            d.m_roughness   = params.m_roughness;
            d.m_specular    = params.m_specular;
            d.m_normalScale = params.m_normalScale;
            d.m_emissive    = Math::Vector4(Math::Vector3(params.m_emissive), params.m_emissiveStrength);
            for (size_t texSlot = 0; texSlot < Resource::MaterialTexSlotCount; ++texSlot)
            {
                d.m_texIndices[texSlot] = ResolveTexIndex(*rhiCtx, *matCtx, h, texSlot);
            }
            slot.m_emissiveTextureIndex = d.m_texIndices[static_cast<size_t>(Resource::MaterialTexSlot::Emissive)];
            m_materials.Set(slot.Get(), d);
        });
        m_materials.EndUpdate();

        ReapDeadMaterials();
    }

    void MaterialBindingSystem::AllocateSlots(Material::MaterialContext& matCtx)
    {
        // Collected first: MaterialSlot is the pool being iterated.
        eastl::fixed_vector<Material::MaterialHandle, 8> lost;
        matCtx.GetView<MaterialSlot>(Exclude<Resource::StandardPBR>).each(
            [&](Material::MaterialHandle h, const MaterialSlot&)
        {
            lost.push_back(h);
        });
        for (Material::MaterialHandle h : lost)
        {
            matCtx.Remove<MaterialSlot>(h);
        }

        // Structural write inside iteration: MaterialSlot is only in the exclude set.
        matCtx.GetView<Resource::StandardPBR>(Exclude<MaterialSlot, DeadTag>).each(
            [&](Material::MaterialHandle h, const Resource::StandardPBR&)
        {
            Suballocation range = m_materials.Allocate();
            if (!range.IsValid())
            {
                LOG_ERROR("[MaterialBindingSystem] All {} material slots are taken; a material is not drawn.", Capacity);
                return;
            }
            matCtx.Add<MaterialSlot>(h, MaterialSlot{ eastl::move(range) });
        });
    }

    void MaterialBindingSystem::Shutdown(RHI::RHIContext& rhiCtx)
    {
        EntityEventBus::Handler::BusDisconnect();

        // The links outlive this system otherwise, naming material entities that are
        // about to stop existing.
        if (auto* world = WorldExecuteContext::Current())
        {
            world->Clear<MaterialOverrideRef>();
        }

        if (auto* matCtx = Material::MaterialExecuteContext::Current())
        {
            matCtx->Clear<MaterialSlot>();
        }

        m_materials.Shutdown(rhiCtx);
        m_textureSystem.Shutdown();
    }
}
