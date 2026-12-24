#pragma once

#include <ECS/ContextStorage.h>

#include "HierarchyComponent.h"

namespace Spark
{
    /// @brief Link using committed Hierarchy components directly. Does not use PendingHierarchy or maintain root tags.
    bool SetParent(ContextStorage<Entity>& storage, Entity entity, Entity parent,
        Entity prevSibling = NullEntity);

    /// @brief Synchronize root tags after a batch was merged or otherwise written directly.
    template<typename Range>
    void SyncRootTags(ContextStorage<Entity>& storage, const Range& entities)
    {
        for (Entity entity : entities)
        {
            if (!storage.Has<Hierarchy>(entity))
            {
                continue;
            }

            if (storage.Get<Hierarchy>(entity).parent == NullEntity)
            {
                if (!storage.Has<HierarchyRootTag>(entity))
                {
                    storage.Add<HierarchyRootTag>(entity);
                }
            }
            else if (storage.Has<HierarchyRootTag>(entity))
            {
                storage.Remove<HierarchyRootTag>(entity);
            }
        }
    }

    namespace HierarchyInternal
    {
        template<typename Component>
        Component& GetNode(ContextStorage<Entity>& storage, Entity entity)
        {
            return storage.Get<Component>(entity);
        }

        template<typename Component>
        void DetachNodeImpl(ContextStorage<Entity>& storage, Entity entity, const Hierarchy& hierarchy,
            bool promoteChildren)
        {
            const Entity parent = hierarchy.parent;
            const Entity prevSibling = hierarchy.prevSibling;
            const Entity nextSibling = hierarchy.nextSibling;
            const Entity firstChild = hierarchy.firstChild;

            if (promoteChildren && firstChild != NullEntity)
            {
                Entity lastChild = firstChild;
                for (Entity child = firstChild; child != NullEntity;)
                {
                    auto& childHier = GetNode<Component>(storage, child);
                    const Entity childNext = childHier.nextSibling;
                    childHier.parent = parent;
                    lastChild = child;
                    child = childNext;
                }

                if (parent != NullEntity)
                {
                    if (prevSibling != NullEntity)
                    {
                        GetNode<Component>(storage, prevSibling).nextSibling = firstChild;
                    }
                    else
                    {
                        GetNode<Component>(storage, parent).firstChild = firstChild;
                    }

                    GetNode<Component>(storage, firstChild).prevSibling = prevSibling;
                    GetNode<Component>(storage, lastChild).nextSibling = nextSibling;

                    if (nextSibling != NullEntity)
                    {
                        GetNode<Component>(storage, nextSibling).prevSibling = lastChild;
                    }
                }
                else
                {
                    for (Entity child = firstChild; child != NullEntity;)
                    {
                        auto& childHier = GetNode<Component>(storage, child);
                        const Entity childNext = childHier.nextSibling;
                        childHier.prevSibling = NullEntity;
                        childHier.nextSibling = NullEntity;
                        child = childNext;
                    }
                }
            }
            else if (parent != NullEntity)
            {
                if (prevSibling != NullEntity)
                {
                    GetNode<Component>(storage, prevSibling).nextSibling = nextSibling;
                }
                else
                {
                    GetNode<Component>(storage, parent).firstChild = nextSibling;
                }

                if (nextSibling != NullEntity)
                {
                    GetNode<Component>(storage, nextSibling).prevSibling = prevSibling;
                }
            }

            auto& entityHier = GetNode<Component>(storage, entity);
            entityHier.parent = NullEntity;
            entityHier.prevSibling = NullEntity;
            entityHier.nextSibling = NullEntity;
            if (promoteChildren)
            {
                entityHier.firstChild = NullEntity;
            }
        }

        template<typename Component>
        void AttachNodeImpl(ContextStorage<Entity>& storage, Entity entity, Entity parent,
            Entity prevSibling, Entity nextSiblingHint)
        {
            if (parent == NullEntity)
            {
                auto& entityHier = GetNode<Component>(storage, entity);
                entityHier.parent = NullEntity;
                entityHier.prevSibling = NullEntity;
                entityHier.nextSibling = NullEntity;
                return;
            }

            Entity nextSibling;
            if (prevSibling == NullEntity && nextSiblingHint != NullEntity)
            {
                prevSibling = GetNode<Component>(storage, nextSiblingHint).prevSibling;
                nextSibling = nextSiblingHint;
            }
            else if (prevSibling != NullEntity)
            {
                nextSibling = GetNode<Component>(storage, prevSibling).nextSibling;
            }
            else
            {
                nextSibling = GetNode<Component>(storage, parent).firstChild;
            }

            auto& entityHier = GetNode<Component>(storage, entity);
            entityHier.parent = parent;
            entityHier.prevSibling = prevSibling;
            entityHier.nextSibling = nextSibling;

            if (prevSibling != NullEntity)
            {
                GetNode<Component>(storage, prevSibling).nextSibling = entity;
            }
            else
            {
                GetNode<Component>(storage, parent).firstChild = entity;
            }

            if (nextSibling != NullEntity)
            {
                GetNode<Component>(storage, nextSibling).prevSibling = entity;
            }
        }
    }
}
