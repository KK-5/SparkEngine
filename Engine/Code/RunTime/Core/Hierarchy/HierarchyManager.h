#pragma once

#include <ECS/ISystem.h>
#include <ECS/Bus/ComponentEventBus.h>
#include <ECS/Bus/EntityEventBus.h>
#include <ECS/Common.h>
#include <ECS/ContextStorage.h>

#include "IHierarchy.h"
#include "HierarchyComponent.h"

namespace Spark
{
    class HierarchyManager final : public ISystem,
                               public Service<IHierarchy>::Handler,
                               public ComponentEventBus::Handler,
                               public EntityEventBus::Handler
    {
    public:
        HierarchyManager() = default;

        ///////////////////////////////////////////
        // ISystem
        void InitInternal() override;
        void ShutdownInternal() override;
        eastl::vector<HashString> Request() const override
        {
            return {"LogSystem"_hs};
        }

        HashString GetName() const override
        {
            return "HierarchyManager"_hs;
        }
        ///////////////////////////////////////////

        ///////////////////////////////////////////
        // IHierarchy
        bool Flush() override;
        ///////////////////////////////////////////

        ///////////////////////////////////////////
        // ComponentEventBus
        void OnComponentConstruct(Entity entity) override;
        void OnComponentUpdated(Entity entity) override;
        ///////////////////////////////////////////

        ///////////////////////////////////////////
        // EntityEventBus
        void OnEntityCreate(Entity) override {}
        void OnEntityDestory(Entity entity) override;
        ///////////////////////////////////////////
    
    private:
        void AssignSequence(Entity entity);

        uint64_t m_nextSequence = 1;
    };
}