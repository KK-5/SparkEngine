#include "HierarchyUtility.h"

#include <Log/ILogSystem.h>

namespace Spark
{
    bool SetParent(ContextStorage<Entity>& storage, Entity entity, Entity parent, Entity prevSibling)
    {
        if (entity == NullEntity || parent == NullEntity)
        {
            LOG_ERROR("[Hierarchy] SetParent: entity or parent is null");
            return false;
        }

        if (parent == entity || prevSibling == entity)
        {
            LOG_ERROR("[Hierarchy] SetParent: entity cannot be its own parent or previous sibling");
            return false;
        }

        if (!storage.Has<Hierarchy>(parent))
        {
            storage.Add<Hierarchy>(parent);
        }
        if (prevSibling != NullEntity && !storage.Has<Hierarchy>(prevSibling))
        {
            storage.Add<Hierarchy>(prevSibling);
        }

        if (prevSibling != NullEntity && storage.Get<Hierarchy>(prevSibling).parent != parent)
        {
            LOG_ERROR("[Hierarchy] SetParent: prevSibling does not belong to parent");
            return false;
        }

        for (Entity ancestor = parent; ancestor != NullEntity;)
        {
            if (ancestor == entity)
            {
                LOG_ERROR("[Hierarchy] SetParent: hierarchy would create a cycle");
                return false;
            }
            if (!storage.Has<Hierarchy>(ancestor))
            {
                LOG_ERROR("[Hierarchy] SetParent: ancestor is missing from hierarchy");
                return false;
            }
            ancestor = storage.Get<Hierarchy>(ancestor).parent;
        }

        const bool hadHierarchy = storage.Has<Hierarchy>(entity);
        const Hierarchy previous = hadHierarchy ? storage.Get<Hierarchy>(entity) : Hierarchy{};

        if (hadHierarchy)
        {
            HierarchyInternal::DetachNodeImpl<Hierarchy>(storage, entity, previous, false);
        }
        else
        {
            storage.Add<Hierarchy>(entity);
        }

        HierarchyInternal::AttachNodeImpl<Hierarchy>(storage, entity, parent, prevSibling, NullEntity);
        return true;
    }
}
