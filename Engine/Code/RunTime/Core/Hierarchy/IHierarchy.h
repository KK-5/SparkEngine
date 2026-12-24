#pragma once

#include <EASTL/vector.h>
#include <EASTL/unordered_set.h>
#include <EASTL/utility.h>
#include <EASTL/span.h>
#include <EASTL/set.h>
#include <EASTL/functional.h>

#include <ECS/ContextStorage.h>

namespace Spark
{

    class IHierarchy
    {
    public:
        virtual size_t GetEntityCount() const = 0;

        /// @brief Put an entity into the hierarchy (give it a Hierarchy component)
        /// @param entity 
        virtual void AddEntity(Entity entity) = 0;

        virtual void AddEntities(eastl::span<Entity> entities) = 0;

        /// @brief Take an entity out of the hierarchy (remove its Hierarchy component)
        /// @param entity 
        virtual void RemoveEntity(Entity entity) = 0;

        virtual void RemoveEntities(eastl::span<Entity> entities) = 0;

        virtual bool Contain(Entity entity) const = 0;

        virtual eastl::vector<Entity> GetHierarchyPath(Entity entity) const = 0;

        virtual bool IsAncestor(Entity entity, Entity ancestor) const = 0;

        virtual Entity GetEntityRoot(Entity entity) const = 0;

        virtual eastl::vector<Entity> GetRootEntities() const = 0;

        virtual eastl::vector<Entity> GetChildren(Entity entity) const = 0;

        virtual size_t GetDepth(Entity entity) const = 0;

        /// @brief Get DFS tree of every entity in the hierarchy
        /// @return pair.first -- entity
        ///         pair.second -- entity's depth
        virtual eastl::vector<eastl::pair<Entity, uint32_t>> GetEntityTree() const = 0;

        /// @brief Set an entity's parent, it will remove entity's old hierarchy relationship,
        ///  if prevSibling or parent does not have hierarchy, add hierarchy to it.
        /// @param entity 
        /// @param parent The new parent
        /// @param prevSibling The previous sibling of this entity, if it not be assigned, the entity will be set to the first child of the parent
        virtual void SetParent(Entity entity, Entity parent, Entity prevSibling = NullEntity) = 0;

        /// @brief SetParent on a given storage rather than the ambient world.
        ///
        /// Does the whole job -- unlinks the entity from wherever it was, then links it in -- because
        /// a storage has no listeners to finish it, and for the same reason notifies nobody.
        /// This is how a producer builds a consistent tree in a staging context.
        virtual void SetParent(ContextStorage<Entity>& storage, Entity entity, Entity parent,
            Entity prevSibling = NullEntity) = 0;

        virtual void PatchEntityHierarchy(Entity entity, eastl::function<void(Entity)> func) = 0;

        /// @brief Apply all pending hierarchy edits in the current world atomically.
        /// @return false when validation fails; the committed tree is left untouched and all pending edits are dropped.
        virtual bool Flush() = 0;
    };
}