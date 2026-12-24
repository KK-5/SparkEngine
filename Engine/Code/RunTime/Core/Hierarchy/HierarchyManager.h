#pragma once

#include <EASTL/functional.h>
#include <EASTL/span.h>
#include <EASTL/unordered_set.h>
#include <EASTL/set.h>
#include <EASTL/queue.h>

#include <ECS/ISystem.h>
#include <ECS/Bus/ComponentEventBus.h>
#include <ECS/Common.h>

#include "IHierarchy.h"
#include "HierarchyComponent.h"

namespace Spark
{
    class HierarchyManager final : public ISystem,
                               public Service<IHierarchy>::Handler,
                               public ComponentEventBus::Handler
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
        size_t GetEntityCount() const override;
        void AddEntity(Entity entity) override;
        void AddEntities(eastl::span<Entity> entities) override;
        void RemoveEntity(Entity entity) override;
        void RemoveEntities(eastl::span<Entity> entities) override;
        bool Contain(Entity entity) const override;
        eastl::vector<Entity> GetHierarchyPath(Entity entity) const override;
        bool IsAncestor(Entity entity, Entity ancestor) const override;
        Entity GetEntityRoot(Entity entity) const override;
        eastl::vector<Entity> GetRootEntities() const override;
        eastl::vector<Entity> GetChildren(Entity entity) const override;
        size_t GetDepth(Entity entity) const override;
        eastl::vector<eastl::pair<Entity, unsigned int>> GetEntityTree() const override;
        void SetParent(Entity entity, Entity parent, Entity prevSibling = NullEntity) override;
        void SetParent(ContextStorage<Entity>& storage, Entity entity, Entity parent,
            Entity prevSibling = NullEntity) override;
        void PatchEntityHierarchy(Entity entity, eastl::function<void(Entity)> func) override;
        bool Flush() override;
        ///////////////////////////////////////////

        ///////////////////////////////////////////
        // ComponentEventBus
        void OnComponentConstruct(Entity entity) override;
        void OnComponentsConstruct(eastl::span<const Entity> entities) override;
        void OnComponentWillUpdate(Entity entity) override;
        void OnComponentUpdated(Entity entity) override;
        void OnComponentDestory(Entity entity) override;
        ///////////////////////////////////////////
    
    private:
        class PendingHierarchyHandler final : public ComponentEventBus::Handler
        {
        public:
            void OnComponentConstruct(Entity entity) override;
            void OnComponentUpdated(Entity entity) override;
            void SetNextSequence(uint64_t nextSequence);

        private:
            void AssignSequence(Entity entity);

            uint64_t m_nextSequence = 1;
        };

        enum class DetachPolicy
        {
            KeepChildren,
            PromoteChildren
        };

        void DetachNode(ContextStorage<Entity>& context, Entity entity, const Hierarchy& hierarchy,
            DetachPolicy policy);

        void AttachNode(ContextStorage<Entity>& context, Entity entity, Entity parent,
            Entity prevSibling, Entity nextSiblingHint = NullEntity);

        /// @brief Remove entity hierarchy from the hierarchies, the functon will not trigger any Hierarchy component update event
        ///        or update m_childrenMap and m_roots
        /// @param hierarchy The Hierarchy component of the entity, the param is not a entity, because the entity has been updated or destoryed 
        void RemoveEntityInternal(ContextStorage<Entity>& context, Entity entity, Hierarchy hierarchy);

        /// @brief Add entity hierarchy to the hierarchies, the functon will not trigger any Hierarchy component update event
        ///        or update m_childrenMap and m_roots
        /// @param entity 
        void AddEntityInternal(ContextStorage<Entity>& context, Entity entity);

        bool Valid(const ContextStorage<Entity>& context, const Hierarchy& hierarchy) const;

        void ForEachChild(const ContextStorage<Entity>& context, const Hierarchy& hierarchy,
            eastl::function<void(Entity)> func);

        PendingHierarchyHandler m_pendingHierarchyHandler;
    };
}